#include "ota.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_app_desc.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "nvs.h"

#include "tb_attr.h"
#include "tb_http.h"
#include "time_sync.h"

#define OTA_ATTR_KEYS "fw_title,fw_version,fw_size"
#define OTA_BUF_SIZE  1024

/* Antes de reiniciar en la version nueva se guarda en NVS cual
 * es; al arrancar, ota_report_boot() la compara con la que arranco. */
#define NVS_NAMESPACE   "ota"
#define NVS_KEY_PENDING "pendiente"

/* Comprobacion programada: se mira el reloj cada SCHED_POLL_MS (menos de un
 * minuto). Si falla (sin WiFi, ThingsBoard caido...), se reintenta cada
 * SCHED_RETRY_MS, hasta SCHED_MAX_TRIES intentos ese dia. */
#define SCHED_POLL_MS   20000
#define SCHED_RETRY_MS  (5 * 60 * 1000)
#define SCHED_MAX_TRIES 3
#define SCHED_MINUTES   (OTA_HORA * 60 + OTA_MINUTO) /* desde medianoche */

static const char *TAG = "OTA";

/* Estaticos y no en la pila: las tareas que comprueban (main, ota_sched,
 * tb_rpc) tienen la justa. Los comparten todas, asi que solo se usan con s_lock. */
static char s_buf[OTA_BUF_SIZE];
static char s_url[256];
static esp_app_desc_t s_new_app;
static SemaphoreHandle_t s_lock;
static StaticSemaphore_t s_lock_mem;

/* Copia en out el valor de texto de "key":"valor"; false si no esta. Como en
 * tb_attr.c, basta con buscar la clave: la respuesta la arma ThingsBoard. */
static bool json_str(const char *body, const char *key, char *out, size_t out_len)
{
    char pat[32];
    snprintf(pat, sizeof(pat), "\"%s\":\"", key);
    const char *p = strstr(body, pat);
    if (!p) {
        return false;
    }
    p += strlen(pat);
    const char *end = strchr(p, '"');
    if (!end || (size_t)(end - p) >= out_len) {
        return false;
    }
    memcpy(out, p, end - p);
    out[end - p] = '\0';
    return true;
}

/* Valor numerico de "key":N; -1 si no esta. */
static long json_int(const char *body, const char *key)
{
    char pat[32];
    snprintf(pat, sizeof(pat), "\"%s\":", key);
    const char *p = strstr(body, pat);
    if (!p) {
        return -1;
    }
    p += strlen(pat);
    char *end;
    long v = strtol(p, &end, 10);
    return end == p ? -1 : v;
}

/* Descarga s_url y la escribe en la ranura de h. Devuelve true si llegaron
 * exactamente size bytes y todos se escribieron. */
static bool download(esp_ota_handle_t h, long size)
{
    esp_http_client_config_t cfg = {
        .url = s_url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 10000,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    long total = 0;
    bool ok = false;

    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "No se pudo conectar (%s)", esp_err_to_name(err));
        goto out;
    }
    esp_http_client_fetch_headers(client);
    int status = esp_http_client_get_status_code(client);
    if (status != 200) {
        ESP_LOGE(TAG, "ThingsBoard respondio HTTP %d a la descarga", status);
        goto out;
    }

    int next_pct = 10;
    while (1) {
        /* 0 = fin del cuerpo (o conexion cerrada); el tamano dira si llego todo. */
        int n = esp_http_client_read(client, s_buf, sizeof(s_buf));
        if (n < 0) {
            ESP_LOGE(TAG, "Error leyendo la descarga tras %ld bytes", total);
            goto out;
        }
        if (n == 0) {
            break;
        }
        err = esp_ota_write(h, s_buf, n);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Error escribiendo en flash (%s)", esp_err_to_name(err));
            goto out;
        }
        total += n;
        if (total * 100 / size >= next_pct) {
            ESP_LOGI(TAG, "Descargado %ld%% (%ld/%ld bytes)", total * 100 / size, total, size);
            next_pct += 10;
        }
    }
    if (total != size) {
        ESP_LOGE(TAG, "Descarga incompleta: %ld de %ld bytes", total, size);
        goto out;
    }
    ok = true;

out:
    esp_http_client_cleanup(client);
    return ok;
}

void ota_init(void)
{
    s_lock = xSemaphoreCreateMutexStatic(&s_lock_mem);
}

void ota_log_version(void)
{
    const esp_app_desc_t *app = esp_app_get_description();
    ESP_LOGI(TAG, "Firmware %s %s (ranura %s)", app->project_name, app->version,
             esp_ota_get_running_partition()->label);
}

/* Estado de la actualizacion con la telemetria que espera la OTA
 * de ThingsBoard: fw_state y, si fallo, fw_error (error NULL si no). */
static void report_state(const char *state, const char *error)
{
    char json[160];
    if (error) {
        snprintf(json, sizeof(json), "{\"fw_state\":\"%s\",\"fw_error\":\"%s\"}", state, error);
    } else {
        snprintf(json, sizeof(json), "{\"fw_state\":\"%s\"}", state);
    }
    tb_http_send_telemetry(json);
}

/* Guarda la version que se va a arrancar, para informar del resultado tras el
 * reinicio. Si no se puede, se instala igual: solo se pierde ese informe. */
static void save_pending(const char *version)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        err = nvs_set_str(nvs, NVS_KEY_PENDING, version);
        if (err == ESP_OK) {
            err = nvs_commit(nvs);
        }
        nvs_close(nvs);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "No se pudo guardar la version pendiente (%s): tras reiniciar "
                 "no se informara del resultado", esp_err_to_name(err));
    }
}

void ota_report_boot(void)
{
    const esp_app_desc_t *app = esp_app_get_description();
    char pending[sizeof(app->version)] = "";
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
        size_t len = sizeof(pending);
        if (nvs_get_str(nvs, NVS_KEY_PENDING, pending, &len) != ESP_OK) {
            pending[0] = '\0'; /* sin actualizacion pendiente */
        }
        nvs_close(nvs);
    }

    char json[256];
    int n = snprintf(json, sizeof(json), "{\"current_fw_title\":\"%s\",\"current_fw_version\":\"%s\"",
                     app->project_name, app->version);
    if (pending[0] && strcmp(pending, app->version) == 0) {
        ESP_LOGI(TAG, "Actualizacion a %s completada", pending);
        n += snprintf(json + n, sizeof(json) - n, ",\"fw_state\":\"UPDATED\"");
    } else if (pending[0]) {
        ESP_LOGE(TAG, "Se instalo la %s pero ha arrancado la %s", pending, app->version);
        n += snprintf(json + n, sizeof(json) - n,
                      ",\"fw_state\":\"FAILED\",\"fw_error\":\"arranco la %s en vez de la %s\"",
                      app->version, pending);
    }
    snprintf(json + n, sizeof(json) - n, "}");

    /* La marca se borra solo si el resultado llego: si no, se informa en el
     * siguiente arranque. */
    if (tb_http_send_telemetry(json) && pending[0]
        && nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) == ESP_OK) {
        nvs_erase_key(nvs, NVS_KEY_PENDING);
        nvs_commit(nvs);
        nvs_close(nvs);
    }
}

/* El cuerpo de ota_check_and_update(), con s_lock ya tomado. */
static bool check_and_update(void)
{
    const esp_app_desc_t *app = esp_app_get_description();
    char title[64];
    char version[sizeof(app->version)];

    if (!tb_attr_get_shared(OTA_ATTR_KEYS, s_buf, sizeof(s_buf))) {
        return false; /* sin respuesta de ThingsBoard */
    }
    if (!json_str(s_buf, "fw_version", version, sizeof(version))
        || !json_str(s_buf, "fw_title", title, sizeof(title))) {
        ESP_LOGI(TAG, "Sin firmware asignado en ThingsBoard");
        return true;
    }
    /* Distinta, no "mayor": el paquete asignado en ThingsBoard es la version
     * que debe tener el device (asi tambien se puede volver atras). */
    if (strcmp(version, app->version) == 0) {
        ESP_LOGI(TAG, "Ya tiene la version asignada en ThingsBoard (%s)", version);
        return true;
    }
    long size = json_int(s_buf, "fw_size");

    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    if (!part) {
        ESP_LOGE(TAG, "No hay ranura OTA libre: revisar partitions.csv");
        report_state("FAILED", "no hay ranura OTA libre");
        return false;
    }
    if (size <= 0 || size > part->size) {
        ESP_LOGE(TAG, "fw_size=%ld no cabe en la ranura %s (%lu bytes)",
                 size, part->label, (unsigned long)part->size);
        report_state("FAILED", "fw_size no valido o no cabe en la ranura");
        return false;
    }
    ESP_LOGI(TAG, "Version nueva en ThingsBoard: %s %s (%ld bytes); actual %s. Se instala en %s",
             title, version, size, app->version, part->label);
    report_state("DOWNLOADING", NULL);

    esp_ota_handle_t h;
    esp_err_t err = esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_begin fallo (%s)", esp_err_to_name(err));
        report_state("FAILED", "esp_ota_begin fallo");
        return false;
    }
    snprintf(s_url, sizeof(s_url), TB_API_URL "/firmware?title=%s&version=%s", title, version);
    if (!download(h, size)) {
        esp_ota_abort(h);
        report_state("FAILED", "descarga fallida o incompleta");
        return false;
    }
    report_state("DOWNLOADED", NULL);
    /* Valida la imagen (cabecera y su SHA-256 interno); libera h siempre. */
    err = esp_ota_end(h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "La imagen descargada no es valida (%s)", esp_err_to_name(err));
        report_state("FAILED", "la imagen descargada no es valida");
        return false;
    }

    /* Un binario de otro proyecto arrancaria sin esta OTA (solo se arreglaria
     * por cable); uno con otra version volveria a instalarse en cada arranque. */
    if (esp_ota_get_partition_description(part, &s_new_app) != ESP_OK) {
        ESP_LOGE(TAG, "No se pudo leer la descripcion del firmware descargado");
        report_state("FAILED", "no se pudo leer la descripcion del firmware descargado");
        return false;
    }
    if (strcmp(s_new_app.project_name, app->project_name) != 0) {
        ESP_LOGE(TAG, "El binario es del proyecto \"%s\", no de \"%s\": no se instala",
                 s_new_app.project_name, app->project_name);
        report_state("FAILED", "el binario es de otro proyecto");
        return false;
    }
    if (strcmp(s_new_app.version, version) != 0) {
        ESP_LOGE(TAG, "El binario dice ser la version %s, no la %s asignada: no se instala "
                 "(revisar version= en firmware.txt al compilar)", s_new_app.version, version);
        report_state("FAILED", "el binario no es la version asignada");
        return false;
    }
    report_state("VERIFIED", NULL);

    err = esp_ota_set_boot_partition(part);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_set_boot_partition fallo (%s)", esp_err_to_name(err));
        report_state("FAILED", "esp_ota_set_boot_partition fallo");
        return false;
    }
    save_pending(version);
    report_state("UPDATING", NULL);
    ESP_LOGI(TAG, "Actualizado a %s; reiniciando", version);
    esp_restart();
}

bool ota_check_and_update(void)
{
    if (!s_lock) {
        ESP_LOGE(TAG, "Falta llamar a ota_init(): no se comprueba el firmware");
        return false;
    }
    /* Si otra tarea esta comprobando, se espera a que acabe. */
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool ok = check_and_update();
    xSemaphoreGive(s_lock);
    return ok;
}

/* Identifica el dia de t: distinto para cada dia, tambien al cambiar de ano. */
static int day_of(const struct tm *t)
{
    return (t->tm_year + 1900) * 1000 + t->tm_yday;
}

/* true si en t ya ha llegado (o pasado) la hora programada de ese dia. Con
 * "ya pasada" y no "es justo ese minuto" no se pierde la comprobacion si el
 * reloj se salta el minuto: resincronizacion SNTP, o 02:00-02:59 el dia del
 * cambio al horario de verano, que no existe (salta de 02:00 a 03:00). */
static bool sched_time_reached(const struct tm *t)
{
    return t->tm_hour * 60 + t->tm_min >= SCHED_MINUTES;
}

/* A diario a las OTA_HORA:OTA_MINUTO (hora de Madrid) se lanza la
 * misma comprobacion que al arrancar, sin reiniciar antes. La hora sale de
 * internet por SNTP (time_sync.c); hasta tenerla no se programa nada. */
static void ota_sched_task(void *arg)
{
    ESP_LOGI(TAG, "Comprobacion programada a diario a las %02d:%02d (hora de Madrid)",
             OTA_HORA, OTA_MINUTO);

    while (!time_sync_wait(SCHED_POLL_MS)) {
        ESP_LOGW(TAG, "Sin hora de " TIME_SYNC_SERVER " todavia; sigo esperando");
    }
    time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    ESP_LOGI(TAG, "Hora sincronizada: %04d-%02d-%02d %02d:%02d:%02d",
             t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);

    /* La comprobacion del arranque (app_main, antes de lanzar esta tarea)
     * cuenta como la del dia si se hizo con la hora programada ya pasada: asi
     * no se repite nada mas tener hora. Si fue antes, toca la de ese dia. */
    time_t boot = now - (time_t)(esp_timer_get_time() / 1000000);
    struct tm b;
    localtime_r(&boot, &b);
    int done_day = sched_time_reached(&b) ? day_of(&b) : -1; /* una al dia */

    int try_day = -1;        /* dia de los intentos en curso */
    int tries = 0;
    int64_t next_try_us = 0; /* esp_timer: no le afectan los saltos del reloj */
    while (1) {
        now = time(NULL);
        localtime_r(&now, &t);
        int today = day_of(&t);
        if (today != done_day && sched_time_reached(&t) && esp_timer_get_time() >= next_try_us) {
            if (today != try_day) {
                try_day = today;
                tries = 0;
            }
            tries++;
            ESP_LOGI(TAG, "Hora programada (%02d:%02d): compruebo el firmware", OTA_HORA, OTA_MINUTO);
            if (ota_check_and_update()) { /* si instala, reinicia */
                done_day = today;
            } else if (tries >= SCHED_MAX_TRIES) {
                ESP_LOGW(TAG, "La comprobacion programada fallo %d veces; hasta manana", tries);
                done_day = today;
            } else {
                ESP_LOGW(TAG, "La comprobacion programada fallo; reintento en %d min",
                         SCHED_RETRY_MS / 60000);
                next_try_us = esp_timer_get_time() + (int64_t)SCHED_RETRY_MS * 1000;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(SCHED_POLL_MS));
    }
}

void ota_schedule_start(void)
{
    /* Misma pila que la tarea main: ota_check_and_update() corre aqui. */
    if (xTaskCreate(ota_sched_task, "ota_sched", 6144, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "No se pudo crear la tarea ota_sched: sin comprobacion programada");
    }
}
