#include "tb_rpc.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "sdkconfig.h"

#include "buzzer.h"
#include "mission.h"
#include "ota.h"
#include "rfid.h"
#include "tb_http.h"
#include "ui.h"

#define RPC_CHECK_FIRMWARE "checkFirmware"
#define RPC_BUZZER         "buzzer"
#define RPC_RFID_RESET     "rfidReset"
#define RPC_BEGIN          "iniciar"
#define RPC_GO             "irPiso"
#define RPC_PAUSE          "pausa"
#define RPC_CANCEL         "cancelar"
#define RPC_SAVING         "ahorro"
#define POLL_TIMEOUT_MS    20000
#define STR_(x) #x
#define STR(x)  STR_(x)
#define TB_RPC_POLL_URL    TB_API_URL "/rpc?timeout=" STR(POLL_TIMEOUT_MS)
#define RETRY_DELAY_MS     5000
/* Silencio entre patron y patron en la demo del zumbador. */
#define DEMO_GAP_MS        800

static const char *TAG = "TB_RPC";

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
    body[0] = '\0';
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

/* Contesta la orden id con json. Devuelve true si ThingsBoard respondio 200. */
static bool reply(long id, const char *json)
{
    char url[160];
    snprintf(url, sizeof(url), TB_API_URL "/rpc/%ld", id);
    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 5000,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, json, strlen(json));

    esp_err_t err = esp_http_client_perform(client);
    int status = err == ESP_OK ? esp_http_client_get_status_code(client) : 0;
    esp_http_client_cleanup(client);
    if (status != 200) {
        ESP_LOGW(TAG, "No se pudo contestar la orden %ld (%s, HTTP %d)",
                 id, esp_err_to_name(err), status);
        return false;
    }
    return true;
}

/* Puntero al valor de "key": en body, saltando espacios; NULL si no esta.
 * Como en tb_attr.c, basta con buscar la clave: el JSON lo arma ThingsBoard. */
static const char *json_value(const char *body, const char *key)
{
    char pat[24];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(body, pat);
    if (!p) {
        return NULL;
    }
    p += strlen(pat);
    while (isspace((unsigned char)*p)) {
        p++;
    }
    if (*p != ':') {
        return NULL;
    }
    p++;
    while (isspace((unsigned char)*p)) {
        p++;
    }
    return p;
}

/* Copia en out (de out_len bytes, con el '\0') el texto entre comillas que
 * empieza en p. false si p no apunta a '"' o el texto no cabe. Sin escapes:
 * los textos que se esperan son nombres sencillos. */
static bool json_string(const char *p, char *out, size_t out_len)
{
    if (!p || *p != '"') {
        return false;
    }
    p++;
    const char *q = strchr(p, '"');
    if (!q || (size_t)(q - p) >= out_len) {
        return false;
    }
    memcpy(out, p, q - p);
    out[q - p] = '\0';
    return true;
}

/* Saca el id y el metodo de {"id":7,"method":"checkFirmware","params":{}}.
 * Devuelve false si falta alguno. */
static bool parse_rpc(const char *body, long *id, char *method, size_t method_len)
{
    const char *p = json_value(body, "id");
    if (!p) {
        return false;
    }
    char *end;
    *id = strtol(p, &end, 10);
    if (end == p) {
        return false;
    }

    return json_string(json_value(body, "method"), method, method_len);
}

/* Hace sonar todos los patrones seguidos, mostrando en la OLED cual suena.
 * Bloquea unos 6 s: mientras tanto no se escuchan otras ordenes. */
static void buzzer_demo(void)
{
    char step[17];
    for (int i = 0; i < BUZZER_COUNT; i++) {
        snprintf(step, sizeof(step), "%d de %d", i + 1, BUZZER_COUNT);
        ui_show_status("Prueba zumbador", buzzer_pattern_name(i), step);
        buzzer_play(i);
        vTaskDelay(pdMS_TO_TICKS(buzzer_pattern_duration_ms(i) + DEMO_GAP_MS));
    }
    ui_show_status("Prueba zumbador", "Terminada", NULL);
}

/* Orden "buzzer":
 *   - params {} (o sin patron): demo, todos los patrones seguidos. Es lo que
 *     manda el boton "Probar zumbador" del dashboard.
 *   - params {"patron":"aviso"} o "aviso": solo ese patron.
 * Con un patron que no existe no contesta: el boton de ThingsBoard da error. */
static void handle_buzzer(long id, const char *body)
{
    char name[16];
    const char *p = json_value(body, "patron");
    if (!p) {
        p = json_value(body, "params");
        if (!p || *p != '"') {
            /* Se contesta antes: la demo dura mas que el timeout del boton. */
            reply(id, "{\"result\":\"demo\"}");
            buzzer_demo();
            return;
        }
    }
    buzzer_pattern_t pattern;
    if (!json_string(p, name, sizeof(name)) || !buzzer_pattern_parse(name, &pattern)) {
        ESP_LOGW(TAG, "Orden buzzer sin un patron valido, se ignora: %s", body);
        return;
    }
    const char *pattern_name = buzzer_pattern_name(pattern);
    buzzer_play(pattern);
    ui_show_status("Prueba zumbador", "Patron:", pattern_name);

    char json[48];
    snprintf(json, sizeof(json), "{\"result\":\"%s\"}", pattern_name);
    reply(id, json);
}

/* Orden "iniciar": el robot pasa a REPOSO en el piso 0. */
static void handle_begin(long id)
{
    reply(id, mission_begin() ? "{\"result\":\"iniciado en el piso 0\"}"
                              : "{\"result\":\"rechazada: hay un viaje en curso\"}");
}

/* Orden "irPiso": params {"piso":N} (o N a secas, con o sin comillas).
 * Contesta siempre, para que el dashboard diga si ha empezado o por que no. */
static void handle_go(long id, const char *body)
{
    const char *p = json_value(body, "piso");
    if (!p) {
        p = json_value(body, "params");
    }
    if (p && *p == '"') {
        p++;
    }
    char *end = NULL;
    long floor = p ? strtol(p, &end, 10) : 0;
    if (!p || end == p) {
        ESP_LOGW(TAG, "Orden irPiso sin piso: %s", body);
        reply(id, "{\"result\":\"falta el piso: params {\\\"piso\\\":N}\"}");
        return;
    }
    char json[96];
    switch (mission_go((int)floor)) {
    case MISSION_GO_OK:
        snprintf(json, sizeof(json), "{\"result\":\"viaje al piso %ld iniciado\"}", floor);
        break;
    case MISSION_GO_NO_INICIADA:
        snprintf(json, sizeof(json), "{\"result\":\"rechazada: primero Iniciar mision\"}");
        break;
    case MISSION_GO_EN_CURSO:
        snprintf(json, sizeof(json), "{\"result\":\"rechazada: hay un viaje en curso\"}");
        break;
    case MISSION_GO_FUERA:
        snprintf(json, sizeof(json), "{\"result\":\"rechazada: el piso va de 0 a %d\"}",
                 CONFIG_RUMBA_MISSION_MAX_FLOOR);
        break;
    case MISSION_GO_MISMO_PISO:
    default:
        snprintf(json, sizeof(json), "{\"result\":\"rechazada: ya esta en el piso %ld\"}",
                 floor);
        break;
    }
    reply(id, json);
}

static void handle_pause(long id)
{
    bool paused;
    if (!mission_toggle_pause(&paused)) {
        reply(id, "{\"result\":\"no hay viaje en curso\"}");
        return;
    }
    reply(id, paused ? "{\"result\":\"pausado\"}" : "{\"result\":\"reanudado\"}");
}

static void handle_cancel(long id)
{
    reply(id, mission_cancel() ? "{\"result\":\"cancelado\"}"
                               : "{\"result\":\"no hay viaje en curso\"}");
}

/* Orden "ahorro": activa el modo ahorro o lo quita (ver power.h). */
static void handle_saving(long id)
{
#if CONFIG_RUMBA_POWER_SAVE
    bool saving;
    if (!mission_toggle_saving(&saving)) {
        reply(id, "{\"result\":\"rechazada: hay un viaje en curso\"}");
        return;
    }
    reply(id, saving ? "{\"result\":\"modo ahorro activado\"}"
                     : "{\"result\":\"modo ahorro desactivado\"}");
#else
    reply(id, "{\"result\":\"rechazada: modo ahorro desactivado en menuconfig\"}");
#endif
}

static void tb_rpc_task(void *arg)
{
    char body[256];
    char method[32];
    int status = 0;

    while (1) {
        /* Bloquea hasta POLL_TIMEOUT_MS: por eso va en su propia tarea. El
         * timeout del cliente es algo mayor para que corte ThingsBoard. */
        esp_err_t err = http_get(TB_RPC_POLL_URL, POLL_TIMEOUT_MS + 5000,
                                 body, sizeof(body), &status);
        if (err == ESP_OK && status == 408) {
            continue; /* ninguna orden en POLL_TIMEOUT_MS: volver a esperar */
        }
        if (err != ESP_OK || status != 200) {
            ESP_LOGW(TAG, "Long polling fallo (%s, HTTP %d), reintento",
                     esp_err_to_name(err), status);
            vTaskDelay(pdMS_TO_TICKS(RETRY_DELAY_MS));
            continue;
        }

        long id;
        if (!parse_rpc(body, &id, method, sizeof(method))) {
            ESP_LOGW(TAG, "Orden sin id o metodo, se ignora: %s", body);
            vTaskDelay(pdMS_TO_TICKS(RETRY_DELAY_MS));
            continue;
        }
        ESP_LOGI(TAG, "Orden %ld de ThingsBoard: %s", id, method);
        if (strcmp(method, RPC_SAVING) == 0) {
            handle_saving(id);
            continue;
        }
        /* Cualquier otra orden despierta al robot del modo ahorro (OLED,
         * lector y FC-51 otra vez en marcha) antes de atenderla. */
        mission_wake();
        if (strcmp(method, RPC_BUZZER) == 0) {
            handle_buzzer(id, body);
            continue;
        }
        if (strcmp(method, RPC_BEGIN) == 0) {
            handle_begin(id);
            continue;
        }
        if (strcmp(method, RPC_GO) == 0) {
            handle_go(id, body);
            continue;
        }
        if (strcmp(method, RPC_PAUSE) == 0) {
            handle_pause(id);
            continue;
        }
        if (strcmp(method, RPC_CANCEL) == 0) {
            handle_cancel(id);
            continue;
        }
        if (strcmp(method, RPC_RFID_RESET) == 0) {
            rfid_forget();
            reply(id, "{\"result\":\"etiquetas olvidadas\"}");
            continue;
        }
        if (strcmp(method, RPC_CHECK_FIRMWARE) != 0) {
            /* Sin contestar: el boton de ThingsBoard lo muestra como error. */
            ESP_LOGW(TAG, "Metodo \"%s\" desconocido, se ignora", method);
            continue;
        }

        /* Se contesta antes de comprobar: si hay version nueva,
         * ota_check_and_update() reinicia sin volver, y la descarga tarda mas
         * que el timeout del boton. El resultado sale en el log. */
        reply(id, "{\"result\":\"comprobando\"}");
        ota_check_and_update();
        ESP_LOGI(TAG, "Comprobacion por RPC terminada (pila libre minima: %u bytes)",
                 (unsigned)uxTaskGetStackHighWaterMark(NULL));
    }
}

void tb_rpc_start(void)
{
    /* La de ota_sched (ota_check_and_update() corre aqui) mas 1 KB por los
     * buffers de esta tarea. */
    if (xTaskCreate(tb_rpc_task, "tb_rpc", 7168, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "No se pudo crear la tarea tb_rpc: sin ordenes RPC");
    }
}
