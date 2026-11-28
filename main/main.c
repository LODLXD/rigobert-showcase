#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <strings.h>
#include <inttypes.h>
#include <time.h>
#include <sys/time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/event_groups.h"
#include "driver/gpio.h"
#include "driver/gptimer.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "mdns.h"
#include "cJSON.h"

#include "control_logic.h"
#include "debounce.h"
#include "led_pattern.h"
#include "motion_profile.h"
#include "qemu_sim.h"
#include "rlog.h"
#include "settings.h"
#include "settings_store.h"
#include "status_led.h"
#include "sun.h"

// =========================================================================
// WLAN-ZUGANGSDATEN HIER **NICHT** EINTRAGEN!
//
// Vor dem Flashen im Terminal (im Projektordner):
//   idf.py menuconfig
//   -> Menuepunkt "Huehnerklappe (WLAN, Token)" oeffnen
//   -> "WLAN-SSID (Heimnetz)" und "WLAN-Passwort (Heimnetz)" eintragen
//   -> Mit "S" speichern, mit "Q" verlassen
//   -> Danach ganz normal: idf.py build flash monitor
//
// Die Werte landen in der lokalen Datei "sdkconfig" (per .gitignore vom
// Commit ausgeschlossen) - NICHT im Quellcode. Ohne diesen Schritt verbindet
// sich die Klappe nicht mit dem Heimnetz (Zeitplan und Webserver starten
// trotzdem, siehe wifi_init_sta() weiter unten).
// =========================================================================

static const char *TAG = "huehnerklappe";

// Firmware-Version, erscheint im Footer der Weboberflaeche (Versionsverlauf).
// Bei Aenderungen an main/* hochzaehlen (auch VERSION_CODE, steht im Log).
#define FIRMWARE_VERSION "2.2.1"
#define VERSION_CODE     221

// Hardware-Pins
#define SWITCH_CLOSED_GPIO GPIO_NUM_22
#define SWITCH_OPEN_GPIO   GPIO_NUM_23
#define STEP_GPIO          GPIO_NUM_4
#define DIR_GPIO           GPIO_NUM_2

// A4988 ENABLE-Pin (aktiv-low: low = Treiber aktiv, high = Spulen stromlos).
// Standard ist Standby: der Motor wird nach jeder Fahrt stromlos geschaltet
// (spart Strom, weniger Waerme im A4988). Wer Haltemoment braucht, schaltet in
// den Einstellungen "Motor nach der Fahrt bestromt lassen" ein.
// VORAUSSETZUNG fuer Standby: EN haengt an DIESEM GPIO statt fest an GND.
// Haengt EN an GND, laeuft dieser Pin ins Leere (harmlos), der Motor bleibt
// dann immer bestromt.
#define MOTOR_ENABLE_GPIO  GPIO_NUM_21

// System-LED: die EINZIGE LED der Klappe, an GPIO 5 ("D5") gegen GND. Zeigt
// den Betriebsmodus (Muster siehe led_pattern.h, Ansteuerung in status_led.c):
//   Automatik = dauerhaft an, Handbetrieb = kurz aufblitzen (100 ms an, 1500 ms aus),
//   Fehler = langsam blinken (500 ms an, 500 ms aus).
// Die LED haengt ohne Vorwiderstand am Pin. Deshalb laeuft der Pin mit der
// schwaechsten Treiberstaerke - das begrenzt den Strom und schont Pin und LED.
// Ist sie so zu dunkel: SYSTEM_LED_DRIVE auf GPIO_DRIVE_CAP_1 setzen. Besser ist
// ein Vorwiderstand von 220-330 Ohm, dann kann die Treiberstaerke bleiben.
#define SYSTEM_LED_GPIO   GPIO_NUM_5
#define SYSTEM_LED_DRIVE  GPIO_DRIVE_CAP_0

// Entprellung der Endschalter: Ein Pegelwechsel gilt erst, wenn er so lange
// stabil anliegt. Filtert Prellen und Vibrationen. Bei 500 Schritten/s faehrt
// der Motor waehrenddessen ~2-3 Schritte weiter.
#define ENDSTOP_DEBOUNCE_MS 5

// Wie oft die Endschalter im Stillstand gelesen werden (waehrend der Fahrt: 1 ms)
#define IDLE_POLL_MS 10

// Mikroschritte je Vollschritt. 1 = Vollschritt (MS1-MS3 am A4988 unverdrahtet).
// Wer die MS-Pins des Treibers verdrahtet (z. B. alle drei an 3,3 V = 1/16),
// stellt hier denselben Wert ein. Alle Einstellungen der Weboberflaeche bleiben
// in Vollschritten, die Firmware rechnet selbst um.
#define MICROSTEPS 1

// Watchdog (TWDT): haengt ein ueberwachter Task laenger, startet der ESP32 neu.
// Der Grund steht danach im Diagnose-Log (Eintrag "Neustart").
#define WDT_TIMEOUT_MS 10000

// Optionales API-Token fuer POST /command, /mode und /config (Header
// X-Auth-Token). Leer = deaktiviert, siehe Kconfig.projbuild und "Zugriffsschutz".
#define API_TOKEN CONFIG_HUEHNERKLAPPE_API_TOKEN

// Bewegung
typedef enum {
    MOVE_IDLE = 0,
    MOVE_OPENING,
    MOVE_CLOSING,
} move_state_t;

// Wie eine Fahrt endete. Werte erscheinen im Log (EV_MOTOR_STOP) - nicht aendern.
typedef enum {
    MOVE_END_TARGET   = 0,  // Ziel-Endschalter erreicht
    MOVE_END_STOPPED  = 1,  // STOP-Befehl
    MOVE_END_TIMEOUT  = 2,  // maximale Laufzeit ueberschritten
    MOVE_END_ENDSTOPS = 3,  // beide Endschalter gleichzeitig aktiv
    MOVE_END_DRIVER   = 4,  // Schrittgenerator nicht startbar
    MOVE_END_ALREADY  = 5,  // stand schon am Ziel, keine Fahrt noetig
    MOVE_END_BREAKAWAY = 6, // Start-Endschalter wurde in der Losbrech-Zeit nicht frei
} move_end_t;

// Grund eines Moduswechsels. Werte erscheinen im Log (EV_MODE) - nicht aendern.
typedef enum {
    MODE_REASON_BOOT     = 0,  // Modus beim Einschalten wiederhergestellt
    MODE_REASON_FALLBACK = 1,  // Einschalten mit unbekannter Position: Automatik -> Handbetrieb
    MODE_REASON_USER     = 2,  // Umschalter in der Weboberflaeche
    MODE_REASON_FAULT    = 3,  // Fehler aufgetreten
    MODE_REASON_ACK      = 4,  // Fehler quittiert
    MODE_REASON_STOP     = 5,  // STOP-Befehl schaltet auf Handbetrieb
} mode_reason_t;

// Nur intern: Motor-Ruhezustand nach geaenderten Einstellungen anwenden. Laeuft
// ueber den Motor-Task, damit er nicht mitten in einer Fahrt den Treiber abschaltet.
#define CMD_APPLY_REST_STATE ((door_cmd_t)100)

typedef struct {
    door_cmd_t   cmd;
    cmd_source_t src;
} door_msg_t;

// Gemeinsamer Zustand (geschuetzt durch s_status_mutex)
typedef struct {
    move_state_t   state;
    door_pos_t     position;         // aus den entprellten Endschaltern
    bool           sw_open;          // Endschalter oben betaetigt (entprellt)
    bool           sw_closed;        // Endschalter unten betaetigt (entprellt)
    op_mode_t      mode;
    fault_reason_t fault;            // FAULT_NONE ausser im Fehler-Modus
    bool           fell_back;        // beim Einschalten von Automatik auf Handbetrieb zurueckgefallen
    bool           retry_pending;    // erneuter Versuch nach Laufzeit-Ueberschreitung steht aus
    int            retries_used;
    int64_t        retry_at_us;      // esp_timer-Zeit des naechsten Versuchs
    uint32_t       auto_generation;  // +1 bei jedem Eintritt in den Automatik-Modus (Selbstkorrektur)
    counters_t     counters;
    uint32_t       last_move_ms;
    uint32_t       last_move_steps;
    uint32_t       last_breakaway_ms; // Zeit vom Motorstart, bis der Start-Endschalter frei war
} door_status_t;

static QueueHandle_t     s_command_queue;
static SemaphoreHandle_t s_status_mutex;
static door_status_t     s_status;

// Aktuelle Einstellungen (geschuetzt durch s_settings_mutex)
static SemaphoreHandle_t s_settings_mutex;
static settings_t        s_settings;

static TaskHandle_t       s_scheduler_task;   // wird beim Eintritt in Automatik sofort geweckt
static EventGroupHandle_t s_wifi_event_group;
#define WIFI_CONNECTED_BIT BIT0

// Entprellung - gehoert dem Motor-Task (app_main initialisiert sie vor dessen Start)
static debounce_t s_db_open;
static debounce_t s_db_closed;

// Eingebettete Webdateien (siehe main/CMakeLists.txt: EMBED_TXTFILES)
extern const uint8_t index_html_start[] asm("_binary_index_html_start");
extern const uint8_t style_css_start[]  asm("_binary_style_css_start");
extern const uint8_t script_js_start[]  asm("_binary_script_js_start");

// ---------------------------------------------------------------------
// Texte fuer die Schnittstelle
// ---------------------------------------------------------------------

static const char *state_to_string(move_state_t state)
{
    switch (state) {
    case MOVE_OPENING: return "opening";
    case MOVE_CLOSING: return "closing";
    case MOVE_IDLE:
    default:           return "idle";
    }
}

static const char *position_to_string(door_pos_t position)
{
    switch (position) {
    case DOOR_OPEN:   return "open";
    case DOOR_CLOSED: return "closed";
    default:          return "unknown";
    }
}

static const char *mode_to_string(op_mode_t mode)
{
    switch (mode) {
    case MODE_AUTO:  return "auto";
    case MODE_FAULT: return "fault";
    default:         return "manual";
    }
}

static const char *fault_to_string(fault_reason_t f)
{
    switch (f) {
    case FAULT_BREAKAWAY:     return "breakaway";
    case FAULT_TIMEOUT:       return "timeout";
    case FAULT_ENDSTOPS_BOTH: return "endstops";
    case FAULT_DRIVER:        return "driver";
    default:                  return NULL;
    }
}

// Klartext zum Fehlercode (ohne Umlaute; die Weboberflaeche hat eigene Texte)
static const char *fault_text(fault_reason_t f)
{
    switch (f) {
    case FAULT_BREAKAWAY:     return "Blockade an Startposition: Endschalter wurde in der Losbrech-Zeit nicht frei";
    case FAULT_TIMEOUT:       return "Zielposition nicht in der maximalen Laufzeit erreicht";
    case FAULT_ENDSTOPS_BOTH: return "Beide Endschalter gleichzeitig betaetigt";
    case FAULT_DRIVER:        return "Motortreiber konnte nicht gestartet werden";
    default:                  return NULL;
    }
}

static const char *verdict_to_text(ctrl_verdict_t v, op_mode_t mode)
{
    switch (v) {
    case CTRL_REJECT_FAULT:    return "Fehler aktiv - bitte zuerst quittieren";
    case CTRL_REJECT_MODE:
        return mode == MODE_AUTO ? "Automatik aktiv: Fahrbefehle per Hand sind gesperrt - erst auf Handbetrieb umschalten"
                                 : "Im aktuellen Betriebsmodus nicht moeglich";
    case CTRL_REJECT_POSITION: return "Position unbekannt - zuerst Referenzfahrt (oder bis zu einem Endschalter fahren)";
    case CTRL_REJECT_MOVING:   return "Klappe faehrt gerade";
    default:                   return "Nicht erlaubt";
    }
}

// ---------------------------------------------------------------------
// Zeit
// ---------------------------------------------------------------------

static inline uint32_t now_ms32(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static bool system_time_is_synced(void)
{
    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);
    return (tm_now.tm_year + 1900) >= 2023;
}

// ---------------------------------------------------------------------
// GPIO und Endschalter
// ---------------------------------------------------------------------

static void configure_input_gpio(gpio_num_t gpio_num)
{
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << gpio_num),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&io_conf));
}

static void configure_output_gpio(gpio_num_t gpio_num)
{
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << gpio_num),
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&io_conf));
}

// Rohpegel eines Endschalters (aktiv-low)
static bool switch_raw(bool open_switch)
{
#if CONFIG_HUEHNERKLAPPE_QEMU_TEST
    return qemu_sim_switch(open_switch);
#else
    return gpio_get_level(open_switch ? SWITCH_OPEN_GPIO : SWITCH_CLOSED_GPIO) == 0;
#endif
}

// Liest beide Endschalter, entprellt sie, protokolliert jeden Pegelwechsel mit
// dem Zeitpunkt der ersten Aenderung und aktualisiert den Status.
// Rueckgabe: true, wenn beide Endschalter gleichzeitig betaetigt sind.
static bool poll_switches(void)
{
    int64_t  now_us = esp_timer_get_time();
    uint32_t now_ms = (uint32_t)(now_us / 1000);

    debounce_edge_t e_open   = debounce_update(&s_db_open, switch_raw(true), now_ms, ENDSTOP_DEBOUNCE_MS);
    debounce_edge_t e_closed = debounce_update(&s_db_closed, switch_raw(false), now_ms, ENDSTOP_DEBOUNCE_MS);

    if (e_open.changed) {
        int64_t at = now_us - (int64_t)(uint32_t)(now_ms - e_open.since_ms) * 1000;
        rlog_add_at(at, EV_SW_OPEN, e_open.state ? 1 : 0, 0, 0);
    }
    if (e_closed.changed) {
        int64_t at = now_us - (int64_t)(uint32_t)(now_ms - e_closed.since_ms) * 1000;
        rlog_add_at(at, EV_SW_CLOSED, e_closed.state ? 1 : 0, 0, 0);
    }

    bool both;
    door_pos_t pos = ctrl_position(s_db_open.stable, s_db_closed.stable, &both);

    xSemaphoreTake(s_status_mutex, portMAX_DELAY);
    s_status.sw_open   = s_db_open.stable;
    s_status.sw_closed = s_db_closed.stable;
    s_status.position  = pos;
    xSemaphoreGive(s_status_mutex);
    return both;
}

// ---------------------------------------------------------------------
// Status und Einstellungen (thread-sicher)
// ---------------------------------------------------------------------

static void read_status(door_status_t *out)
{
    xSemaphoreTake(s_status_mutex, portMAX_DELAY);
    *out = s_status;
    xSemaphoreGive(s_status_mutex);
}

static void set_move_state(move_state_t state)
{
    xSemaphoreTake(s_status_mutex, portMAX_DELAY);
    s_status.state = state;
    xSemaphoreGive(s_status_mutex);
}

static void clear_retry(void)
{
    xSemaphoreTake(s_status_mutex, portMAX_DELAY);
    s_status.retry_pending = false;
    s_status.retries_used  = 0;
    xSemaphoreGive(s_status_mutex);
}

static void read_settings(settings_t *out)
{
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    *out = s_settings;
    xSemaphoreGive(s_settings_mutex);
}

// Speichert zuerst dauerhaft und uebernimmt die Einstellungen erst danach im
// RAM. Schlaegt das Speichern fehl, bleibt der laufende Stand unveraendert.
static esp_err_t save_settings(const settings_t *cfg)
{
    esp_err_t err = settings_store_save(cfg);
    if (err != ESP_OK) {
        return err;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_settings = *cfg;
    xSemaphoreGive(s_settings_mutex);
    return ESP_OK;
}

// Wechselt den Betriebsmodus, speichert ihn netzausfallsicher und protokolliert.
static void change_mode(op_mode_t mode, fault_reason_t fault, mode_reason_t why)
{
    xSemaphoreTake(s_status_mutex, portMAX_DELAY);
    op_mode_t      old_mode  = s_status.mode;
    fault_reason_t old_fault = s_status.fault;
    s_status.mode      = mode;
    s_status.fault     = fault;
    s_status.fell_back = false;
    bool entered_auto = mode == MODE_AUTO && old_mode != MODE_AUTO;
    if (entered_auto) {
        s_status.auto_generation++;   // Scheduler prueft sofort Ist gegen Soll (Selbstkorrektur)
    }
    if (mode != MODE_AUTO) {
        s_status.retry_pending = false;
        s_status.retries_used  = 0;
    }
    xSemaphoreGive(s_status_mutex);

    if (entered_auto && s_scheduler_task != NULL) {
        xTaskNotifyGive(s_scheduler_task);   // Soll-Ist-Abgleich sofort, nicht erst im naechsten Takt
    }
    if (old_mode == mode && old_fault == fault) {
        return;
    }
    if (settings_store_save_mode(mode, fault) != ESP_OK) {
        ESP_LOGW(TAG, "Betriebsmodus konnte nicht gespeichert werden");
    }
    if (fault != FAULT_NONE) {
        rlog_add(EV_FAULT, (uint8_t)fault, 0, 0);
    }
    rlog_add(EV_MODE, (uint8_t)mode, (int32_t)why, 0);
    ESP_LOGI(TAG, "Betriebsmodus: %s (Grund %d)", mode_to_string(mode), (int)why);
}

static void enter_fault(fault_reason_t reason)
{
    ESP_LOGE(TAG, "FEHLER %s: %s - jede Motorbewegung gesperrt, bitte in der Weboberflaeche quittieren",
             ctrl_fault_code(reason) ? ctrl_fault_code(reason) : "?", fault_text(reason) ? fault_text(reason) : "?");
    change_mode(MODE_FAULT, reason, MODE_REASON_FAULT);
}

// Quittieren: Fehler aufheben, danach gilt der Handbetrieb.
static void acknowledge_fault(void)
{
    door_status_t st;
    read_status(&st);
    if (st.mode != MODE_FAULT) {
        return;
    }
    rlog_add(EV_FAULT_ACK, (uint8_t)st.fault, 0, 0);
    change_mode(MODE_MANUAL, FAULT_NONE, MODE_REASON_ACK);
}

// Fuer den LED-Task: nie blockieren. Ist der Status gerade gesperrt, behaelt die
// LED ihr Muster bis zum naechsten Takt (20 ms spaeter).
static bool led_mode(op_mode_t *mode)
{
    if (xSemaphoreTake(s_status_mutex, 0) != pdTRUE) {
        return false;
    }
    *mode = s_status.mode;
    xSemaphoreGive(s_status_mutex);
    return true;
}

// ---------------------------------------------------------------------
// Sonnenauf-/untergang (Berechnung siehe sun.c)
// ---------------------------------------------------------------------

static bool compute_todays_events(const struct tm *local_tm, const settings_t *cfg,
                                  time_t *out_open, time_t *out_close)
{
    return sun_compute_events(local_tm->tm_year + 1900, local_tm->tm_mon + 1, local_tm->tm_mday,
                              cfg->latitude, cfg->longitude,
                              cfg->open_offset_min, cfg->close_offset_min,
                              out_open, out_close);
}

// ---------------------------------------------------------------------
// Motorausgaenge
// ---------------------------------------------------------------------

static int s_enable_level = -1;   // zuletzt gesetzter Zustand (1 = Treiber aktiv)

// A4988 EN ist aktiv-low: on=true -> low (Treiber aktiv), on=false -> high (stromlos).
static void set_motor_enabled(bool on)
{
    gpio_set_level(MOTOR_ENABLE_GPIO, on ? 0 : 1);
    if (s_enable_level != (on ? 1 : 0)) {
        s_enable_level = on ? 1 : 0;
        rlog_add(EV_ENABLE, on ? 1 : 0, 0, 0);
    }
}

// Ruhezustand: Standby (stromlos) oder dauerhaft bestromt, je nach Einstellung.
static void apply_motor_rest_state(void)
{
    settings_t cfg;
    read_settings(&cfg);
    set_motor_enabled(cfg.keep_motor_energized);
}

// DIR-Pin: Oeffnen = LOW, Schliessen = HIGH (seit 2.0.0; bis 1.6.0 umgekehrt,
// gespeicherte Einstellungen werden beim Update umgerechnet, siehe settings.h).
// "Drehrichtung umkehren" tauscht das fuer eine andere Verkabelung.
static void set_direction(bool open_direction, bool invert)
{
    int level = (open_direction ? 0 : 1) ^ (invert ? 1 : 0);
    gpio_set_level(DIR_GPIO, level);
    rlog_add(EV_DIR, (uint8_t)level, open_direction ? 1 : 0, 0);
}

// ---------------------------------------------------------------------
// Schrittgenerator
//
// Die STEP-Impulse kommen aus einem Hardware-Timer (GPTimer): gleichmaessige
// Schritte, die das WLAN nicht verschieben kann. Der Timer-Interrupt toggelt
// den STEP-Pin (eine Flanke je halber Schrittdauer), zaehlt die Schritte und
// folgt der Rampe aus motion_profile.c. Er laeuft auf Kern 1 (dort wird der
// Motor-Task erzeugt), das WLAN sitzt auf Kern 0.
// ---------------------------------------------------------------------

typedef struct {
    volatile bool     running;
    volatile uint32_t steps;          // ausgegebene (Mikro-)Schritte dieser Fahrt
    bool              step_high;
    uint32_t          decel_from;     // ab diesem Schritt abbremsen (UINT32_MAX = nie)
    uint32_t          half_period_us;
} step_gen_t;

static step_gen_t        s_gen;
static motion_ramp_t     s_ramp;
static gptimer_handle_t  s_step_timer;
static volatile uint32_t s_travel_full_steps; // gelernte Strecke, 0 = unbekannt

static bool IRAM_ATTR step_timer_isr(gptimer_handle_t timer, const gptimer_alarm_event_data_t *edata, void *user_ctx)
{
    (void)edata;
    (void)user_ctx;

    if (!s_gen.running) {
        return false;
    }

    if (!s_gen.step_high) {
        uint32_t half = motion_period_us(&s_ramp, s_gen.steps, s_gen.decel_from) / 2;
        s_gen.half_period_us = half > 0 ? half : 1;
        gpio_set_level(STEP_GPIO, 1);
        s_gen.step_high = true;
        s_gen.steps++;
    } else {
        gpio_set_level(STEP_GPIO, 0);
        s_gen.step_high = false;
    }

    gptimer_alarm_config_t next = {
        .alarm_count = s_gen.half_period_us,
        .reload_count = 0,
        .flags.auto_reload_on_alarm = true,
    };
    gptimer_set_alarm_action(timer, &next);
    return false;
}

// Aus dem Motor-Task aufrufen: der Interrupt landet auf dem Kern des Aufrufers.
static void step_gen_init(void)
{
    gptimer_config_t cfg = {
        .clk_src       = GPTIMER_CLK_SRC_DEFAULT,
        .direction     = GPTIMER_COUNT_UP,
        .resolution_hz = 1000000, // 1 Tick = 1 us
    };
    ESP_ERROR_CHECK(gptimer_new_timer(&cfg, &s_step_timer));

    gptimer_event_callbacks_t callbacks = { .on_alarm = step_timer_isr };
    ESP_ERROR_CHECK(gptimer_register_event_callbacks(s_step_timer, &callbacks, NULL));
    ESP_ERROR_CHECK(gptimer_enable(s_step_timer));
}

static bool step_gen_start(uint32_t decel_from)
{
    s_gen.steps          = 0;
    s_gen.step_high      = false;
    s_gen.decel_from     = decel_from;
    s_gen.half_period_us = 200;
    gpio_set_level(STEP_GPIO, 0);
    s_gen.running        = true;

    gptimer_alarm_config_t first = {
        .alarm_count = 200, // kurze Pause, dann kommt der erste Schritt
        .reload_count = 0,
        .flags.auto_reload_on_alarm = true,
    };
    esp_err_t err = gptimer_set_raw_count(s_step_timer, 0);
    if (err == ESP_OK) {
        err = gptimer_set_alarm_action(s_step_timer, &first);
    }
    if (err == ESP_OK) {
        err = gptimer_start(s_step_timer);
    }
    if (err != ESP_OK) {
        s_gen.running = false;
        ESP_LOGE(TAG, "Schrittgenerator konnte nicht gestartet werden: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

static void step_gen_stop(void)
{
    s_gen.running = false;
    gptimer_stop(s_step_timer); // Fehler "laeuft nicht" ist unkritisch
    gpio_set_level(STEP_GPIO, 0);
    s_gen.step_high = false;
}

// Merkt sich die gemessene Strecke zwischen den Endschaltern (Vollschritte).
// Schreibt nur bei spuerbarer Abweichung, um den Flash zu schonen.
static void learn_travel(uint32_t full_steps)
{
    if (full_steps < 200) {
        return;
    }
    uint32_t old = s_travel_full_steps;
    if (old != 0) {
        uint32_t tolerance = old / 50; // 2 %
        if (full_steps <= old + tolerance && full_steps + tolerance >= old) {
            return;
        }
    }
    s_travel_full_steps = full_steps;
    if (settings_store_save_travel(full_steps) == ESP_OK) {
        ESP_LOGI(TAG, "Strecke gelernt: %" PRIu32 " Schritte", full_steps);
    }
}

// ---------------------------------------------------------------------
// Fahrt ausfuehren
// ---------------------------------------------------------------------

// Faehrt bis zum Ziel-Endschalter, bis STOP kommt, die Zeitueberwachung
// abbricht oder beide Endschalter gleichzeitig melden.
//
// Zweistufige Zeitueberwachung:
//  1. Losbrech-Zeit: Startet die Klappe an einem Endschalter, muss dieser
//     innerhalb von cfg.breakaway_ms frei werden - sonst ist die Klappe an der
//     Startposition blockiert (festgefroren, Motor dreht durch) -> Abbruch (E1).
//  2. Maximale Laufzeit: Der Ziel-Endschalter muss innerhalb von
//     cfg.max_runtime_s erreicht sein - sonst klemmt die Klappe unterwegs (E2).
//
// Den Zustand
// "steht" (MOVE_IDLE) setzt erst run_command(), wenn Zaehler und Ergebnis
// ausgewertet sind - so sieht /status nie einen halb abgeschlossenen Stand.
// *pending_after: waehrend der Fahrt eingetroffener Befehl (wird danach
// ausgefuehrt, ausser nach STOP).
static move_end_t move_door(bool open_direction, uint32_t *out_steps, uint32_t *out_ms,
                            uint32_t *out_breakaway_ms, door_msg_t *pending_after)
{
    settings_t cfg;
    read_settings(&cfg);
    pending_after->cmd = CMD_NONE;
    *out_steps = 0;
    *out_ms = 0;
    *out_breakaway_ms = 0;

    // Steht die Klappe schon am Ziel, ist nichts zu tun.
    bool at_target = open_direction ? s_db_open.stable : s_db_closed.stable;
    if (at_target) {
        rlog_add(EV_MOTOR_STOP, MOVE_END_ALREADY, 0, 0);
        return MOVE_END_ALREADY;
    }
    // Startet die Klappe am gegenueberliegenden Endschalter? Dann gilt die
    // Losbrech-Ueberwachung, und die gezaehlten Schritte ergeben die ganze Strecke.
    bool full_travel = open_direction ? s_db_closed.stable : s_db_open.stable;
    bool released    = !full_travel;

    rlog_set_motion(true);   // ab jetzt keine Flash-Zugriffe durch das Log
    set_move_state(open_direction ? MOVE_OPENING : MOVE_CLOSING);
    set_direction(open_direction, cfg.invert_direction);
    set_motor_enabled(true);
    vTaskDelay(pdMS_TO_TICKS(5)); // A4988 braucht einen Moment nach EN, bevor der erste Schritt kommt

    motion_build_ramp(&s_ramp, MOTION_START_SPS * MICROSTEPS,
                      (uint32_t)cfg.cruise_sps * MICROSTEPS, (uint32_t)cfg.ramp_ms);
    uint32_t decel_from = UINT32_MAX;
    if (cfg.soft_landing && s_travel_full_steps > 0) {
        decel_from = motion_decel_start(s_travel_full_steps * MICROSTEPS, s_ramp.len);
    }

    move_end_t end;
    int64_t t0 = esp_timer_get_time();
    int64_t limit_us = (int64_t)cfg.max_runtime_s * 1000000;
    int64_t breakaway_us = (int64_t)cfg.breakaway_ms * 1000;

#if CONFIG_HUEHNERKLAPPE_QEMU_TEST
    qemu_sim_motion_begin(open_direction, cfg.cruise_sps);
#endif

    if (!step_gen_start(decel_from)) {
        end = MOVE_END_DRIVER;
    } else {
        rlog_add(EV_MOTOR_START, open_direction ? 1 : 0, cfg.cruise_sps, cfg.ramp_ms);
        while (1) {
            esp_task_wdt_reset();

            door_msg_t msg;
            if (xQueueReceive(s_command_queue, &msg, 0) == pdTRUE) {
                if (msg.cmd == CMD_STOP) {
                    // STOP gilt auch fuer bereits vorgemerkte Befehle.
                    pending_after->cmd = CMD_NONE;
                    end = MOVE_END_STOPPED;
                    break;
                }
                if (msg.cmd != CMD_APPLY_REST_STATE) {
                    // Nicht verwerfen (z. B. Zeitplan will schliessen, waehrend
                    // gerade im Handbetrieb geoeffnet wird), sondern danach ausfuehren.
                    *pending_after = msg;
                }
            }

            bool both = poll_switches();
            if (both) {
                end = MOVE_END_ENDSTOPS;
                break;
            }
            if (open_direction ? s_db_open.stable : s_db_closed.stable) {
                end = MOVE_END_TARGET;
                break;
            }
            int64_t elapsed = esp_timer_get_time() - t0;
            if (!released) {
                if (!(open_direction ? s_db_closed.stable : s_db_open.stable)) {
                    released = true;
                    *out_breakaway_ms = (uint32_t)(elapsed / 1000);
                } else if (elapsed > breakaway_us) {
                    end = MOVE_END_BREAKAWAY;   // Stufe 1: Endschalter an der Startposition nicht frei
                    break;
                }
            }
            if (elapsed > limit_us) {
                end = MOVE_END_TIMEOUT;         // Stufe 2: Ziel nicht in der maximalen Laufzeit erreicht
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(1));
        }
        step_gen_stop();
    }

    uint32_t steps = s_gen.steps / MICROSTEPS;
    uint32_t dur_ms = (uint32_t)((esp_timer_get_time() - t0) / 1000);
#if CONFIG_HUEHNERKLAPPE_QEMU_TEST
    qemu_sim_motion_end();
#endif
    rlog_add(EV_MOTOR_STOP, (uint8_t)end, (int32_t)steps, (int32_t)dur_ms);

    if (end == MOVE_END_TARGET && full_travel) {
        learn_travel(steps);
    }

    // Kurz nachlaufen lassen (Klappe setzt sich), dann Ruhezustand herstellen.
    if (pending_after->cmd == CMD_NONE) {
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    apply_motor_rest_state();
    rlog_set_motion(false);

    *out_steps = steps;
    *out_ms = dur_ms;
    return end;
}

// Fuehrt einen Oeffnen/Schliessen/Referenzfahrt-Befehl aus und wertet das Ergebnis aus.
static void run_command(const door_msg_t *msg)
{
    door_status_t st;
    read_status(&st);

    ctrl_verdict_t verdict = ctrl_check_command(st.mode, msg->cmd, msg->src);
    if (verdict != CTRL_OK) {
        ESP_LOGW(TAG, "Befehl %d abgelehnt: %s", (int)msg->cmd, verdict_to_text(verdict, st.mode));
        rlog_add(EV_CMD_REJECTED, (uint8_t)msg->cmd, (int32_t)verdict, 0);
        return;
    }
    if (msg->src == SRC_WEB) {
        clear_retry(); // manueller Eingriff: ausstehende Wiederholung verwerfen
    }

    bool open_direction = msg->cmd == CMD_OPEN || msg->cmd == CMD_HOME;
    ESP_LOGI(TAG, "%s gestartet (Quelle %d)", msg->cmd == CMD_HOME ? "Referenzfahrt" : (open_direction ? "Oeffnen" : "Schliessen"), (int)msg->src);

    uint32_t steps, dur_ms, breakaway_ms;
    door_msg_t pending;
    move_end_t end = move_door(open_direction, &steps, &dur_ms, &breakaway_ms, &pending);

    xSemaphoreTake(s_status_mutex, portMAX_DELAY);
    s_status.counters.steps += steps;
    if (end == MOVE_END_TARGET) {
        if (open_direction) {
            s_status.counters.opens++;
        } else {
            s_status.counters.closes++;
        }
    }
    if (end != MOVE_END_ALREADY) {
        s_status.last_move_ms    = dur_ms;
        s_status.last_move_steps = steps;
    }
    if (breakaway_ms > 0) {
        s_status.last_breakaway_ms = breakaway_ms;
    }
    counters_t counters = s_status.counters;
    xSemaphoreGive(s_status_mutex);
    if (end != MOVE_END_ALREADY) {
        settings_store_save_counters(&counters);
    }

    switch (end) {
    case MOVE_END_TARGET:
    case MOVE_END_ALREADY:
        ESP_LOGI(TAG, "Ziel erreicht (%" PRIu32 " Schritte, %" PRIu32 " ms)", steps, dur_ms);
        clear_retry();
        break;
    case MOVE_END_STOPPED:
        ESP_LOGI(TAG, "Bewegung gestoppt durch Befehl");
        break;
    case MOVE_END_TIMEOUT:
    case MOVE_END_BREAKAWAY: {
        fault_reason_t reason = end == MOVE_END_BREAKAWAY ? FAULT_BREAKAWAY : FAULT_TIMEOUT;
        read_status(&st);
        ESP_LOGE(TAG, "Abbruch nach %" PRIu32 " ms: %s %s", dur_ms, ctrl_fault_code(reason), fault_text(reason));
        if (ctrl_retry_after_timeout(st.mode, msg->src, st.retries_used)) {
            xSemaphoreTake(s_status_mutex, portMAX_DELAY);
            s_status.retries_used++;
            s_status.retry_pending = true;
            s_status.retry_at_us   = esp_timer_get_time() + (int64_t)CTRL_RETRY_DELAY_S * 1000000;
            int n = s_status.retries_used;
            xSemaphoreGive(s_status_mutex);
            ESP_LOGW(TAG, "Neuer Versuch %d/%d in %d s", n, CTRL_RETRY_MAX, CTRL_RETRY_DELAY_S);
            rlog_add(EV_RETRY, (uint8_t)n, CTRL_RETRY_DELAY_S, (int32_t)reason);
        } else {
            enter_fault(reason);
        }
        break;
    }
    case MOVE_END_ENDSTOPS:
        enter_fault(FAULT_ENDSTOPS_BOTH);
        break;
    case MOVE_END_DRIVER:
    default:
        enter_fault(FAULT_DRIVER);
        break;
    }

    set_move_state(MOVE_IDLE);

    if (pending.cmd != CMD_NONE && xQueueSend(s_command_queue, &pending, 0) != pdTRUE) {
        ESP_LOGW(TAG, "Nachgeholter Befehl konnte nicht eingereiht werden (Queue voll)");
    }
}

// Motor-Task: fuehrt Befehle aus und ueberwacht die Endschalter (laeuft fest auf
// Kern 1, siehe app_main). Vom Watchdog ueberwacht.
static void door_task(void *arg)
{
    (void)arg;
    esp_task_wdt_add(NULL);
    step_gen_init();

    while (1) {
        door_msg_t msg;
        if (xQueueReceive(s_command_queue, &msg, pdMS_TO_TICKS(IDLE_POLL_MS)) == pdTRUE) {
            switch ((int)msg.cmd) {   // int: CMD_APPLY_REST_STATE liegt ausserhalb von door_cmd_t
            case CMD_OPEN:
            case CMD_CLOSE:
            case CMD_HOME:
                run_command(&msg);
                break;
            case CMD_STOP:
                clear_retry(); // Klappe steht schon; ausstehende Wiederholung verwerfen
                break;
            case CMD_APPLY_REST_STATE:
                apply_motor_rest_state();
                break;
            default:
                break;
            }
        }

        if (poll_switches()) {
            door_status_t st;
            read_status(&st);
            if (st.mode != MODE_FAULT) {
                enter_fault(FAULT_ENDSTOPS_BOTH);
            }
        }

#if CONFIG_HUEHNERKLAPPE_QEMU_TEST
        if (qemu_sim_hang_requested()) {
            ESP_LOGW(TAG, "Test: Motor-Task haengt sich absichtlich auf (Watchdog muss neu starten)");
            while (1) {
                vTaskDelay(pdMS_TO_TICKS(100));
            }
        }
#endif
        esp_task_wdt_reset();
    }
}

static bool send_command(door_cmd_t cmd, cmd_source_t src, TickType_t wait)
{
    door_msg_t msg = { .cmd = cmd, .src = src };
    if (xQueueSend(s_command_queue, &msg, wait) != pdTRUE) {
        return false;
    }
    if (cmd != CMD_APPLY_REST_STATE) {
        rlog_add(EV_CMD, (uint8_t)cmd, (int32_t)src, 0);
    }
    return true;
}

// ---------------------------------------------------------------------
// Zeitplan-Task: im Automatik-Modus Soll-Stellung nach Sonnenauf-/untergang
// herstellen, beim Eintritt in den Automatik-Modus selbst korrigieren und
// nach einer Laufzeit-Ueberschreitung erneut versuchen.
// ---------------------------------------------------------------------

static void scheduler_task(void *arg)
{
    (void)arg;
    esp_task_wdt_add(NULL);
    sched_tracker_t tracker = { DOOR_UNKNOWN };
    uint32_t seen_generation = 0;
    uint32_t waiting_logged_generation = 0;

    while (1) {
        // Alle 2 s - oder sofort, wenn change_mode() den Eintritt in Automatik meldet.
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(2000));
        esp_task_wdt_reset();

        door_status_t st;
        read_status(&st);
        if (st.mode != MODE_AUTO) {
            continue;
        }
        if (!system_time_is_synced()) {
            // Ohne Uhrzeit kein Soll: Abgleich wartet, einmal je Automatik-Eintritt protokollieren.
            if (st.auto_generation != seen_generation && waiting_logged_generation != st.auto_generation) {
                waiting_logged_generation = st.auto_generation;
                rlog_add(EV_SELFCHECK, (uint8_t)st.position, DOOR_UNKNOWN, 2);
                ESP_LOGW(TAG, "Automatik: Soll-Ist-Abgleich wartet auf die Uhrzeit (NTP)");
            }
            continue;
        }

        settings_t cfg;
        read_settings(&cfg);
        time_t now = time(NULL);
        struct tm local_tm;
        localtime_r(&now, &local_tm);

        time_t open_at, close_at;
        if (!compute_todays_events(&local_tm, &cfg, &open_at, &close_at)) {
            continue; // Sonne geht an diesem Ort/Tag nicht auf oder unter
        }
        door_pos_t target = sched_target(now, open_at, close_at);
        door_cmd_t cmd = target == DOOR_OPEN ? CMD_OPEN : CMD_CLOSE;

        if (st.retry_pending) {
            if (st.state == MOVE_IDLE && esp_timer_get_time() >= st.retry_at_us &&
                send_command(cmd, SRC_RETRY, 0)) {
                xSemaphoreTake(s_status_mutex, portMAX_DELAY);
                s_status.retry_pending = false;
                xSemaphoreGive(s_status_mutex);
            }
            continue;
        }

        if (st.auto_generation != seen_generation) {
            seen_generation = st.auto_generation;
            tracker.last_target = DOOR_UNKNOWN;   // frisch im Automatik-Modus
        }

        bool selfcheck = tracker.last_target == DOOR_UNKNOWN;   // Soll-Ist-Abgleich nach Automatik-Eintritt
        sched_tracker_t next = tracker;
        door_pos_t move_to = sched_tracker_step(&next, target, st.position);
        if (move_to == DOOR_UNKNOWN) {
            if (selfcheck) {
                rlog_add(EV_SELFCHECK, (uint8_t)st.position, (int32_t)target, 0);
                ESP_LOGI(TAG, "Soll-Ist-Abgleich: Klappe steht richtig");
            }
            tracker = next;
            continue;
        }
        if (st.state != MOVE_IDLE) {
            continue; // laufende Fahrt abwarten, Entscheidung bleibt faellig
        }
        cmd_source_t src = selfcheck ? SRC_SELFCORRECT : SRC_SCHEDULE;
        if (selfcheck) {
            rlog_add(EV_SELFCHECK, (uint8_t)st.position, (int32_t)target, 1);
        }
        if (send_command(move_to == DOOR_OPEN ? CMD_OPEN : CMD_CLOSE, src, 0)) {
            ESP_LOGI(TAG, "Zeitplan: %s (%s)", move_to == DOOR_OPEN ? "oeffnen" : "schliessen",
                     src == SRC_SELFCORRECT ? "Soll-Ist-Abgleich" : "Sonnenauf-/untergang");
            tracker = next;
        }
    }
}

// ---------------------------------------------------------------------
// HTTP-Handler
// ---------------------------------------------------------------------

// Antwort mit beliebigem Statuscode und Text (httpd_resp_send_err kennt nicht
// alle Codes, z. B. 409, 415 und 503).
static esp_err_t send_error(httpd_req_t *req, const char *status, const char *msg)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_send(req, msg, HTTPD_RESP_USE_STRLEN);
    return ESP_FAIL; // Verbindung danach schliessen
}

// --- Zugriffsschutz ----------------------------------------------------
// Steuerung (/command, /mode) und Einstellungen (/config) sind reine POST-
// Endpunkte und verlangen Content-Type "application/json". Damit kann eine
// fremde Webseite im Browser sie nicht ausloesen: JSON als Inhalt loest im
// Browser einen CORS-Preflight aus, den dieser Server nicht beantwortet - der
// Browser verwirft die Anfrage. Das gilt auch OHNE Token.
//
// Das optionale API-Token (Kconfig) kommt hinzu und wird im Header
// "X-Auth-Token" erwartet. Die Weboberflaeche liefert es NICHT aus: es wird
// einmalig im Browser eingegeben (siehe script.js). Wichtig: ohne HTTPS geht
// es im Klartext durchs WLAN.

#define AUTH_TOKEN_MAX_LEN 100
_Static_assert(sizeof(CONFIG_HUEHNERKLAPPE_API_TOKEN) <= AUTH_TOKEN_MAX_LEN + 1,
               "HUEHNERKLAPPE_API_TOKEN ist zu lang (max. 100 Zeichen), siehe idf.py menuconfig");

// Vergleich ohne vorzeitigen Abbruch, damit die Antwortzeit nichts ueber die
// Uebereinstimmung verraet.
static bool token_matches(const char *provided)
{
    size_t expected_len = strlen(API_TOKEN);
    if (expected_len == 0) {
        return true;
    }
    if (provided == NULL) {
        return false;
    }
    size_t provided_len = strlen(provided);
    unsigned diff = (unsigned)(provided_len ^ expected_len);
    for (size_t i = 0; i < expected_len; i++) {
        unsigned char p = i < provided_len ? (unsigned char)provided[i] : 0;
        diff |= (unsigned)(p ^ (unsigned char)API_TOKEN[i]);
    }
    return diff == 0;
}

static bool request_is_authorized(httpd_req_t *req)
{
    if (strlen(API_TOKEN) == 0) {
        return true;
    }
    char provided[AUTH_TOKEN_MAX_LEN + 28] = {0};
    if (httpd_req_get_hdr_value_str(req, "X-Auth-Token", provided, sizeof(provided)) != ESP_OK) {
        return false; // Header fehlt oder ist zu lang
    }
    return token_matches(provided);
}

// Prueft, dass der Inhalt JSON ist, liest den Body und parst ihn. Bei einem
// Fehler wird die Antwort bereits gesendet und NULL geliefert.
static cJSON *read_json_request(httpd_req_t *req, char *buf, size_t buf_size)
{
    char ctype[64] = {0};
    if (httpd_req_get_hdr_value_str(req, "Content-Type", ctype, sizeof(ctype)) != ESP_OK ||
        strncasecmp(ctype, "application/json", strlen("application/json")) != 0) {
        send_error(req, "415 Unsupported Media Type", "Content-Type muss application/json sein");
        return NULL;
    }

    if (req->content_len == 0 || req->content_len >= buf_size) {
        send_error(req, "400 Bad Request", "Ungueltige Groesse");
        return NULL;
    }

    size_t received = 0;
    while (received < req->content_len) {
        int ret = httpd_req_recv(req, buf + received, req->content_len - received);
        if (ret <= 0) {
            send_error(req, "400 Bad Request", "Lesefehler");
            return NULL;
        }
        received += (size_t)ret;
    }
    buf[received] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (root == NULL) {
        send_error(req, "400 Bad Request", "Ungueltiges JSON");
    }
    return root;
}

static esp_err_t send_no_content(httpd_req_t *req)
{
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t send_json(httpd_req_t *req, cJSON *root)
{
    char *json = cJSON_PrintUnformatted(root);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
    cJSON_free(json);
    cJSON_Delete(root);
    return err;
}

static esp_err_t root_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, (const char *)index_html_start, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t style_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/css");
    return httpd_resp_send(req, (const char *)style_css_start, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t script_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/javascript");
    return httpd_resp_send(req, (const char *)script_js_start, HTTPD_RESP_USE_STRLEN);
}

// Heutige Oeffnen/Schliessen-Zeiten (lokal HH:MM) und aktuelle Soll-Stellung
static void add_schedule_info(cJSON *root, const settings_t *cfg)
{
    time_t open_at, close_at;
    time_t now = time(NULL);
    struct tm local_tm;
    localtime_r(&now, &local_tm);

    if (!system_time_is_synced() || !compute_todays_events(&local_tm, cfg, &open_at, &close_at)) {
        cJSON_AddNullToObject(root, "nextOpen");
        cJSON_AddNullToObject(root, "nextClose");
        cJSON_AddNullToObject(root, "target");
        return;
    }

    struct tm t;
    char buf[6];
    localtime_r(&open_at, &t);
    snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
    cJSON_AddStringToObject(root, "nextOpen", buf);
    localtime_r(&close_at, &t);
    snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
    cJSON_AddStringToObject(root, "nextClose", buf);
    cJSON_AddStringToObject(root, "target", position_to_string(sched_target(now, open_at, close_at)));
}

static esp_err_t status_handler(httpd_req_t *req)
{
    door_status_t st;
    settings_t cfg;
    read_status(&st);
    read_settings(&cfg);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "state", state_to_string(st.state));
    cJSON_AddStringToObject(root, "position", position_to_string(st.position));
    cJSON_AddBoolToObject(root, "closed", st.sw_closed);
    cJSON_AddBoolToObject(root, "open", st.sw_open);
    cJSON_AddStringToObject(root, "mode", mode_to_string(st.mode));
    const char *fault = fault_to_string(st.fault);
    if (fault != NULL) {
        cJSON_AddStringToObject(root, "fault", fault);
        cJSON_AddStringToObject(root, "faultCode", ctrl_fault_code(st.fault));
        cJSON_AddStringToObject(root, "faultText", fault_text(st.fault));
    } else {
        cJSON_AddNullToObject(root, "fault");
        cJSON_AddNullToObject(root, "faultCode");
        cJSON_AddNullToObject(root, "faultText");
    }
    cJSON_AddBoolToObject(root, "autoWaitingForTime", st.mode == MODE_AUTO && !system_time_is_synced());
    cJSON_AddBoolToObject(root, "fellBack", st.fell_back);
    cJSON_AddBoolToObject(root, "canAuto",
                          ctrl_check_mode_change(st.mode, MODE_AUTO, st.position, st.state != MOVE_IDLE) == CTRL_OK);
    cJSON_AddBoolToObject(root, "retryPending", st.retry_pending);
    if (st.retry_pending) {
        int64_t left = (st.retry_at_us - esp_timer_get_time()) / 1000000;
        cJSON_AddNumberToObject(root, "retryInS", left > 0 ? (double)left : 0);
    }
    cJSON_AddNumberToObject(root, "retriesUsed", st.retries_used);
    cJSON_AddNumberToObject(root, "retryMax", CTRL_RETRY_MAX);
    cJSON_AddStringToObject(root, "version", FIRMWARE_VERSION);
    add_schedule_info(root, &cfg);

    cJSON *c = cJSON_AddObjectToObject(root, "counters");
    cJSON_AddNumberToObject(c, "steps", (double)st.counters.steps);
    cJSON_AddNumberToObject(c, "opens", st.counters.opens);
    cJSON_AddNumberToObject(c, "closes", st.counters.closes);
    cJSON_AddNumberToObject(root, "lastMoveMs", st.last_move_ms);
    cJSON_AddNumberToObject(root, "lastMoveSteps", st.last_move_steps);
    cJSON_AddNumberToObject(root, "lastBreakawayMs", st.last_breakaway_ms);
    cJSON *led = cJSON_AddObjectToObject(root, "led");
    cJSON_AddNumberToObject(led, "gpio", SYSTEM_LED_GPIO);
    cJSON_AddStringToObject(led, "pattern", led_pattern_name(status_led_pattern()));
    cJSON_AddBoolToObject(led, "on", status_led_is_on());
    cJSON_AddNumberToObject(root, "travelSteps", s_travel_full_steps);
    cJSON_AddNumberToObject(root, "uptimeS", (double)(esp_timer_get_time() / 1000000));
    cJSON_AddBoolToObject(root, "logPersistent", rlog_is_persistent());
    return send_json(req, root);
}

// POST /command mit {"cmd":"open"|"close"|"stop"|"home"|"ack"}
static esp_err_t command_handler(httpd_req_t *req)
{
    if (!request_is_authorized(req)) {
        return send_error(req, "401 Unauthorized", "Ungueltiges oder fehlendes Token");
    }

    char buf[96];
    cJSON *root = read_json_request(req, buf, sizeof(buf));
    if (root == NULL) {
        return ESP_FAIL;
    }

    door_cmd_t cmd = CMD_NONE;
    cJSON *item = cJSON_GetObjectItem(root, "cmd");
    if (cJSON_IsString(item) && item->valuestring != NULL) {
        const char *s = item->valuestring;
        if (strcmp(s, "open") == 0)       cmd = CMD_OPEN;
        else if (strcmp(s, "close") == 0) cmd = CMD_CLOSE;
        else if (strcmp(s, "stop") == 0)  cmd = CMD_STOP;
        else if (strcmp(s, "home") == 0)  cmd = CMD_HOME;
        else if (strcmp(s, "ack") == 0)   cmd = CMD_ACK;
    }
    cJSON_Delete(root);

    if (cmd == CMD_NONE) {
        return send_error(req, "400 Bad Request", "Unbekannter Befehl (open, close, stop, home oder ack)");
    }

    if (cmd == CMD_ACK) {
        rlog_add(EV_CMD, CMD_ACK, SRC_WEB, 0);
        acknowledge_fault();
        return send_no_content(req);
    }

    door_status_t st;
    read_status(&st);

    if (cmd == CMD_STOP) {
        // STOP hat Vorrang: vorgemerkte Fahrbefehle verwerfen, dann anhalten.
        xQueueReset(s_command_queue);
        door_msg_t stop = { .cmd = CMD_STOP, .src = SRC_WEB };
        xQueueSendToFront(s_command_queue, &stop, 0);
        rlog_add(EV_CMD, CMD_STOP, SRC_WEB, 0);
        // ... und immer in den Handbetrieb (ein anstehender Fehler bleibt bestehen).
        op_mode_t after = ctrl_mode_after_stop(st.mode);
        if (after != st.mode) {
            change_mode(after, FAULT_NONE, MODE_REASON_STOP);
        }
        return send_no_content(req);
    }

    // Vorab pruefen, damit die Weboberflaeche sofort eine Begruendung bekommt.
    // Der Motor-Task prueft beim Ausfuehren noch einmal.
    ctrl_verdict_t verdict = ctrl_check_command(st.mode, cmd, SRC_WEB);
    if (verdict != CTRL_OK) {
        rlog_add(EV_CMD_REJECTED, (uint8_t)cmd, (int32_t)verdict, 0);
        return send_error(req, "409 Conflict", verdict_to_text(verdict, st.mode));
    }

    if (!send_command(cmd, SRC_WEB, pdMS_TO_TICKS(200))) {
        return send_error(req, "503 Service Unavailable", "Befehlswarteschlange voll, bitte erneut versuchen");
    }
    return send_no_content(req);
}

// POST /mode mit {"mode":"auto"|"manual"}
static esp_err_t mode_handler(httpd_req_t *req)
{
    if (!request_is_authorized(req)) {
        return send_error(req, "401 Unauthorized", "Ungueltiges oder fehlendes Token");
    }

    char buf[64];
    cJSON *root = read_json_request(req, buf, sizeof(buf));
    if (root == NULL) {
        return ESP_FAIL;
    }
    cJSON *item = cJSON_GetObjectItem(root, "mode");
    op_mode_t wanted = MODE_FAULT; // = ungueltig
    if (cJSON_IsString(item) && item->valuestring != NULL) {
        if (strcmp(item->valuestring, "auto") == 0) {
            wanted = MODE_AUTO;
        } else if (strcmp(item->valuestring, "manual") == 0) {
            wanted = MODE_MANUAL;
        }
    }
    cJSON_Delete(root);
    if (wanted == MODE_FAULT) {
        return send_error(req, "400 Bad Request", "mode muss auto oder manual sein");
    }

    door_status_t st;
    read_status(&st);
    ctrl_verdict_t verdict = ctrl_check_mode_change(st.mode, wanted, st.position, st.state != MOVE_IDLE);
    if (verdict != CTRL_OK) {
        return send_error(req, "409 Conflict", verdict_to_text(verdict, st.mode));
    }
    change_mode(wanted, FAULT_NONE, MODE_REASON_USER);
    return send_no_content(req);
}

static esp_err_t config_get_handler(httpd_req_t *req)
{
    settings_t cfg;
    read_settings(&cfg);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "latitude", cfg.latitude);
    cJSON_AddNumberToObject(root, "longitude", cfg.longitude);
    cJSON_AddNumberToObject(root, "openOffsetMin", cfg.open_offset_min);
    cJSON_AddNumberToObject(root, "closeOffsetMin", cfg.close_offset_min);
    cJSON_AddNumberToObject(root, "cruiseSps", cfg.cruise_sps);
    cJSON_AddNumberToObject(root, "rampMs", cfg.ramp_ms);
    cJSON_AddNumberToObject(root, "maxRuntimeS", cfg.max_runtime_s);
    cJSON_AddNumberToObject(root, "breakawayMs", cfg.breakaway_ms);
    cJSON_AddBoolToObject(root, "invertDirection", cfg.invert_direction);
    cJSON_AddBoolToObject(root, "keepMotorEnergized", cfg.keep_motor_energized);
    cJSON_AddBoolToObject(root, "softLanding", cfg.soft_landing);
    cJSON_AddNumberToObject(root, "travelSteps", s_travel_full_steps); // gelernt, nur lesbar
    add_schedule_info(root, &cfg);
    return send_json(req, root);
}

static bool json_get_number(cJSON *root, const char *name, double *out)
{
    cJSON *item = cJSON_GetObjectItem(root, name);
    if (item == NULL || !cJSON_IsNumber(item)) {
        return false;
    }
    *out = item->valuedouble;
    return true;
}

static bool json_get_bool(cJSON *root, const char *name, bool *out)
{
    cJSON *item = cJSON_GetObjectItem(root, name);
    if (item == NULL || !cJSON_IsBool(item)) {
        return false;
    }
    *out = cJSON_IsTrue(item);
    return true;
}

static esp_err_t config_post_handler(httpd_req_t *req)
{
    if (!request_is_authorized(req)) {
        return send_error(req, "401 Unauthorized", "Ungueltiges oder fehlendes Token");
    }

    char buf[512];
    cJSON *root = read_json_request(req, buf, sizeof(buf));
    if (root == NULL) {
        return ESP_FAIL;
    }

    settings_t cfg;
    read_settings(&cfg);

    // Zahlen werden VOR dem Umwandeln in int32_t auf ihren Bereich geprueft: ein
    // zu grosser double-Wert waere beim Cast undefiniertes Verhalten.
    const char *err = NULL;
    double d;
    bool b;

    #define APPLY_NUMBER(name, lo, hi, msg, assign)                        \
        if (err == NULL && json_get_number(root, name, &d)) {              \
            if (!(d >= (lo) && d <= (hi))) { err = msg; } else { assign; } \
        }

    APPLY_NUMBER("latitude", -90.0, 90.0, "Breitengrad ausserhalb [-90,90]", cfg.latitude = d)
    APPLY_NUMBER("longitude", -180.0, 180.0, "Laengengrad ausserhalb [-180,180]", cfg.longitude = d)
    APPLY_NUMBER("openOffsetMin", -SETTINGS_OFFSET_MAX_MIN, SETTINGS_OFFSET_MAX_MIN,
                 "Oeffnen-Versatz ausserhalb [-720,720] Min.", cfg.open_offset_min = (int32_t)d)
    APPLY_NUMBER("closeOffsetMin", -SETTINGS_OFFSET_MAX_MIN, SETTINGS_OFFSET_MAX_MIN,
                 "Schliessen-Versatz ausserhalb [-720,720] Min.", cfg.close_offset_min = (int32_t)d)
    APPLY_NUMBER("cruiseSps", SETTINGS_CRUISE_SPS_MIN, SETTINGS_CRUISE_SPS_MAX,
                 "Reisegeschwindigkeit ausserhalb [20,1500] Schritte/s", cfg.cruise_sps = (int32_t)d)
    APPLY_NUMBER("rampMs", SETTINGS_RAMP_MS_MIN, SETTINGS_RAMP_MS_MAX,
                 "Beschleunigung ausserhalb [0,2000] ms", cfg.ramp_ms = (int32_t)d)
    APPLY_NUMBER("maxRuntimeS", SETTINGS_RUNTIME_S_MIN, SETTINGS_RUNTIME_S_MAX,
                 "Maximale Laufzeit ausserhalb [5,600] s", cfg.max_runtime_s = (int32_t)d)
    APPLY_NUMBER("breakawayMs", SETTINGS_BREAKAWAY_MS_MIN, SETTINGS_BREAKAWAY_MS_MAX,
                 "Losbrech-Zeit ausserhalb [0.5,30] s", cfg.breakaway_ms = (int32_t)d)
    #undef APPLY_NUMBER
    if (json_get_bool(root, "invertDirection", &b)) {
        cfg.invert_direction = b;
    }
    if (json_get_bool(root, "keepMotorEnergized", &b)) {
        cfg.keep_motor_energized = b;
    }
    if (json_get_bool(root, "softLanding", &b)) {
        cfg.soft_landing = b;
    }
    cJSON_Delete(root);

    if (err == NULL) {
        settings_validate(&cfg, &err);
    }
    if (err != NULL) {
        return send_error(req, "400 Bad Request", err);
    }

    if (save_settings(&cfg) != ESP_OK) {
        return send_error(req, "500 Internal Server Error", "Speichern fehlgeschlagen");
    }
    rlog_add(EV_SETTINGS, 0, 0, 0);

    // Geaenderte Standby-Einstellung anwenden - ueber den Motor-Task, damit sie
    // nicht mitten in einer Fahrt den Treiber abschaltet.
    send_command(CMD_APPLY_REST_STATE, SRC_WEB, pdMS_TO_TICKS(100));
    return send_no_content(req);
}

// GET /log: die letzten 500 Eintraege des Diagnose-Protokolls als JSON,
// neuester zuerst. Zeiten: t = Unix-Zeit (0 = Uhr noch nicht gestellt),
// ms = Millisekunden dazu, up = Millisekunden seit dem Einschalten.
static esp_err_t log_handler(httpd_req_t *req)
{
    rlog_rec_t *entries = malloc(RLOG_KEEP * sizeof(rlog_rec_t));
    if (entries == NULL) {
        return send_error(req, "503 Service Unavailable", "Zu wenig Speicher");
    }
    size_t n = rlog_copy_latest(entries, RLOG_KEEP);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");

    char chunk[1200];
    int len = snprintf(chunk, sizeof(chunk), "{\"persistent\":%s,\"uptimeMs\":%" PRIu32 ",\"entries\":[",
                       rlog_is_persistent() ? "true" : "false", now_ms32());
    esp_err_t err = ESP_OK;
    for (size_t i = 0; i < n && err == ESP_OK; i++) {
        const rlog_rec_t *e = &entries[i];
        len += snprintf(chunk + len, sizeof(chunk) - len,
                        "%s{\"n\":%" PRIu32 ",\"t\":%" PRIu32 ",\"ms\":%u,\"up\":%" PRIu32 ",\"e\":%u,\"a\":%u,\"v\":%" PRId32 ",\"w\":%" PRId32 "}",
                        i == 0 ? "" : ",", e->seq, e->epoch_s, (unsigned)e->epoch_ms, e->uptime_ms,
                        (unsigned)e->event, (unsigned)e->arg, e->value, e->value2);
        if (len > (int)sizeof(chunk) - 160) {
            err = httpd_resp_send_chunk(req, chunk, len);
            len = 0;
        }
    }
    free(entries);
    if (err == ESP_OK) {
        len += snprintf(chunk + len, sizeof(chunk) - len, "]}");
        err = httpd_resp_send_chunk(req, chunk, len);
    }
    if (err == ESP_OK) {
        err = httpd_resp_send_chunk(req, NULL, 0);
    }
    return err;
}

static void start_http_server(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.max_uri_handlers = 12;
    config.lru_purge_enable = true; // aelteste inaktive Verbindung schliessen statt neue abzuweisen
    config.stack_size       = 6144; // JSON-Parsen im POST-Handler braucht mehr als die 4096 Standard-Bytes
    httpd_handle_t server   = NULL;

    const httpd_uri_t uris[] = {
        { .uri = "/",          .method = HTTP_GET,  .handler = root_handler },
        { .uri = "/style.css", .method = HTTP_GET,  .handler = style_handler },
        { .uri = "/script.js", .method = HTTP_GET,  .handler = script_handler },
        { .uri = "/status",    .method = HTTP_GET,  .handler = status_handler },
        { .uri = "/command",   .method = HTTP_POST, .handler = command_handler },
        { .uri = "/mode",      .method = HTTP_POST, .handler = mode_handler },
        { .uri = "/config",    .method = HTTP_GET,  .handler = config_get_handler },
        { .uri = "/config",    .method = HTTP_POST, .handler = config_post_handler },
        { .uri = "/log",       .method = HTTP_GET,  .handler = log_handler },
    };

    ESP_ERROR_CHECK(httpd_start(&server, &config));
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        ESP_ERROR_CHECK(httpd_register_uri_handler(server, &uris[i]));
    }
#if CONFIG_HUEHNERKLAPPE_QEMU_TEST
    qemu_sim_register_http(server);
#endif
    ESP_LOGI(TAG, "Webinterface gestartet");
}

// ---------------------------------------------------------------------
// WLAN (Station-Modus, Heimnetz), mDNS, Zeitsync
// ---------------------------------------------------------------------

static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        ESP_LOGW(TAG, "WLAN-Verbindung verloren, versuche erneut zu verbinden...");
        if (xEventGroupGetBits(s_wifi_event_group) & WIFI_CONNECTED_BIT) {
            rlog_add(EV_NET, 0, 0, 0);
        }
        xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
        esp_wifi_connect();
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *) event_data;
        ESP_LOGI(TAG, "IP erhalten: " IPSTR, IP2STR(&event->ip_info.ip));
        rlog_add(EV_NET, 1, (int32_t)event->ip_info.ip.addr, 0);
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

static void wifi_init_sta(void)
{
    s_wifi_event_group = xEventGroupCreate();
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, NULL));

    wifi_config_t wifi_config = {
        .sta = {
            .ssid     = CONFIG_HUEHNERKLAPPE_WIFI_SSID,
            .password = CONFIG_HUEHNERKLAPPE_WIFI_PASSWORD,
        },
    };

    if (strlen(CONFIG_HUEHNERKLAPPE_WIFI_SSID) == 0) {
        ESP_LOGW(TAG, "==================================================================");
        ESP_LOGW(TAG, "  WLAN-SSID ist noch NICHT gesetzt - die Klappe verbindet sich nicht!");
        ESP_LOGW(TAG, "  Im Projektordner ausfuehren:  idf.py menuconfig");
        ESP_LOGW(TAG, "  -> Menuepunkt 'Huehnerklappe (WLAN, Token)' oeffnen");
        ESP_LOGW(TAG, "  -> 'WLAN-SSID (Heimnetz)' + 'WLAN-Passwort (Heimnetz)' eintragen");
        ESP_LOGW(TAG, "  -> Speichern (S), verlassen (Q), dann: idf.py build flash monitor");
        ESP_LOGW(TAG, "==================================================================");
    }

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "Verbinde mit Heim-WLAN '%s'...", (const char *)wifi_config.sta.ssid);

    // Kurz auf die erste Verbindung warten, aber den Boot nicht unbegrenzt
    // blockieren: ist der Router beim Einschalten noch nicht bereit (z. B.
    // nach einem gemeinsamen Stromausfall), sollen Zeitplan und Webserver
    // trotzdem starten. Die Verbindung wird im Hintergrund nachgeholt.
    if (xEventGroupWaitBits(s_wifi_event_group, WIFI_CONNECTED_BIT, pdFALSE, pdFALSE,
                             pdMS_TO_TICKS(15000)) & WIFI_CONNECTED_BIT) {
        ESP_LOGI(TAG, "WLAN verbunden");
    } else {
        ESP_LOGW(TAG, "WLAN nach 15s noch nicht verbunden, Verbindungsversuche laufen im Hintergrund weiter");
    }
}

static void start_mdns(void)
{
    ESP_ERROR_CHECK(mdns_init());
    ESP_ERROR_CHECK(mdns_hostname_set("huehnerklappe"));
    ESP_ERROR_CHECK(mdns_instance_name_set("Huehnerklappe"));
    ESP_LOGI(TAG, "Erreichbar unter http://huehnerklappe.local/");
}

static void time_sync_cb(struct timeval *tv)
{
    (void)tv;
    rlog_add(EV_TIME_SYNC, 0, 0, 0);
}

static void start_time_sync(void)
{
    // Europe/Berlin inkl. automatischer Sommerzeit-Umstellung (EU-Regel)
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
    tzset();

    esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    config.sync_cb = time_sync_cb;
    esp_netif_sntp_init(&config);

    if (esp_netif_sntp_sync_wait(pdMS_TO_TICKS(10000)) != ESP_OK) {
        ESP_LOGW(TAG, "Zeitsync (NTP) noch nicht abgeschlossen, wird im Hintergrund fortgesetzt");
    } else {
        ESP_LOGI(TAG, "Zeit per NTP synchronisiert");
    }
}

// ---------------------------------------------------------------------
// Watchdog
// ---------------------------------------------------------------------

// Stellt den Task-Watchdog zur Laufzeit scharf: bei einem Haenger Neustart
// (trigger_panic). Unabhaengig davon, was in der lokalen sdkconfig steht.
static void watchdog_init(void)
{
    esp_task_wdt_config_t cfg = {
        .timeout_ms     = WDT_TIMEOUT_MS,
        .idle_core_mask = (1 << CONFIG_FREERTOS_NUMBER_OF_CORES) - 1,
        .trigger_panic  = true,
    };
    esp_err_t err = esp_task_wdt_reconfigure(&cfg);
    if (err == ESP_ERR_INVALID_STATE) {
        err = esp_task_wdt_init(&cfg);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Watchdog konnte nicht eingerichtet werden: %s", esp_err_to_name(err));
    }
}

// ---------------------------------------------------------------------
// Einstiegspunkt
// ---------------------------------------------------------------------

void app_main(void)
{
    // System-LED als allererste Aktion an ("ESP laeuft") - schwache Treiberstaerke,
    // weil die LED ohne Vorwiderstand am Pin haengt. Wenige Millisekunden spaeter
    // uebernimmt der LED-Task und zeigt den Betriebsmodus.
    configure_output_gpio(SYSTEM_LED_GPIO);
    gpio_set_drive_capability(SYSTEM_LED_GPIO, SYSTEM_LED_DRIVE);
    gpio_set_level(SYSTEM_LED_GPIO, 1);

    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    configure_input_gpio(SWITCH_CLOSED_GPIO);
    configure_input_gpio(SWITCH_OPEN_GPIO);
    configure_output_gpio(STEP_GPIO);
    configure_output_gpio(DIR_GPIO);
    configure_output_gpio(MOTOR_ENABLE_GPIO);
    gpio_set_level(STEP_GPIO, 0);

    s_command_queue  = xQueueCreate(8, sizeof(door_msg_t));
    s_status_mutex   = xSemaphoreCreateMutex();
    s_settings_mutex = xSemaphoreCreateMutex();
    if (s_command_queue == NULL || s_status_mutex == NULL || s_settings_mutex == NULL) {
        ESP_LOGE(TAG, "Fehler beim Anlegen der Queues/Semaphore");
        return;
    }

    rlog_init();
    rlog_add(EV_BOOT, (uint8_t)esp_reset_reason(), VERSION_CODE, 0);
    watchdog_init();

    // Einstellungen, zuletzt aktiver Modus, Zaehler
    op_mode_t stored_mode;
    fault_reason_t stored_fault;
    settings_store_load(&s_settings, &stored_mode, &stored_fault);
    s_travel_full_steps = settings_store_load_travel();
    settings_store_load_counters(&s_status.counters);

#if CONFIG_HUEHNERKLAPPE_QEMU_TEST
    qemu_sim_init();
#endif

    // Endschalter beim Start: 20 ms lang entprellt einlesen
    uint32_t t = now_ms32();
    debounce_init(&s_db_open, switch_raw(true), t);
    debounce_init(&s_db_closed, switch_raw(false), t);
    for (int i = 0; i < 20; i++) {
        vTaskDelay(pdMS_TO_TICKS(1));
        t = now_ms32();
        debounce_update(&s_db_open, switch_raw(true), t, ENDSTOP_DEBOUNCE_MS);
        debounce_update(&s_db_closed, switch_raw(false), t, ENDSTOP_DEBOUNCE_MS);
    }
    rlog_add(EV_SW_OPEN, s_db_open.stable ? 1 : 0, 0, 0);
    rlog_add(EV_SW_CLOSED, s_db_closed.stable ? 1 : 0, 0, 0);

    // Modus nach dem Einschalten. KEINE automatische Referenzfahrt: steht die
    // Klappe zwischen den Endschaltern, startet sie im Handbetrieb.
    bool both;
    door_pos_t pos = ctrl_position(s_db_open.stable, s_db_closed.stable, &both);
    bool fell_back;
    op_mode_t mode = ctrl_boot_mode(stored_mode, pos, both, &fell_back);
    fault_reason_t fault = FAULT_NONE;
    if (mode == MODE_FAULT) {
        fault = both ? FAULT_ENDSTOPS_BOTH : (stored_fault != FAULT_NONE ? stored_fault : FAULT_TIMEOUT);
    }

    s_status.state           = MOVE_IDLE;
    s_status.position        = pos;
    s_status.sw_open         = s_db_open.stable;
    s_status.sw_closed       = s_db_closed.stable;
    s_status.mode            = mode;
    s_status.fault           = fault;
    s_status.fell_back       = fell_back;
    s_status.auto_generation = mode == MODE_AUTO ? 1 : 0;

    if (mode != stored_mode || fault != stored_fault) {
        settings_store_save_mode(mode, fault);
    }
    if (fault != FAULT_NONE) {
        rlog_add(EV_FAULT, (uint8_t)fault, 0, 0);
    }
    rlog_add(EV_MODE, (uint8_t)mode, fell_back ? MODE_REASON_FALLBACK : MODE_REASON_BOOT, 0);
    if (fell_back) {
        ESP_LOGW(TAG, "Position unbekannt: Start im Handbetrieb. Bitte in der Weboberflaeche "
                      "'Referenzfahrt starten' und danach Automatik wieder einschalten.");
    }
    ESP_LOGI(TAG, "Start: Modus %s, Position %s", mode_to_string(mode), position_to_string(pos));

    // LED-Task sofort starten (nicht erst nach WLAN/NTP): zeigt ab jetzt den Modus.
    status_led_start(SYSTEM_LED_GPIO, led_mode);
    ESP_LOGI(TAG, "System-LED an GPIO %d zeigt den Betriebsmodus", SYSTEM_LED_GPIO);

    gpio_set_level(DIR_GPIO, 0);
    apply_motor_rest_state();

    // Motor-Task fest auf Kern 1: das WLAN laeuft auf Kern 0, so stoert es die
    // Schrittzeiten nicht (der Timer-Interrupt landet auf dem Kern dieses Tasks).
    xTaskCreatePinnedToCore(door_task, "door_task", 4096, NULL, 5, NULL, 1);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
#if CONFIG_HUEHNERKLAPPE_QEMU_TEST
    qemu_sim_net_init();
#else
    wifi_init_sta();
#endif
    start_mdns();
    start_time_sync();
    xTaskCreate(scheduler_task, "scheduler_task", 4096, NULL, 4, &s_scheduler_task);
    start_http_server();

    ESP_LOGI(TAG, "Huehnerklappe Rigobert %s gestartet", FIRMWARE_VERSION);
}
