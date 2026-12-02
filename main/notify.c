#include "notify.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "tb_http.h"

#define QUEUE_LEN 8

static const char *TAG = "NOTIFY";

typedef struct {
    char text[NOTIFY_TEXT_MAX];
} notify_msg_t;

static QueueHandle_t s_queue;

/* {"mensaje":"<text>"} en buf. Escapa '"' y '\', y cambia los caracteres de
 * control por espacios; los bytes UTF-8 van tal cual (JSON lo permite). */
static void to_json(const char *text, char *buf, size_t len)
{
    static const char head[] = "{\"mensaje\":\"";
    size_t pos = strlen(head);
    memcpy(buf, head, pos);
    for (const unsigned char *p = (const unsigned char *)text; *p && pos + 4 < len; p++) {
        if (*p == '"' || *p == '\\') {
            buf[pos++] = '\\';
            buf[pos++] = (char)*p;
        } else {
            buf[pos++] = *p < 0x20 ? ' ' : (char)*p;
        }
    }
    buf[pos++] = '"';
    buf[pos++] = '}';
    buf[pos] = '\0';
}

static void notify_task(void *arg)
{
    /* Cabecera + cada byte escapado (2) + cierre. */
    static char json[16 + 2 * NOTIFY_TEXT_MAX];
    static notify_msg_t msg;
    while (1) {
        if (xQueueReceive(s_queue, &msg, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        to_json(msg.text, json, sizeof(json));
        if (!tb_http_send_telemetry(json)) {
            ESP_LOGW(TAG, "Aviso perdido: %s", msg.text);
        }
    }
}

void notify_start(void)
{
    if (s_queue) {
        return;
    }
    QueueHandle_t q = xQueueCreate(QUEUE_LEN, sizeof(notify_msg_t));
    if (!q) {
        ESP_LOGE(TAG, "Sin memoria para la cola: sin avisos a Telegram");
        return;
    }
    /* La cola antes que la tarea: la tarea la usa nada mas arrancar. */
    s_queue = q;
    /* Lo mismo que tb_attr (un cliente HTTP); los buffers son estaticos. */
    if (xTaskCreate(notify_task, "notify", 4096, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "No se pudo crear la tarea notify: sin avisos a Telegram");
        s_queue = NULL;
        vQueueDelete(q);
    }
}

bool notify_send(const char *text)
{
    if (!s_queue) {
        return false;
    }
    notify_msg_t msg;
    strncpy(msg.text, text, sizeof(msg.text) - 1);
    msg.text[sizeof(msg.text) - 1] = '\0';
    if (xQueueSend(s_queue, &msg, 0) != pdTRUE) {
        ESP_LOGW(TAG, "Cola de avisos llena, se pierde: %s", text);
        return false;
    }
    return true;
}
