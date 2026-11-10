#include "web_portal.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_wifi.h"

#include "cred_store.h"
#include "wifi_manager.h"

#define SCAN_MAX_APS     20
#define FORM_MAX_LEN     512
#define RESTART_DELAY_MS 2000

static const char *TAG = "PORTAL";

static char s_ap_ssid[CRED_SSID_MAX];

static const char PAGE_HEAD[] =
    "<!DOCTYPE html><html lang=\"es\"><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
    "<title>ESP32 - Configurar WiFi</title><style>"
    "body{font-family:sans-serif;max-width:28em;margin:1em auto;padding:0 1em}"
    "label.net{display:block;padding:.6em;border:1px solid #ccc;border-radius:6px;margin:.3em 0}"
    "small{color:#666}input[type=password]{width:100%;padding:.5em;box-sizing:border-box}"
    "button{padding:.6em 1.2em;margin-top:1em}"
    "</style></head><body>";

static const char PAGE_TAIL[] = "</body></html>";

/* ---------- utilidades ---------- */

/* Escapa & < > " ' para poder meter un SSID arbitrario en el HTML. */
static void html_escape(const char *in, char *out, size_t out_len)
{
    size_t o = 0;
    for (; *in && o + 7 < out_len; in++) {
        switch (*in) {
        case '&':  o += snprintf(out + o, out_len - o, "&amp;");  break;
        case '<':  o += snprintf(out + o, out_len - o, "&lt;");   break;
        case '>':  o += snprintf(out + o, out_len - o, "&gt;");   break;
        case '"':  o += snprintf(out + o, out_len - o, "&quot;"); break;
        case '\'': o += snprintf(out + o, out_len - o, "&#39;");  break;
        default:   out[o++] = *in;                                break;
        }
    }
    out[o] = '\0';
}

/* Decodifica application/x-www-form-urlencoded in situ ('+' y %XX). */
static void url_decode(char *s)
{
    char *o = s;
    for (; *s; s++) {
        if (*s == '+') {
            *o++ = ' ';
        } else if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
            char hex[3] = { s[1], s[2], '\0' };
            *o++ = (char)strtol(hex, NULL, 16);
            s += 2;
        } else {
            *o++ = *s;
        }
    }
    *o = '\0';
}

static int by_rssi_desc(const void *a, const void *b)
{
    return ((const wifi_ap_record_t *)b)->rssi - ((const wifi_ap_record_t *)a)->rssi;
}

static void send_message_page(httpd_req_t *req, const char *title, const char *body)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_sendstr_chunk(req, PAGE_HEAD);
    httpd_resp_sendstr_chunk(req, "<h2>");
    httpd_resp_sendstr_chunk(req, title);
    httpd_resp_sendstr_chunk(req, "</h2><p>");
    httpd_resp_sendstr_chunk(req, body);
    httpd_resp_sendstr_chunk(req, "</p>");
    httpd_resp_sendstr_chunk(req, PAGE_TAIL);
    httpd_resp_sendstr_chunk(req, NULL);
}

static void restart_task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS(RESTART_DELAY_MS));
    esp_restart();
}

/* ---------- GET / : escaneo + formulario ---------- */

static esp_err_t root_get_handler(httpd_req_t *req)
{
    wifi_ap_record_t *aps = calloc(SCAN_MAX_APS, sizeof(wifi_ap_record_t));
    if (aps == NULL) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Sin memoria");
    }
    int n = wifi_manager_scan(aps, SCAN_MAX_APS);
    qsort(aps, n, sizeof(wifi_ap_record_t), by_rssi_desc);

    char esc[CRED_SSID_MAX * 6];
    char line[2 * sizeof(esc) + 160];

    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_sendstr_chunk(req, PAGE_HEAD);
    html_escape(s_ap_ssid, esc, sizeof(esc));
    snprintf(line, sizeof(line),
             "<h2>Configurar WiFi</h2><p><small>Punto de acceso: %s</small></p>"
             "<form method=\"post\" action=\"/connect\">", esc);
    httpd_resp_sendstr_chunk(req, line);

    int shown = 0;
    for (int i = 0; i < n; i++) {
        const char *ssid = (const char *)aps[i].ssid;
        if (ssid[0] == '\0') {
            continue; /* red oculta */
        }
        /* Una misma red puede verse en varios APs: nos quedamos con el primero
         * (el de mejor senal, ya que estan ordenados). */
        bool dup = false;
        for (int j = 0; j < i && !dup; j++) {
            dup = strcmp(ssid, (const char *)aps[j].ssid) == 0;
        }
        if (dup) {
            continue;
        }

        html_escape(ssid, esc, sizeof(esc));
        snprintf(line, sizeof(line),
                 "<label class=\"net\"><input type=\"radio\" name=\"ssid\" value=\"%s\" required> "
                 "%s <small>(%d dBm, canal %d, %s)</small></label>",
                 esc, esc, aps[i].rssi, aps[i].primary,
                 aps[i].authmode == WIFI_AUTH_OPEN ? "abierta" : "protegida");
        httpd_resp_sendstr_chunk(req, line);
        shown++;
    }
    free(aps);

    if (shown == 0) {
        httpd_resp_sendstr_chunk(req, "<p>No se ha encontrado ninguna red.</p>");
    }
    httpd_resp_sendstr_chunk(req,
        "<p><label>Contrase&ntilde;a<br>"
        "<input type=\"password\" name=\"pass\" maxlength=\"64\"></label></p>"
        "<button type=\"submit\">Conectar</button></form>"
        "<p><a href=\"/\">Volver a escanear</a></p>");
    httpd_resp_sendstr_chunk(req, PAGE_TAIL);
    httpd_resp_sendstr_chunk(req, NULL);
    return ESP_OK;
}

/* ---------- POST /connect : guardar credenciales y reiniciar ---------- */

static esp_err_t connect_post_handler(httpd_req_t *req)
{
    if (req->content_len >= FORM_MAX_LEN) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Formulario demasiado largo");
    }

    char body[FORM_MAX_LEN];
    size_t received = 0;
    while (received < req->content_len) {
        int r = httpd_req_recv(req, body + received, req->content_len - received);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (r <= 0) {
            return ESP_FAIL;
        }
        received += r;
    }
    body[received] = '\0';

    /* Cada caracter puede llegar codificado como %XX (3 bytes). */
    char ssid[CRED_SSID_MAX * 3];
    char pass[CRED_PASS_MAX * 3];
    if (httpd_query_key_value(body, "ssid", ssid, sizeof(ssid)) != ESP_OK) {
        ssid[0] = '\0';
    }
    if (httpd_query_key_value(body, "pass", pass, sizeof(pass)) != ESP_OK) {
        pass[0] = '\0';
    }
    url_decode(ssid);
    url_decode(pass);

    size_t ssid_len = strlen(ssid);
    size_t pass_len = strlen(pass);
    if (ssid_len == 0 || ssid_len >= CRED_SSID_MAX) {
        send_message_page(req, "Error", "Selecciona una red. <a href=\"/\">Volver</a>");
        return ESP_OK;
    }
    /* WPA2: 8-63 caracteres (o 64 hex). Vacia = red abierta. */
    if (pass_len != 0 && (pass_len < 8 || pass_len >= CRED_PASS_MAX)) {
        send_message_page(req, "Error",
                          "La contrase&ntilde;a debe tener entre 8 y 64 caracteres. "
                          "<a href=\"/\">Volver</a>");
        return ESP_OK;
    }

    if (cred_store_save(ssid, pass) != ESP_OK) {
        send_message_page(req, "Error",
                          "No se pudo guardar la configuraci&oacute;n. <a href=\"/\">Volver</a>");
        return ESP_OK;
    }

    char esc_ssid[CRED_SSID_MAX * 6], esc_ap[CRED_SSID_MAX * 6];
    char msg[sizeof(esc_ssid) + sizeof(esc_ap) + 200];
    html_escape(ssid, esc_ssid, sizeof(esc_ssid));
    html_escape(s_ap_ssid, esc_ap, sizeof(esc_ap));
    snprintf(msg, sizeof(msg),
             "El ESP32 se reinicia y va a conectarse a <b>%s</b>. "
             "Si la contrase&ntilde;a no es correcta, volver&aacute; a aparecer la red "
             "<b>%s</b> para configurarla de nuevo.", esc_ssid, esc_ap);
    send_message_page(req, "Guardado", msg);

    ESP_LOGI(TAG, "Nueva red elegida desde el portal: \"%s\". Reiniciando...", ssid);
    xTaskCreate(restart_task, "restart", 2048, NULL, 5, NULL);
    return ESP_OK;
}

void web_portal_start(const char *ap_ssid)
{
    strlcpy(s_ap_ssid, ap_ssid, sizeof(s_ap_ssid));

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 6144; /* buffers de escape HTML en la pila del handler */

    httpd_handle_t server = NULL;
    ESP_ERROR_CHECK(httpd_start(&server, &config));

    static const httpd_uri_t root = {
        .uri = "/", .method = HTTP_GET, .handler = root_get_handler,
    };
    static const httpd_uri_t connect = {
        .uri = "/connect", .method = HTTP_POST, .handler = connect_post_handler,
    };
    httpd_register_uri_handler(server, &root);
    httpd_register_uri_handler(server, &connect);

    ESP_LOGI(TAG, "Portal web escuchando en el puerto %d", config.server_port);
}
