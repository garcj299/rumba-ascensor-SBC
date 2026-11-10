#include "ldr_monitor.h"

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_log.h"

#if CONFIG_RUMBA_USE_OLED
#include "ssd1306.h"
#endif

static const char *TAG = "LDR";

// ---- LDR (ADC) ----
/* ADC1 y no ADC2: con la WiFi activa, el driver WiFi se queda con ADC2. */
#define LDR_ADC_UNIT     ADC_UNIT_1
#define LDR_ADC_CHANNEL  ADC_CHANNEL_6   // GPIO34 en ESP32
#define LDR_ADC_ATTEN    ADC_ATTEN_DB_12 // rango ~0-3.3V

#define SAMPLE_PERIOD_MS 500
#define ONESHOT_SAMPLES  8    // lecturas que promedia ldr_monitor_read_percent()
#define LDR_RAW_MAX      4095 // valor maximo con el bitwidth por defecto (12 bits)

/* Ultima lectura, para que la envie tb_http sin volver a tocar el ADC. */
static volatile int s_last_raw = -1;

// ---- ADC con calibracion (patron del ejemplo oficial oneshot_read) ----
static bool adc_calibration_init(adc_unit_t unit, adc_channel_t channel, adc_atten_t atten,
                                  adc_cali_handle_t *out_handle)
{
    adc_cali_handle_t handle = NULL;
    esp_err_t ret = ESP_FAIL;
    bool calibrated = false;

#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    if (!calibrated) {
        adc_cali_curve_fitting_config_t cali_config = {
            .unit_id = unit, .chan = channel, .atten = atten, .bitwidth = ADC_BITWIDTH_DEFAULT,
        };
        ret = adc_cali_create_scheme_curve_fitting(&cali_config, &handle);
        calibrated = (ret == ESP_OK);
    }
#endif
#if ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
    if (!calibrated) {
        adc_cali_line_fitting_config_t cali_config = {
            .unit_id = unit, .atten = atten, .bitwidth = ADC_BITWIDTH_DEFAULT,
        };
        ret = adc_cali_create_scheme_line_fitting(&cali_config, &handle);
        calibrated = (ret == ESP_OK);
    }
#endif
    *out_handle = handle;
    if (!calibrated) {
        ESP_LOGW(TAG, "Calibracion de ADC no disponible, se usara el valor bruto");
    }
    return calibrated;
}

#if CONFIG_RUMBA_USE_OLED
// Dibuja una barra de progreso horizontal en las filas inferiores del OLED
static void oled_draw_bar(SSD1306_t *dev, int level /*0..9*/)
{
    const int x0 = 0, x1 = 127;
    const int y_top = 50, y_bottom = 63;
    int fill_x = x0 + ((x1 - x0) * level) / 9;

    _ssd1306_line(dev, x0, y_top, x1, y_top, false);
    _ssd1306_line(dev, x0, y_bottom, x1, y_bottom, false);
    _ssd1306_line(dev, x0, y_top, x0, y_bottom, false);
    _ssd1306_line(dev, x1, y_top, x1, y_bottom, false);
    for (int y = y_top + 2; y < y_bottom - 1; y++) {
        _ssd1306_line(dev, x0 + 2, y, fill_x, y, false);
    }
}
#endif

static void ldr_monitor_task(void *arg)
{
    // --- ADC (LDR) ---
    adc_oneshot_unit_handle_t adc1_handle;
    adc_oneshot_unit_init_cfg_t init_config1 = { .unit_id = LDR_ADC_UNIT };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&init_config1, &adc1_handle));

    adc_oneshot_chan_cfg_t chan_config = {
        .atten = LDR_ADC_ATTEN,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc1_handle, LDR_ADC_CHANNEL, &chan_config));

    adc_cali_handle_t adc1_cali_handle = NULL;
    bool do_calibration = adc_calibration_init(LDR_ADC_UNIT, LDR_ADC_CHANNEL, LDR_ADC_ATTEN, &adc1_cali_handle);

#if CONFIG_RUMBA_USE_OLED
    // --- OLED SSD1306 (I2C) ---
    SSD1306_t dev;
#if CONFIG_I2C_INTERFACE
    i2c_master_init(&dev, CONFIG_SDA_GPIO, CONFIG_SCL_GPIO, CONFIG_RESET_GPIO);
#endif
#if CONFIG_SSD1306_128x64
    ssd1306_init(&dev, 128, 64);
#else
    ssd1306_init(&dev, 128, 32);
#endif
    ssd1306_clear_screen(&dev, false);
    ssd1306_contrast(&dev, 0xff);

    char line[20];
#endif
    while (1) {
        int raw = 0;
        ESP_ERROR_CHECK(adc_oneshot_read(adc1_handle, LDR_ADC_CHANNEL, &raw));
        s_last_raw = raw;

        int mv = -1;
        if (do_calibration) {
            ESP_ERROR_CHECK(adc_cali_raw_to_voltage(adc1_cali_handle, raw, &mv));
        }

        // Nivel 0-9 en funcion del valor bruto (0-4095 con bitwidth por defecto de 12 bits)
        int level = (raw * 9) / 4095;
        if (level > 9) level = 9;
        if (level < 0) level = 0;

        if (do_calibration) {
            ESP_LOGI(TAG, "LDR raw=%d  %d mV  nivel=%d/9", raw, mv, level);
        } else {
            ESP_LOGI(TAG, "LDR raw=%d  nivel=%d/9", raw, level);
        }

#if CONFIG_RUMBA_USE_OLED
        ssd1306_clear_screen(&dev, false);
        ssd1306_display_text(&dev, 0, "Nivel de luz (LDR)", 18, false);
        snprintf(line, sizeof(line), "Nivel: %d / 9", level);
        ssd1306_display_text(&dev, 2, line, strlen(line), false);
        if (do_calibration) {
            snprintf(line, sizeof(line), "%d mV (raw %d)", mv, raw);
        } else {
            snprintf(line, sizeof(line), "raw: %d", raw);
        }
        ssd1306_display_text(&dev, 3, line, strlen(line), false);
        oled_draw_bar(&dev, level);
        ssd1306_show_buffer(&dev);
#endif

        vTaskDelay(pdMS_TO_TICKS(SAMPLE_PERIOD_MS));
    }
}

void ldr_monitor_start(void)
{
    xTaskCreate(ldr_monitor_task, "ldr_monitor", 4096, NULL, 5, NULL);
}

int ldr_monitor_get_raw(void)
{
    return s_last_raw;
}

int ldr_monitor_get_percent(void)
{
    int raw = s_last_raw;
    if (raw < 0) {
        return -1;
    }
    /* 0-4095 (ADC de 12 bits) -> 0-100, redondeando al entero mas cercano. */
    return (raw * 100 + LDR_RAW_MAX / 2) / LDR_RAW_MAX;
}

int ldr_monitor_read_percent(void)
{
    adc_oneshot_unit_handle_t adc1_handle;
    adc_oneshot_unit_init_cfg_t init_config1 = { .unit_id = LDR_ADC_UNIT };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&init_config1, &adc1_handle));

    adc_oneshot_chan_cfg_t chan_config = {
        .atten = LDR_ADC_ATTEN,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc1_handle, LDR_ADC_CHANNEL, &chan_config));

    /* Una sola medida por despertar: se promedian unas lecturas seguidas
     * (microsegundos) para que un pico de ruido no sea el dato del periodo. */
    int sum = 0;
    for (int i = 0; i < ONESHOT_SAMPLES; i++) {
        int raw = 0;
        ESP_ERROR_CHECK(adc_oneshot_read(adc1_handle, LDR_ADC_CHANNEL, &raw));
        sum += raw;
    }
    ESP_ERROR_CHECK(adc_oneshot_del_unit(adc1_handle));

    s_last_raw = sum / ONESHOT_SAMPLES;
    ESP_LOGI(TAG, "LDR raw=%d (media de %d lecturas)", s_last_raw, ONESHOT_SAMPLES);
    return ldr_monitor_get_percent();
}
