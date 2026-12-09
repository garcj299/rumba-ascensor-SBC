#include "rfid.h"

#include "sdkconfig.h"

#if CONFIG_RUMBA_USE_RFID

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/gpio.h"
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

/* Lo que llega a la tarea rfid: una etiqueta leida, la orden de olvidar o la
 * de apagar/encender el lector (modo ahorro). Asi s_tags y s_scanner solo los
 * toca esa tarea y no hace falta mutex. */
typedef enum {
    RFID_MSG_READ = 0,
    RFID_MSG_FORGET,
    RFID_MSG_SLEEP,
    RFID_MSG_WAKE,
} rfid_msg_kind_t;

typedef struct {
    rfid_msg_kind_t kind;
    rfid_uid_t uid; /* solo con RFID_MSG_READ */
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
static rc522_handle_t s_scanner; /* NULL si el lector esta parado */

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

/* Callback de la libreria: solo copia el UID y lo pasa a la tarea rfid. */
static void on_picc_state_changed(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    const rc522_picc_state_changed_event_t *event = data;
    const rc522_picc_t *picc = event->picc;

    if (picc->state == RC522_PICC_STATE_ACTIVE) {
        rfid_msg_t msg = { .kind = RFID_MSG_READ };
        msg.uid.len = picc->uid.length <= RFID_UID_MAX ? picc->uid.length : 0;
        memcpy(msg.uid.bytes, picc->uid.value, msg.uid.len);
        if (xQueueSend(s_queue, &msg, 0) != pdTRUE) {
            ESP_LOGW(TAG, "Cola llena: lectura descartada");
        }
    } else if (picc->state == RC522_PICC_STATE_IDLE && event->old_state >= RC522_PICC_STATE_ACTIVE) {
        ESP_LOGD(TAG, "Etiqueta retirada");
    }
}

/* Crea el scanner sobre s_driver y lo arranca: reset del RC522 (por el pin
 * RST si lo hay), inicializacion y a buscar etiquetas. Al arrancar y al
 * salir del modo ahorro. */
static esp_err_t scanner_start(void)
{
    rc522_config_t scanner_config = { .driver = s_driver };
    esp_err_t err = rc522_create(&scanner_config, &s_scanner);
    if (err == ESP_OK) {
        err = rc522_register_events(s_scanner, RC522_EVENT_PICC_STATE_CHANGED,
                                    on_picc_state_changed, NULL);
    }
    if (err == ESP_OK) {
        err = rc522_start(s_scanner);
    }
    if (err != ESP_OK && s_scanner) {
        rc522_destroy(s_scanner);
        s_scanner = NULL;
    }
    return err;
}

/* Para el scanner (su tarea termina) y deja el RC522 en hard power-down. El
 * driver y el bus SPI siguen instalados para volver a arrancarlo. */
static void scanner_sleep(void)
{
    if (!s_scanner) {
        return;
    }
    rc522_pause(s_scanner);
    rc522_destroy(s_scanner); /* espera a que acabe su tarea */
    s_scanner = NULL;
#if CONFIG_RUMBA_RFID_RST_GPIO >= 0
    gpio_set_level(CONFIG_RUMBA_RFID_RST_GPIO, 0); /* NRSTPD bajo = hard power-down */
    ESP_LOGI(TAG, "RC522 apagado (hard power-down, RST=GPIO%d a 0)", CONFIG_RUMBA_RFID_RST_GPIO);
#else
    ESP_LOGI(TAG, "RC522 parado (sin pin RST: la antena sigue encendida)");
#endif
}

static void scanner_wake(void)
{
    if (s_scanner || !s_driver) {
        return;
    }
    /* rc522_start() hace el reset por el pin RST: lo sube y el RC522 arranca
     * de cero (el power-down borra sus registros). */
    esp_err_t err = scanner_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "No se pudo volver a arrancar el RC522 (%s): sin lector", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "RC522 encendido otra vez");
}

static void rfid_task(void *arg)
{
    rfid_msg_t msg;
    while (1) {
        if (xQueueReceive(s_queue, &msg, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        switch (msg.kind) {
        case RFID_MSG_READ:
            handle_read(&msg.uid);
            break;
        case RFID_MSG_FORGET:
            handle_forget();
            break;
        case RFID_MSG_SLEEP:
            scanner_sleep();
            break;
        case RFID_MSG_WAKE:
            scanner_wake();
            break;
        }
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

    /* La cola antes que la tarea y que el lector (ver Gotchas del zumbador).
     * 4 KB de pila: al salir del modo ahorro esta tarea vuelve a arrancar el
     * lector (rc522_create + rc522_start). */
    s_queue = xQueueCreate(QUEUE_LEN, sizeof(rfid_msg_t));
    if (!s_queue || xTaskCreate(rfid_task, "rfid", 4096, NULL, 5, NULL) != pdPASS) {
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
        err = scanner_start();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "No se pudo arrancar el RC522 (%s): sin lector", esp_err_to_name(err));
        s_driver = NULL; /* el modo ahorro no intentara encenderlo */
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
    rfid_msg_t msg = { .kind = RFID_MSG_FORGET };
    xQueueSend(s_queue, &msg, portMAX_DELAY);
}

void rfid_set_active(bool active)
{
    if (!s_queue) {
        return;
    }
    rfid_msg_t msg = { .kind = active ? RFID_MSG_WAKE : RFID_MSG_SLEEP };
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

void rfid_set_active(bool active)
{
    (void)active;
}

#endif
