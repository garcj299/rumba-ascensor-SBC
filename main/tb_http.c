#include "tb_http.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_http_client.h"
#include "esp_log.h"

#include "telemetry.h"

#define TB_TELEMETRY_URL TB_API_URL "/telemetry"

static const char *TAG = "TB_HTTP";

/* Periodo de envio en segundos; lo cambia tb_attr desde otra tarea. */
static volatile int s_period_s = CONFIG_TB_PERIOD_S;
static volatile bool s_saving; /* modo ahorro: periodo mas largo */
static TaskHandle_t s_task;

/* El periodo que se usa de verdad: el de periodo_s o, en modo ahorro, el
 * de ahorro si es mayor. */
static int period_in_use(void)
{
#if CONFIG_RUMBA_POWER_SAVE
    if (s_saving && CONFIG_RUMBA_POWER_TB_PERIOD_S > s_period_s) {
        return CONFIG_RUMBA_POWER_TB_PERIOD_S;
    }
#endif
    return s_period_s;
}

bool tb_http_send_telemetry(const char *json)
{
    esp_http_client_config_t cfg = {
        .url = TB_TELEMETRY_URL,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 5000,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, json, strlen(json));

    esp_err_t err = esp_http_client_perform(client);
    bool ok = false;
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Fallo al enviar %s (%s)", json, esp_err_to_name(err));
    } else if (esp_http_client_get_status_code(client) != 200) {
        /* 401 = token incorrecto o servidor equivocado. */
        ESP_LOGW(TAG, "ThingsBoard respondio HTTP %d",
                 esp_http_client_get_status_code(client));
    } else {
        ESP_LOGI(TAG, "Enviado %s", json);
        ok = true;
    }
    esp_http_client_cleanup(client);
    return ok;
}

static void tb_http_task(void *arg)
{
    /* Del tamano del peor caso (unos 3,4 KB, fuera de la pila): la tabla
     * entera siempre cabe. Solo lo usa esta tarea. */
    static char json[TELEMETRY_JSON_MAX];
    while (1) {
        /* Espera un periodo, o menos si tb_http_send_now() nos despierta:
         * asi un periodo nuevo o un cambio de estado salen en el acto. */
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(period_in_use() * 1000));
        telemetry_set_int("periodo_actual", period_in_use());
        if (telemetry_to_json(json, sizeof(json)) < 0) {
            ESP_LOGE(TAG, "La telemetria no cabe en %d bytes: no se envia", (int)sizeof(json));
            continue;
        }
        tb_http_send_telemetry(json);
    }
}

void tb_http_start(void)
{
    /* La copia de la tabla de telemetria (~1 KB) va en la pila. */
    xTaskCreate(tb_http_task, "tb_http", 6144, NULL, 5, &s_task);
}

void tb_http_set_saving(bool on)
{
    s_saving = on;
}

void tb_http_send_now(void)
{
    if (s_task) {
        xTaskNotifyGive(s_task);
    }
}

bool tb_http_set_period(int seconds)
{
    if (seconds < TB_PERIOD_MIN_S || seconds > TB_PERIOD_MAX_S) {
        return false;
    }
    if (seconds != s_period_s) {
        s_period_s = seconds;
        ESP_LOGI(TAG, "Periodo cambiado a %d s", seconds);
        tb_http_send_now();
    }
    return true;
}
