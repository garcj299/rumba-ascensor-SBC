idf_component_register(
    SRCS "main.c" "cred_store.c" "wifi_manager.c" "web_portal.c" "tb_http.c" "tb_attr.c" "ota.c"
         "time_sync.c" "tb_rpc.c" "telemetry.c" "display.c" "ui.c" "buzzer.c" "buzzer_pattern.c"
         "ir_sensor.c" "ir_debounce.c" "rfid.c" "rfid_tags.c" "notify.c" "mission.c"
         "mission_fsm.c" "power.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_wifi esp_netif esp_event nvs_flash esp_http_server spiffs
                 esp_http_client esp_timer app_update ssd1306 esp_driver_gpio esp_pm
)

# Hora de la comprobacion OTA diaria, leida de firmware.txt en el CMakeLists.txt
# de la raiz. Solo para ota.c: cambiar la hora no recompila el resto.
set_source_files_properties(ota.c PROPERTIES
    COMPILE_DEFINITIONS "OTA_HORA=${OTA_HORA};OTA_MINUTO=${OTA_MINUTO}")

# Genera la imagen SPIFFS a partir de ../spiffs_image (wifi.txt con la red
# y su contrasena; hay un ejemplo en wifi.txt.ejemplo) y la
# graba en la particion "storage" con `idf.py flash`.
spiffs_create_partition_image(storage ../spiffs_image FLASH_IN_PROJECT)
