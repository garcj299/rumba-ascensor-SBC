cmake_minimum_required(VERSION 3.16)

# firmware.txt fija la version del binario y la hora de la comprobacion OTA
# diaria. PROJECT_VER definido antes de project() tiene prioridad sobre
# version.txt (ver tools/cmake/project.cmake de ESP-IDF).
set(FIRMWARE_TXT "${CMAKE_CURRENT_LIST_DIR}/firmware.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${FIRMWARE_TXT}")
file(STRINGS "${FIRMWARE_TXT}" FIRMWARE_VERSION REGEX "^version=")
file(STRINGS "${FIRMWARE_TXT}" FIRMWARE_HORA_OTA REGEX "^hora_ota=")
string(REGEX REPLACE "^version=[ \t]*([^ \t]*)[ \t]*$" "\\1" PROJECT_VER "${FIRMWARE_VERSION}")
if(NOT PROJECT_VER MATCHES "^[0-9A-Za-z._-]+$")
    message(FATAL_ERROR "firmware.txt: falta 'version=' o tiene caracteres raros: '${FIRMWARE_VERSION}'")
endif()
# ESP-IDF guarda la version en 32 bytes (31 caracteres + '\0') y recorta el
# resto sin avisar: la del binario ya no coincidiria con la de ThingsBoard.
string(LENGTH "${PROJECT_VER}" PROJECT_VER_LEN)
if(PROJECT_VER_LEN GREATER 31)
    message(FATAL_ERROR "firmware.txt: 'version=' tiene ${PROJECT_VER_LEN} caracteres y el maximo es 31: '${PROJECT_VER}'")
endif()
if(NOT FIRMWARE_HORA_OTA MATCHES "^hora_ota=[ \t]*([0-9]?[0-9]):([0-9][0-9])[ \t]*$")
    message(FATAL_ERROR "firmware.txt: 'hora_ota=' debe ser HH:MM, no '${FIRMWARE_HORA_OTA}'")
endif()
math(EXPR OTA_HORA "${CMAKE_MATCH_1}")
math(EXPR OTA_MINUTO "${CMAKE_MATCH_2}")
if(OTA_HORA GREATER 23 OR OTA_MINUTO GREATER 59)
    message(FATAL_ERROR "firmware.txt: hora_ota fuera de rango: '${FIRMWARE_HORA_OTA}'")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(rumba_ascensor)
