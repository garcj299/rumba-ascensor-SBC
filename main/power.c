#include "power.h"

#include "esp_log.h"
#include "esp_pm.h"
#include "esp_wifi.h"
#include "sdkconfig.h"

#include "display.h"
#include "ir_sensor.h"
#include "rfid.h"
#include "tb_http.h"
#include "telemetry.h"

/* Frecuencia minima con DFS. Con 80 MHz el bus APB no cambia (en el ESP32
 * vale 80 MHz desde 80 MHz de CPU hacia arriba), asi que UART, I2C y SPI
 * siguen igual; por debajo (40 MHz, el cristal) tambien bajaria el APB. */
#define DFS_MIN_MHZ 80

static const char *TAG = "POWER";

static volatile bool s_online; /* WiFi conectada en modo cliente */

void power_init(void)
{
    telemetry_set_bool("ahorro", false);
#if CONFIG_PM_ENABLE
    const esp_pm_config_t cfg = {
        .max_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
        .min_freq_mhz = DFS_MIN_MHZ,
        .light_sleep_enable = false,
    };
    esp_err_t err = esp_pm_configure(&cfg);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "DFS: CPU entre %d y %d MHz segun la carga (sin light sleep)",
                 DFS_MIN_MHZ, CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
    } else {
        ESP_LOGW(TAG, "No se pudo activar el DFS (%s): CPU fija a %d MHz",
                 esp_err_to_name(err), CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
    }
#else
    ESP_LOGI(TAG, "Sin DFS (CONFIG_PM_ENABLE desactivado): CPU fija a %d MHz",
             CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
#endif
}

void power_wifi_start(void)
{
    /* La radio se despierta en cada baliza DTIM del punto de acceso: las
     * respuestas pueden tardar algo mas (decenas de ms), nada que se note
     * en el long polling de ThingsBoard. */
    s_online = true;
    esp_err_t err = esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "WiFi en modem sleep (WIFI_PS_MIN_MODEM)");
    } else {
        ESP_LOGW(TAG, "No se pudo activar el modem sleep (%s)", esp_err_to_name(err));
    }
}

bool power_saving_allowed(void)
{
    return s_online;
}

void power_set_saving(bool on)
{
#if CONFIG_RUMBA_POWER_SAVE
    ESP_LOGI(TAG, "Modo ahorro %s", on ? "ACTIVADO" : "desactivado");
    display_set_on(!on);
    rfid_set_active(!on);
    ir_sensor_set_active(!on);
    tb_http_set_saving(on);
    telemetry_set_bool("ahorro", on);
    tb_http_send_now();
#else
    (void)on;
#endif
}
