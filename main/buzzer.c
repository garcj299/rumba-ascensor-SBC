#include "buzzer.h"

#include "sdkconfig.h"

#if CONFIG_RUMBA_USE_BUZZER

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"

static const char *TAG = "BUZZER";

/* Un solo hueco: un patron nuevo sustituye al pendiente (xQueueOverwrite).
 * NULL hasta buzzer_init(). */
static QueueHandle_t s_queue;

static void buzzer_set(bool on)
{
    gpio_set_level(CONFIG_RUMBA_BUZZER_GPIO, on ? 1 : 0);
}

/* Hace sonar *p entero y devuelve false, o lo corta si llega otro patron:
 * entonces lo deja en *p y devuelve true. */
static bool play(buzzer_pattern_t *p)
{
    ESP_LOGI(TAG, "Patron \"%s\"", buzzer_pattern_name(*p));
    const uint16_t *steps = buzzer_pattern_steps(*p);
    bool on = true;
    bool interrupted = false;
    for (int i = 0; i < BUZZER_MAX_STEPS && steps[i] && !interrupted; i++, on = !on) {
        buzzer_set(on);
        /* Se espera en la cola en vez de con vTaskDelay: asi un patron
         * nuevo corta este al momento. */
        interrupted = xQueueReceive(s_queue, p, pdMS_TO_TICKS(steps[i])) == pdTRUE;
    }
    buzzer_set(false);
    return interrupted;
}

static void buzzer_task(void *arg)
{
    buzzer_pattern_t p;
    while (1) {
        xQueueReceive(s_queue, &p, portMAX_DELAY);
        while (play(&p)) {
        }
    }
}

void buzzer_init(void)
{
    if (s_queue) {
        return;
    }
    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << CONFIG_RUMBA_BUZZER_GPIO,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&cfg));
    /* 25 mA como maximo segun el datasheet: con la fuerza de salida al
     * maximo (~40 mA) el pin lo mueve directo, sin transistor. */
    ESP_ERROR_CHECK(gpio_set_drive_capability(CONFIG_RUMBA_BUZZER_GPIO, GPIO_DRIVE_CAP_3));
    buzzer_set(false);

    /* La cola tiene que existir antes que la tarea: la tarea (prioridad 5,
     * mas que app_main) empieza al momento y lo primero que hace es esperar
     * en s_queue. Con s_queue aun a NULL, xQueueReceive aborta y el ESP32
     * se reinicia en bucle (paso en la placa el 2026-11-25). */
    s_queue = xQueueCreate(1, sizeof(buzzer_pattern_t));
    if (!s_queue) {
        ESP_LOGE(TAG, "No se pudo crear la cola del zumbador: sin sonido");
        return;
    }
    if (xTaskCreate(buzzer_task, "buzzer", 2560, NULL, 5, NULL) != pdPASS) {
        vQueueDelete(s_queue);
        s_queue = NULL; /* buzzer_play() no hace nada */
        ESP_LOGE(TAG, "No se pudo crear la tarea del zumbador: sin sonido");
        return;
    }
    ESP_LOGI(TAG, "Zumbador en GPIO%d", CONFIG_RUMBA_BUZZER_GPIO);
}

void buzzer_play(buzzer_pattern_t p)
{
    if (s_queue && buzzer_pattern_steps(p)) {
        xQueueOverwrite(s_queue, &p);
    }
}

#else /* !CONFIG_RUMBA_USE_BUZZER: no se toca el pin */

void buzzer_init(void)
{
}

void buzzer_play(buzzer_pattern_t p)
{
    (void)p;
}

#endif
