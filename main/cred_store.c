#include "cred_store.h"

#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_spiffs.h"

#define BASE_PATH  "/spiffs"
#define CRED_FILE  BASE_PATH "/wifi.txt"

static const char *TAG = "CRED_STORE";

esp_err_t cred_store_mount(void)
{
    esp_vfs_spiffs_conf_t conf = {
        .base_path = BASE_PATH,
        .partition_label = "storage",
        .max_files = 4,
        /* Si la particion esta vacia o corrupta se formatea: el ESP32
         * arrancara sin credenciales y caera en modo AP. */
        .format_if_mount_failed = true,
    };
    esp_err_t ret = esp_vfs_spiffs_register(&conf);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "No se pudo montar SPIFFS (%s)", esp_err_to_name(ret));
        return ret;
    }

    size_t total = 0, used = 0;
    esp_spiffs_info(conf.partition_label, &total, &used);
    ESP_LOGI(TAG, "SPIFFS montado en %s (%u/%u bytes usados)",
             BASE_PATH, (unsigned)used, (unsigned)total);
    return ESP_OK;
}

/* Quita el salto de linea final ("\n" o "\r\n"). */
static void strip_newline(char *s)
{
    s[strcspn(s, "\r\n")] = '\0';
}

bool cred_store_load(char ssid[CRED_SSID_MAX], char pass[CRED_PASS_MAX])
{
    ssid[0] = '\0';
    pass[0] = '\0';

    FILE *f = fopen(CRED_FILE, "r");
    if (f == NULL) {
        ESP_LOGW(TAG, "No existe %s", CRED_FILE);
        return false;
    }

    char line[128];
    while (fgets(line, sizeof(line), f) != NULL) {
        strip_newline(line);
        if (line[0] == '#' || line[0] == '\0') {
            continue;
        }
        /* Se parte por el PRIMER '=': la contrasena puede contener '='. */
        char *eq = strchr(line, '=');
        if (eq == NULL) {
            continue;
        }
        *eq = '\0';
        const char *key = line;
        const char *value = eq + 1;

        if (strcmp(key, "ssid") == 0) {
            strlcpy(ssid, value, CRED_SSID_MAX);
        } else if (strcmp(key, "password") == 0) {
            strlcpy(pass, value, CRED_PASS_MAX);
        }
    }
    fclose(f);

    if (ssid[0] == '\0') {
        ESP_LOGW(TAG, "%s no contiene ningun ssid", CRED_FILE);
        return false;
    }
    return true;
}

esp_err_t cred_store_save(const char *ssid, const char *pass)
{
    FILE *f = fopen(CRED_FILE, "w");
    if (f == NULL) {
        ESP_LOGE(TAG, "No se pudo abrir %s para escribir", CRED_FILE);
        return ESP_FAIL;
    }
    fprintf(f, "# Configuracion WiFi de rumba-ascensor (texto plano, una clave=valor por linea)\n");
    fprintf(f, "ssid=%s\n", ssid);
    fprintf(f, "password=%s\n", pass);
    fclose(f);

    ESP_LOGI(TAG, "Credenciales guardadas en %s (SSID=\"%s\")", CRED_FILE, ssid);
    return ESP_OK;
}
