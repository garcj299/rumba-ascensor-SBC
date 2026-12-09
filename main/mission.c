#include "mission.h"

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdkconfig.h"

#include "buzzer.h"
#include "ir_sensor.h"
#include "mission_fsm.h"
#include "notify.h"
#include "power.h"
#include "rfid.h"
#include "tb_http.h"
#include "telemetry.h"
#include "ui.h"

#define TICK_MS        50
#define BEEP_REPEAT_MS 2000

/* mission_beep_t usa los mismos numeros que buzzer_pattern_t. */
_Static_assert((int)MISSION_BEEP_AVISO == (int)BUZZER_AVISO &&
                   (int)MISSION_BEEP_ENTRADA == (int)BUZZER_ENTRADA &&
                   (int)MISSION_BEEP_OBSTACULO == (int)BUZZER_OBSTACULO &&
                   (int)MISSION_BEEP_ERROR == (int)BUZZER_ERROR,
               "mission_beep_t y buzzer_pattern_t no coinciden");

static const char *TAG = "MISION";

/* La maquina la tocan la tarea mission y las ordenes RPC (tarea tb_rpc). */
static mission_fsm_t s_fsm;
static SemaphoreHandle_t s_lock;
static mission_end_t s_last_end; /* por que se entro en REPOSO, para la OLED */
/* Modo ahorro: desde cuando no pasa nada (ultima orden o cambio de estado)
 * y si esta activo. Con s_lock. */
static uint32_t s_idle_since_ms;
#if CONFIG_RUMBA_POWER_SAVE
static bool s_saving;
#endif

/* Milisegundos desde el arranque. Con uint32_t da la vuelta a los 49 dias;
 * mission_fsm solo resta tiempos, asi que no le afecta. */
static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/* Pantalla del estado actual. Con s_lock tomado. */
static void show_state(void)
{
    char floor[17];
    if (s_fsm.state == MISSION_INACTIVO) {
        ui_show_status(mission_state_label(s_fsm.state), NULL, NULL);
        return;
    }
    if (s_fsm.state == MISSION_REPOSO) {
        static const char *const ends[] = {
            [MISSION_END_NONE] = NULL,
            [MISSION_END_INICIADA] = "Iniciado",
            [MISSION_END_COMPLETADA] = "Viaje completado",
            [MISSION_END_CANCELADA] = "Viaje cancelado",
            [MISSION_END_TIEMPO] = "Tiempo agotado",
            [MISSION_END_BASE] = "En la base",
            [MISSION_END_BLOQUEADO] = "Bloqueado",
        };
        snprintf(floor, sizeof(floor), "Piso %d", s_fsm.current);
        ui_show_status(mission_state_label(s_fsm.state), floor, ends[s_last_end]);
        return;
    }
    snprintf(floor, sizeof(floor), "Piso %d -> %d", s_fsm.origin, s_fsm.floor);
    ui_show_status(mission_state_label(s_fsm.state), floor, s_fsm.paused ? "PAUSADO" : NULL);
}

/* Hace lo que pida la maquina tras un paso o una orden. Con s_lock tomado. */
static void apply(const mission_output_t *out)
{
    char text[NOTIFY_TEXT_MAX];
    /* Bloqueo o intento fallido, antes que la solicitud al ascensor y el
     * estado nuevo que provoca. */
    if (mission_text_block(&s_fsm, out, text, sizeof(text))) {
        ESP_LOGW(TAG, "%s", text);
        notify_send(text);
    }
    if (out->block == MISSION_BLOCK_VUELTA) {
        telemetry_set_int("piso_destino", s_fsm.floor); /* el 0: vuelta a la base */
    }
    if (mission_text_elevator(&s_fsm, out->elevator, text, sizeof(text))) {
        ESP_LOGI(TAG, "%s", text);
        notify_send(text);
    }
    if (out->changed) {
        s_idle_since_ms = now_ms();
        if (s_fsm.state == MISSION_REPOSO) {
            s_last_end = out->end;
            telemetry_set_bool("pausada", false);
        }
        mission_text_state(&s_fsm, out, text, sizeof(text));
        ESP_LOGI(TAG, "%s", text);
        notify_send(text);
        telemetry_set_str("estado", mission_state_name(s_fsm.state));
        telemetry_set_int("piso_actual", s_fsm.current);
        tb_http_send_now();
        show_state();
    }
    if (out->beep != MISSION_BEEP_NONE) {
        buzzer_play((buzzer_pattern_t)out->beep);
    }
}

#if CONFIG_RUMBA_POWER_SAVE
/* Entra en modo ahorro. why completa el aviso: "1 min sin ordenes"... Con
 * s_lock tomado. */
static void saving_enter(const char *why)
{
    char text[NOTIFY_TEXT_MAX];
    s_saving = true;
    power_set_saving(true);
    snprintf(text, sizeof(text),
             "AHORRO: %s en %s. Pantalla, lector RFID y sensor de obstáculos apagados; "
             "telemetría cada %d s. Cualquier orden del dashboard lo despierta.",
             why, mission_state_name(s_fsm.state), CONFIG_RUMBA_POWER_TB_PERIOD_S);
    ESP_LOGI(TAG, "%s", text);
    notify_send(text);
}

/* Sale del modo ahorro y vuelve a poner la pantalla de la mision. Con s_lock
 * tomado. */
static void saving_exit(const char *why)
{
    char text[NOTIFY_TEXT_MAX];
    s_saving = false;
    s_idle_since_ms = now_ms();
    power_set_saving(false);
    show_state();
    snprintf(text, sizeof(text), "AHORRO desactivado: %s.", why);
    ESP_LOGI(TAG, "%s", text);
    notify_send(text);
    buzzer_play(BUZZER_AVISO);
}

/* Cada tick: entra en ahorro si lleva el tiempo de menuconfig sin ordenes
 * ni cambios y sin viaje en curso. Con s_lock tomado. */
static void saving_check(void)
{
    if (s_saving || !power_saving_allowed() || mission_fsm_busy(&s_fsm)
        || now_ms() - s_idle_since_ms < CONFIG_RUMBA_POWER_IDLE_S * 1000u) {
        return;
    }
    char why[48];
    if (CONFIG_RUMBA_POWER_IDLE_S % 60 == 0) {
        snprintf(why, sizeof(why), "%d min sin órdenes", CONFIG_RUMBA_POWER_IDLE_S / 60);
    } else {
        snprintf(why, sizeof(why), "%d s sin órdenes", CONFIG_RUMBA_POWER_IDLE_S);
    }
    saving_enter(why);
}
#endif

static void mission_task(void *arg)
{
    uint32_t rfid_seq = 0;
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(TICK_MS));
        mission_inputs_t in = { .ir_blocked = ir_sensor_blocked() };
        in.tag_read = rfid_poll(&rfid_seq, &in.tag);

        mission_output_t out;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        mission_fsm_step(&s_fsm, &in, now_ms(), &out);
        apply(&out);
        if (in.tag_read && !out.changed && mission_fsm_busy(&s_fsm)) {
            show_state(); /* rfid acaba de poner su pantalla: se vuelve a la de la mision */
        }
#if CONFIG_RUMBA_POWER_SAVE
        saving_check();
#endif
        xSemaphoreGive(s_lock);
    }
}

void mission_init(void)
{
    if (s_lock) {
        return;
    }
    const mission_timing_t timing = {
        .inspect_ms = CONFIG_RUMBA_MISSION_INSPECT_S * 1000u,
        .retry_ms = CONFIG_RUMBA_MISSION_RETRY_S * 1000u,
        .floor_ms = CONFIG_RUMBA_MISSION_FLOOR_MS,
        .timeout_ms = CONFIG_RUMBA_MISSION_TIMEOUT_S * 1000u,
        .beep_repeat_ms = BEEP_REPEAT_MS,
        .block_ms = CONFIG_RUMBA_MISSION_BLOCK_S * 1000u,
        .max_tries = CONFIG_RUMBA_MISSION_MAX_TRIES,
    };
    mission_fsm_init(&s_fsm, &timing, CONFIG_RUMBA_MISSION_MAX_FLOOR);
    s_idle_since_ms = now_ms();
    telemetry_set_str("estado", mission_state_name(s_fsm.state));
    telemetry_set_bool("pausada", false);

    /* El mutex antes que la tarea, que lo usa nada mas arrancar. */
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock || xTaskCreate(mission_task, "mission", 3072, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "No se pudo crear la tarea de la mision: sin mision");
        return;
    }
    ESP_LOGI(TAG, "Mision lista (sin iniciar): pisos 0-%d, %d ms de viaje por piso, "
             "inspeccion %d s, reintento %d s, maximo por estado %d s, bloqueo tras %d "
             "intentos (salida: %d s por intento)",
             CONFIG_RUMBA_MISSION_MAX_FLOOR, CONFIG_RUMBA_MISSION_FLOOR_MS,
             CONFIG_RUMBA_MISSION_INSPECT_S, CONFIG_RUMBA_MISSION_RETRY_S,
             CONFIG_RUMBA_MISSION_TIMEOUT_S, CONFIG_RUMBA_MISSION_MAX_TRIES,
             CONFIG_RUMBA_MISSION_BLOCK_S);
}

bool mission_begin(void)
{
    if (!s_lock) {
        return false;
    }
    mission_output_t out;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool ok = mission_fsm_begin(&s_fsm, now_ms(), &out);
    if (ok) {
        apply(&out);
    }
    xSemaphoreGive(s_lock);
    return ok;
}

mission_go_t mission_go(int floor)
{
    if (!s_lock) {
        return MISSION_GO_NO_INICIADA;
    }
    mission_output_t out;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    mission_go_t r = mission_fsm_go(&s_fsm, floor, now_ms(), &out);
    if (r == MISSION_GO_OK) {
        telemetry_set_int("piso_destino", floor);
        telemetry_set_bool("pausada", false);
        apply(&out);
    }
    xSemaphoreGive(s_lock);
    return r;
}

bool mission_cancel(void)
{
    if (!s_lock) {
        return false;
    }
    mission_output_t out;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool ok = mission_fsm_cancel(&s_fsm, now_ms(), &out);
    if (ok) {
        apply(&out);
    }
    xSemaphoreGive(s_lock);
    return ok;
}

bool mission_toggle_pause(bool *paused)
{
    *paused = false;
    if (!s_lock) {
        return false;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool ok = mission_fsm_toggle_pause(&s_fsm, now_ms(), paused);
    if (ok) {
        char text[NOTIFY_TEXT_MAX];
        snprintf(text, sizeof(text), "Viaje %s en %s.", *paused ? "pausado" : "reanudado",
                 mission_state_name(s_fsm.state));
        ESP_LOGI(TAG, "%s", text);
        notify_send(text);
        telemetry_set_bool("pausada", *paused);
        tb_http_send_now();
        show_state();
        buzzer_play(BUZZER_AVISO);
    }
    xSemaphoreGive(s_lock);
    return ok;
}

void mission_wake(void)
{
    if (!s_lock) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_idle_since_ms = now_ms();
#if CONFIG_RUMBA_POWER_SAVE
    if (s_saving) {
        saving_exit("orden del dashboard");
    }
#endif
    xSemaphoreGive(s_lock);
}

bool mission_toggle_saving(bool *saving)
{
    *saving = false;
#if CONFIG_RUMBA_POWER_SAVE
    if (!s_lock) {
        return false;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool ok = true;
    if (s_saving) {
        saving_exit("quitado desde el dashboard");
    } else if (mission_fsm_busy(&s_fsm)) {
        ok = false;
    } else {
        saving_enter("activado desde el dashboard");
    }
    *saving = s_saving;
    xSemaphoreGive(s_lock);
    return ok;
#else
    return false;
#endif
}
