#include "rfid.h"

#include "sdkconfig.h"

#if CONFIG_RUMBA_USE_RFID

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "nvs.h"

#include "rc522.h"
#include "driver/rc522_spi.h"
#include "rc522_picc.h"

#include "buzzer.h"
#include "tb_http.h"
#include "telemetry.h"
#include "ui.h"

#define NVS_NAMESPACE "rfid"
#define QUEUE_LEN     4

static const char *TAG = "RFID";

/* Lo que llega a la tarea rfid: una etiqueta leida o la orden de olvidar. Asi
 * s_tags solo lo toca esa tarea y no hace falta mutex. */
typedef struct {
    bool forget;
    rfid_uid_t uid;
} rfid_msg_t;

static const char *const NVS_KEYS[RFID_TAG_COUNT] = {
    [RFID_TAG_EXTERIOR] = "ext",
    [RFID_TAG_INTERIOR] = "int",
};

static rfid_tags_t s_tags;
static QueueHandle_t s_queue;
static volatile rfid_tag_t s_last = RFID_TAG_DESCONOCIDA;
/* Numero de lectura << 8 | etiqueta, en una sola palabra para que quien la
 * lea desde otra tarea nunca vea un numero de una lectura y la etiqueta de
 * otra. Solo la escribe la tarea rfid. */
static volatile uint32_t s_read_stamp;
static bool s_started;

static rc522_driver_handle_t s_driver;
static rc522_handle_t s_scanner;

/* ---- NVS: un blob por etiqueta, con el UID tal cual (rfid_uid_t) ---- */

static void tags_load(void)
{
    rfid_tags_forget(&s_tags);
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) {
        return; /* aun no se ha guardado ninguna */
    }
    for (rfid_tag_t tag = RFID_TAG_EXTERIOR; tag < RFID_TAG_COUNT; tag++) {
        rfid_uid_t uid;
        size_t len = sizeof(uid);
        if (nvs_get_blob(nvs, NVS_KEYS[tag], &uid, &len) == ESP_OK && len == sizeof(uid)
            && uid.len > 0 && uid.len <= RFID_UID_MAX) {
            s_tags.uid[tag] = uid;
        }
    }
    nvs_close(nvs);
}

static void tag_save(rfid_tag_t tag)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        err = nvs_set_blob(nvs, NVS_KEYS[tag], &s_tags.uid[tag], sizeof(rfid_uid_t));
        if (err == ESP_OK) {
            err = nvs_commit(nvs);
        }
        nvs_close(nvs);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "No se pudo guardar la etiqueta %s (%s): se olvidara al reiniciar",
                 rfid_tag_name(tag), esp_err_to_name(err));
    }
}

static void tags_erase(void)
{
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) == ESP_OK) {
        nvs_erase_all(nvs);
        nvs_commit(nvs);
        nvs_close(nvs);
    }
}

static void log_saved_tags(void)
{
    char str[RFID_UID_STR_LEN];
    for (rfid_tag_t tag = RFID_TAG_EXTERIOR; tag < RFID_TAG_COUNT; tag++) {
        if (rfid_tags_known(&s_tags, tag)) {
            rfid_uid_to_str(&s_tags.uid[tag], ':', str, sizeof(str));
            ESP_LOGI(TAG, "Etiqueta %s guardada: %s", rfid_tag_name(tag), str);
        } else {
            ESP_LOGI(TAG, "Etiqueta %s sin guardar: se aprendera con la proxima lectura nueva",
                     rfid_tag_name(tag));
        }
    }
}

/* ---- Tarea rfid: todo el trabajo, fuera del callback de la libreria ---- */

static void handle_read(const rfid_uid_t *uid)
{
    bool learned;
    rfid_tag_t tag = rfid_tags_identify(&s_tags, uid, &learned);
    s_last = tag;
    if (learned) {
        tag_save(tag);
    }

    char str[RFID_UID_STR_LEN];
    char compact[RFID_UID_STR_LEN]; /* sin ':' para que quepa en la OLED */
    rfid_uid_to_str(uid, ':', str, sizeof(str));
    rfid_uid_to_str(uid, '\0', compact, sizeof(compact));

    ESP_LOGI(TAG, "UID %s -> %s%s", str, rfid_tag_name(tag), learned ? " (guardada ahora)" : "");
    telemetry_set_str("etiqueta", rfid_tag_name(tag));
    telemetry_set_str("uid", str);
    tb_http_send_now();
    ui_show_status(rfid_tag_name(tag), learned ? "Guardada" : "Etiqueta leida", compact);
    buzzer_play(learned ? BUZZER_ENTRADA
                        : (tag == RFID_TAG_DESCONOCIDA ? BUZZER_ERROR : BUZZER_AVISO));

    /* Lo ultimo: asi la mision, al enterarse, puede poner su pantalla y su
     * pitido encima de los de aqui. */
    s_read_stamp = (((s_read_stamp >> 8) + 1) << 8) | (uint32_t)tag;
}

static void handle_forget(void)
{
    rfid_tags_forget(&s_tags);
    tags_erase();
    s_last = RFID_TAG_DESCONOCIDA;
    ESP_LOGW(TAG, "Etiquetas olvidadas: la proxima sera EXTERIOR y la siguiente INTERIOR");
    ui_show_status("Etiquetas", "olvidadas", "Acerca la EXT.");
}

static void rfid_task(void *arg)
{
    rfid_msg_t msg;
    while (1) {
        if (xQueueReceive(s_queue, &msg, portMAX_DELAY) == pdTRUE) {
            if (msg.forget) {
                handle_forget();
            } else {
                handle_read(&msg.uid);
            }
        }
    }
}

/* Callback de la libreria: solo copia el UID y lo pasa a la tarea rfid. */
static void on_picc_state_changed(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    const rc522_picc_state_changed_event_t *event = data;
    const rc522_picc_t *picc = event->picc;

    if (picc->state == RC522_PICC_STATE_ACTIVE) {
        rfid_msg_t msg = { .forget = false };
        msg.uid.len = picc->uid.length <= RFID_UID_MAX ? picc->uid.length : 0;
        memcpy(msg.uid.bytes, picc->uid.value, msg.uid.len);
        if (xQueueSend(s_queue, &msg, 0) != pdTRUE) {
            ESP_LOGW(TAG, "Cola llena: lectura descartada");
        }
    } else if (picc->state == RC522_PICC_STATE_IDLE && event->old_state >= RC522_PICC_STATE_ACTIVE) {
        ESP_LOGD(TAG, "Etiqueta retirada");
    }
}

/* ---- API ---- */

void rfid_init(void)
{
    if (s_started) {
        return;
    }
    s_started = true;

    tags_load();
    log_saved_tags();

    /* La cola antes que la tarea y que el lector (ver Gotchas del zumbador). */
    s_queue = xQueueCreate(QUEUE_LEN, sizeof(rfid_msg_t));
    if (!s_queue || xTaskCreate(rfid_task, "rfid", 3072, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "No se pudo crear la tarea rfid: sin lector");
        return;
    }

    /* El bus lo crea la libreria (VSPI = SPI3_HOST). Los pines quad a -1:
     * a 0 se quedaria con el GPIO0. */
    static spi_bus_config_t bus = {
        .miso_io_num = CONFIG_RUMBA_RFID_MISO_GPIO,
        .mosi_io_num = CONFIG_RUMBA_RFID_MOSI_GPIO,
        .sclk_io_num = CONFIG_RUMBA_RFID_SCK_GPIO,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
    };
    static rc522_spi_config_t driver_config = {
        .host_id = SPI3_HOST,
        .bus_config = &bus,
        .dev_config = {
            .spics_io_num = CONFIG_RUMBA_RFID_CS_GPIO,
        },
        .rst_io_num = CONFIG_RUMBA_RFID_RST_GPIO,
    };

    esp_err_t err = rc522_spi_create(&driver_config, &s_driver);
    if (err == ESP_OK) {
        err = rc522_driver_install(s_driver);
    }
    if (err == ESP_OK) {
        rc522_config_t scanner_config = { .driver = s_driver };
        err = rc522_create(&scanner_config, &s_scanner);
    }
    if (err == ESP_OK) {
        err = rc522_register_events(s_scanner, RC522_EVENT_PICC_STATE_CHANGED,
                                    on_picc_state_changed, NULL);
    }
    if (err == ESP_OK) {
        err = rc522_start(s_scanner);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "No se pudo arrancar el RC522 (%s): sin lector", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "RC522 listo (SCK=%d MISO=%d MOSI=%d CS=%d RST=%d)",
             CONFIG_RUMBA_RFID_SCK_GPIO, CONFIG_RUMBA_RFID_MISO_GPIO,
             CONFIG_RUMBA_RFID_MOSI_GPIO, CONFIG_RUMBA_RFID_CS_GPIO,
             CONFIG_RUMBA_RFID_RST_GPIO);
}

rfid_tag_t rfid_last_tag(void)
{
    return s_last;
}

bool rfid_poll(uint32_t *seq, rfid_tag_t *tag)
{
    const uint32_t stamp = s_read_stamp;
    const uint32_t n = stamp >> 8;
    if (n == *seq) {
        return false;
    }
    *seq = n;
    *tag = (rfid_tag_t)(stamp & 0xff);
    return true;
}

void rfid_forget(void)
{
    if (!s_queue) {
        return;
    }
    rfid_msg_t msg = { .forget = true };
    xQueueSend(s_queue, &msg, portMAX_DELAY);
}

#else /* !CONFIG_RUMBA_USE_RFID: no se toca el bus y nunca hay etiqueta */

void rfid_init(void)
{
}

rfid_tag_t rfid_last_tag(void)
{
    return RFID_TAG_DESCONOCIDA;
}

bool rfid_poll(uint32_t *seq, rfid_tag_t *tag)
{
    return false;
}

void rfid_forget(void)
{
}

#endif
