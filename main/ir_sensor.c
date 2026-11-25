#include "ir_sensor.h"

#include "sdkconfig.h"

#if CONFIG_RUMBA_USE_IR

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"

#include "buzzer.h"
#include "ir_debounce.h"
#include "tb_http.h"
#include "telemetry.h"

#define POLL_MS 20

/* Nivel del pin con obstaculo (el datasheet dice bajo). Con #if y no con
 * CONFIG_RUMBA_IR_ACTIVE_LOW ? ... : la opcion a "n" no define la macro. */
#if CONFIG_RUMBA_IR_ACTIVE_LOW
#define BLOCKED_LEVEL 0
#else
#define BLOCKED_LEVEL 1
#endif

static const char *TAG = "IR";

/* Lo escribe solo la tarea ir_sensor; lo leen las demas. */
static volatile bool s_blocked;
static bool s_started;

/* Lectura del pin traducida a "hay obstaculo", segun la polaridad. */
static bool read_blocked(void)
{
    return gpio_get_level(CONFIG_RUMBA_IR_GPIO) == BLOCKED_LEVEL;
}

/* Lo que se hace con cada estado nuevo (tambien con el inicial). */
static void publish(bool blocked)
{
    s_blocked = blocked;
    telemetry_set_bool("obstaculo", blocked);
    tb_http_send_now(); /* antes de tb_http_start() no hace nada */
    ESP_LOGI(TAG, "%s", blocked ? "obstaculo" : "libre");
}

static void ir_sensor_task(void *arg)
{
    ir_debounce_t d;
    ir_debounce_init(&d, s_blocked);
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        if (ir_debounce_update(&d, read_blocked())) {
            publish(d.stable);
#if CONFIG_RUMBA_IR_TEST_BEEP
            buzzer_play(BUZZER_AVISO);
#endif
        }
    }
}

void ir_sensor_init(void)
{
    if (s_started) {
        return;
    }
    s_started = true;
    /* OUT sale de un LM393, de colector abierto: el nivel alto lo pone una
     * resistencia del modulo. El pull-up interno no estorba y cubre el caso
     * de un modulo sin ella. GPIO34-39 son solo de entrada y no lo tienen. */
    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << CONFIG_RUMBA_IR_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_IS_VALID_OUTPUT_GPIO(CONFIG_RUMBA_IR_GPIO) ? GPIO_PULLUP_ENABLE
                                                                      : GPIO_PULLUP_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&cfg));

    ESP_LOGI(TAG, "FC-51 en GPIO%d (obstaculo = nivel %s)", CONFIG_RUMBA_IR_GPIO,
             BLOCKED_LEVEL ? "alto" : "bajo");
    /* Sin antirrebote: es solo el punto de partida, y la tarea corrige en
     * 60 ms si justo estaba rebotando. */
    publish(read_blocked());

    if (xTaskCreate(ir_sensor_task, "ir_sensor", 2560, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "No se pudo crear la tarea del FC-51: sin sensor de obstaculos");
    }
}

bool ir_sensor_blocked(void)
{
    return s_blocked;
}

#else /* !CONFIG_RUMBA_USE_IR: no se toca el pin y nunca hay obstaculo */

void ir_sensor_init(void)
{
}

bool ir_sensor_blocked(void)
{
    return false;
}

#endif
