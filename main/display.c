#include "display.h"

#include "sdkconfig.h"

#if CONFIG_RUMBA_USE_OLED

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "ssd1306.h"

/* Espera maxima del sondeo de la pantalla al arrancar. */
#define PROBE_TIMEOUT_MS 50

static const char *TAG = "DISPLAY";

static SSD1306_t s_dev;
/* La libreria no esta pensada para varias tareas a la vez: cada pantalla
 * entera se escribe con el mutex tomado. NULL hasta display_init(). */
static SemaphoreHandle_t s_lock;
static StaticSemaphore_t s_lock_mem;

void display_init(void)
{
    /* Una sola vez, aunque la pantalla no conteste: crear el bus I2C dos
     * veces aborta. */
    static bool s_started;
    if (s_started) {
        return;
    }
    s_started = true;
#if CONFIG_I2C_INTERFACE
    i2c_master_init(&s_dev, CONFIG_SDA_GPIO, CONFIG_SCL_GPIO, CONFIG_RESET_GPIO);
#if !CONFIG_LEGACY_DRIVER
    /* Sin pantalla, o con un cable suelto, cada caracter daria un error I2C
     * (cientos por pantalla) y retrasaria el arranque. Si no contesta, se
     * sigue sin ella: s_lock queda a NULL y display_show() no hace nada. */
    if (i2c_master_probe(s_dev._i2c_bus_handle, I2C_ADDRESS, PROBE_TIMEOUT_MS) != ESP_OK) {
        ESP_LOGW(TAG, "La OLED no contesta en 0x%02x (SDA=GPIO%d, SCL=GPIO%d): sigo sin pantalla",
                 I2C_ADDRESS, CONFIG_SDA_GPIO, CONFIG_SCL_GPIO);
        return;
    }
#endif
#endif
#if CONFIG_SSD1306_128x64
    ssd1306_init(&s_dev, 128, 64);
#else
    ssd1306_init(&s_dev, 128, 32);
#endif
    ssd1306_clear_screen(&s_dev, false);
    ssd1306_contrast(&s_dev, 0xff);
    s_lock = xSemaphoreCreateMutexStatic(&s_lock_mem);
}

void display_show(const char *const lines[], int n)
{
    if (!s_lock) {
        return;
    }
    /* Se escriben las 8 filas enteras (rellenas con espacios) en vez de
     * borrar la pantalla y luego escribir: asi no parpadea. */
    char row[DISPLAY_COLS + 1];
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int r = 0; r < DISPLAY_ROWS; r++) {
        display_fit_line(row, (lines && r < n) ? lines[r] : NULL);
        ssd1306_display_text(&s_dev, r, row, DISPLAY_COLS, false);
    }
    xSemaphoreGive(s_lock);
}

void display_set_on(bool on)
{
    if (!s_lock) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (on) {
        ssd1306_display_on(&s_dev);
    } else {
        ssd1306_display_off(&s_dev);
    }
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "Pantalla %s", on ? "encendida" : "apagada");
}

#else /* !CONFIG_RUMBA_USE_OLED: sin pantalla no se toca el bus I2C */

void display_init(void)
{
}

void display_show(const char *const lines[], int n)
{
    (void)lines;
    (void)n;
}

void display_set_on(bool on)
{
    (void)on;
}

#endif
