#include "tb_attr.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_http_client.h"
#include "esp_log.h"

#include "tb_http.h"

#define TB_ATTR_KEY      "periodo_s"
#define TB_ATTR_GET_URL  TB_API_URL "/attributes?sharedKeys=" TB_ATTR_KEY
#define POLL_TIMEOUT_MS  20000
#define STR_(x) #x
#define STR(x)  STR_(x)
#define TB_ATTR_POLL_URL TB_API_URL "/attributes/updates?timeout=" STR(POLL_TIMEOUT_MS)
#define RETRY_DELAY_MS   5000

static const char *TAG = "TB_ATTR";

/* GET a url; deja el cuerpo (terminado en '\0') en body y el codigo HTTP en
 * *status. timeout_ms es lo maximo que se espera la respuesta. */
static esp_err_t http_get(const char *url, int timeout_ms, char *body, int body_len, int *status)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = timeout_ms,
    };
    *status = 0;
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    esp_err_t err = esp_http_client_open(client, 0);
    if (err == ESP_OK) {
        if (esp_http_client_fetch_headers(client) < 0) {
            err = ESP_FAIL;
        } else {
            int n = esp_http_client_read_response(client, body, body_len - 1);
            body[n > 0 ? n : 0] = '\0';
            *status = esp_http_client_get_status_code(client);
        }
    }
    esp_http_client_cleanup(client);
    return err;
}

/* Saca periodo_s de {"shared":{"periodo_s":N}}; -1 si no viene. Basta con
 * buscar la clave: la respuesta es pequena y su forma la fija ThingsBoard. */
static int parse_period(const char *body)
{
    const char *p = strstr(body, "\"" TB_ATTR_KEY "\":");
    if (!p) {
        return -1;
    }
    p += strlen("\"" TB_ATTR_KEY "\":");
    if (*p == '"') {
        p++; /* por si el atributo se creo como texto ("5") */
    }
    char *end;
    long v = strtol(p, &end, 10);
    return end == p ? -1 : (int)v;
}

/* Una sola lectura de periodo_s. Devuelve su valor, sin comprobar el rango,
 * o -1 si no se pudo leer. */
static int fetch_period(void)
{
    char body[128];
    int status = 0;
    if (http_get(TB_ATTR_GET_URL, 5000, body, sizeof(body), &status) != ESP_OK
        || status != 200) {
        ESP_LOGW(TAG, "No se pudo leer " TB_ATTR_KEY " (HTTP %d)", status);
        return -1;
    }
    ESP_LOGI(TAG, "Valor en ThingsBoard: %s", body);
    return parse_period(body);
}

bool tb_attr_get_shared(const char *keys, char *body, int body_len)
{
    char url[160];
    snprintf(url, sizeof(url), TB_API_URL "/attributes?sharedKeys=%s", keys);
    int status = 0;
    if (http_get(url, 5000, body, body_len, &status) != ESP_OK || status != 200) {
        ESP_LOGW(TAG, "No se pudieron leer %s (HTTP %d)", keys, status);
        return false;
    }
    return true;
}

static void apply_period(int s)
{
    if (s < 0) {
        return; /* otro atributo, o periodo_s borrado */
    }
    if (!tb_http_set_period(s)) {
        ESP_LOGW(TAG, TB_ATTR_KEY "=%d fuera de rango [%d, %d], se ignora",
                 s, TB_PERIOD_MIN_S, TB_PERIOD_MAX_S);
    }
}

static void tb_attr_task(void *arg)
{
    char body[128];
    int status = 0;
    bool need_fetch = true; /* leer el valor actual: al arrancar y tras un fallo */

    while (1) {
        if (need_fetch) {
            int s = fetch_period();
            if (s >= 0) {
                apply_period(s);
                need_fetch = false;
            } else {
                vTaskDelay(pdMS_TO_TICKS(RETRY_DELAY_MS));
            }
            continue;
        }

        /* Bloquea hasta POLL_TIMEOUT_MS: por eso va en su propia tarea. El
         * timeout del cliente es algo mayor para que corte ThingsBoard. */
        esp_err_t err = http_get(TB_ATTR_POLL_URL, POLL_TIMEOUT_MS + 5000,
                                 body, sizeof(body), &status);
        if (err == ESP_OK && status == 200) {
            ESP_LOGI(TAG, "Cambio desde ThingsBoard: %s", body);
            apply_period(parse_period(body));
        } else if (err == ESP_OK && status == 408) {
            /* sin cambios en POLL_TIMEOUT_MS: volver a esperar */
        } else {
            /* Mientras no escuchabamos pudo cambiar: releer el valor. */
            ESP_LOGW(TAG, "Long polling fallo (%s, HTTP %d), reintento",
                     esp_err_to_name(err), status);
            need_fetch = true;
            vTaskDelay(pdMS_TO_TICKS(RETRY_DELAY_MS));
        }
    }
}

void tb_attr_start(void)
{
    xTaskCreate(tb_attr_task, "tb_attr", 4096, NULL, 5, NULL);
}
