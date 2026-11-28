#include "settings_store.h"

#include <math.h>
#include <stdint.h>
#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "settings";

#define NVS_NAMESPACE       "huehnerklappe"
#define NVS_KEY_LEGACY_BLOB "schedule"   // Format 1 (bis Firmware 1.4.0)
#define NVS_KEY_VERSION     "cfg_ver"

// Format 3 (ab 2.0.0). Einzelne Keys statt eines Struct-Blobs: ein neues Feld
// braucht nur einen weiteren Key; fehlt er, gilt sein Standardwert.
#define STORE_VERSION 3

// Breiten-/Laengengrad als Ganzzahl in Millionstel Grad (Aufloesung ~0,1 m).
#define COORD_SCALE 1000000.0

static void read_i32(nvs_handle_t h, const char *key, int32_t *value)
{
    int32_t v;
    if (nvs_get_i32(h, key, &v) == ESP_OK) {
        *value = v;
    }
}

static void read_u32(nvs_handle_t h, const char *key, uint32_t *value)
{
    uint32_t v;
    if (nvs_get_u32(h, key, &v) == ESP_OK) {
        *value = v;
    }
}

static void read_bool(nvs_handle_t h, const char *key, bool *value)
{
    uint8_t v;
    if (nvs_get_u8(h, key, &v) == ESP_OK) {
        *value = (v == 1);
    }
}

static void read_coord(nvs_handle_t h, const char *key, double *value)
{
    int32_t v;
    if (nvs_get_i32(h, key, &v) == ESP_OK) {
        *value = (double)v / COORD_SCALE;
    }
}

// Format 2 (Firmware 1.4.1 - 1.6.0)
static void load_v2(nvs_handle_t h, settings_v2_t *v2)
{
    settings_v2_set_defaults(v2);
    read_bool(h, "enabled", &v2->enabled);
    read_coord(h, "lat_e6", &v2->latitude);
    read_coord(h, "lon_e6", &v2->longitude);
    read_i32(h, "open_off", &v2->open_offset_min);
    read_i32(h, "close_off", &v2->close_offset_min);
    // 1.4.1 kannte "step_ms" (Pause zwischen Schritten) statt Reisegeschwindigkeit
    int32_t cruise, legacy_ms;
    if (nvs_get_i32(h, "cruise_sps", &cruise) == ESP_OK) {
        v2->cruise_sps = cruise;
    } else if (nvs_get_i32(h, "step_ms", &legacy_ms) == ESP_OK) {
        v2->cruise_sps = settings_cruise_from_step_delay(legacy_ms);
    }
    read_i32(h, "ramp_ms", &v2->ramp_ms);
    read_u32(h, "max_steps", &v2->max_steps_per_move);
    read_bool(h, "invert", &v2->invert_direction);
    read_bool(h, "standby", &v2->motor_standby);
    read_bool(h, "soft_land", &v2->soft_landing);
}

// Format 1 (bis Firmware 1.4.0): Struct-Blob
static bool load_v1(nvs_handle_t h, settings_v2_t *v2)
{
    uint8_t buf[128];
    size_t size = 0;

    if (nvs_get_blob(h, NVS_KEY_LEGACY_BLOB, NULL, &size) != ESP_OK || size > sizeof(buf)) {
        return false;
    }
    if (nvs_get_blob(h, NVS_KEY_LEGACY_BLOB, buf, &size) != ESP_OK) {
        return false;
    }
    if (!settings_v2_from_legacy_blob(buf, size, v2)) {
        ESP_LOGW(TAG, "Alter Einstellungs-Blob hat unbekanntes Format (%u Bytes), wird ignoriert", (unsigned)size);
        return false;
    }
    return true;
}

static void erase_old_keys(void)
{
    static const char *old_keys[] = { NVS_KEY_LEGACY_BLOB, "enabled", "step_ms", "max_steps", "standby" };
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    for (size_t i = 0; i < sizeof(old_keys) / sizeof(old_keys[0]); i++) {
        nvs_erase_key(h, old_keys[i]); // "nicht gefunden" ist egal
    }
    nvs_commit(h);
    nvs_close(h);
}

void settings_store_load(settings_t *out, op_mode_t *mode, fault_reason_t *fault)
{
    settings_set_defaults(out);
    *mode  = MODE_AUTO;   // ab Werk: Zeitplan aktiv (sofern die Position bekannt ist)
    *fault = FAULT_NONE;

    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGW(TAG, "NVS nicht lesbar, nutze Standardwerte");
        return;
    }

    bool migrated = false;
    uint8_t version = 0;
    nvs_get_u8(h, NVS_KEY_VERSION, &version);

    if (version == STORE_VERSION) {
        read_coord(h, "lat_e6", &out->latitude);
        read_coord(h, "lon_e6", &out->longitude);
        read_i32(h, "open_off", &out->open_offset_min);
        read_i32(h, "close_off", &out->close_offset_min);
        read_i32(h, "cruise_sps", &out->cruise_sps);
        read_i32(h, "ramp_ms", &out->ramp_ms);
        read_i32(h, "runtime_s", &out->max_runtime_s);
        read_i32(h, "break_ms", &out->breakaway_ms);   // seit 2.1.0; fehlt -> Standard
        read_bool(h, "invert", &out->invert_direction);
        read_bool(h, "keep_on", &out->keep_motor_energized);
        read_bool(h, "soft_land", &out->soft_landing);

        uint8_t m, f;
        if (nvs_get_u8(h, "mode", &m) == ESP_OK && m <= MODE_FAULT) {
            *mode = (op_mode_t)m;
        }
        if (nvs_get_u8(h, "fault", &f) == ESP_OK && f <= FAULT_REASON_MAX) {
            *fault = (fault_reason_t)f;
        }
    } else {
        settings_v2_t v2;
        bool have_old = false;
        if (version == 2) {
            load_v2(h, &v2);
            have_old = true;
            ESP_LOGI(TAG, "Einstellungen aus Firmware 1.4.1-1.6.0 gefunden, werden umgerechnet");
        } else if (load_v1(h, &v2)) {
            have_old = true;
            ESP_LOGI(TAG, "Einstellungen aus Firmware 1.3/1.4.0 gefunden, werden umgerechnet");
        } else {
            ESP_LOGI(TAG, "Keine gespeicherten Einstellungen gefunden, nutze Standardwerte");
        }
        if (have_old) {
            bool auto_mode = true;
            settings_from_v2(&v2, out, &auto_mode);
            *mode = auto_mode ? MODE_AUTO : MODE_MANUAL;
            migrated = true;
            ESP_LOGI(TAG, "Umgerechnet: Drehrichtung umkehren=%d, Motor bestromt=%d, Laufzeit=%d s, %d Schritte/s, %d ms",
                     out->invert_direction, out->keep_motor_energized, (int)out->max_runtime_s,
                     (int)out->cruise_sps, (int)out->ramp_ms);
        }
    }

    int fixed = settings_sanitize(out);
    if (fixed > 0) {
        ESP_LOGW(TAG, "%d ungueltige(r) gespeicherte(r) Wert(e) durch Standard ersetzt", fixed);
    }
    nvs_close(h);

    if (migrated) {
        // Erst das neue Format sicher schreiben, dann die alten Keys entfernen.
        if (settings_store_save(out) == ESP_OK && settings_store_save_mode(*mode, FAULT_NONE) == ESP_OK) {
            erase_old_keys();
        } else {
            ESP_LOGW(TAG, "Umgerechnete Einstellungen konnten nicht gespeichert werden - alter Stand bleibt erhalten");
        }
    }

    ESP_LOGI(TAG, "Einstellungen: lat=%.4f lon=%.4f Versatz=%d/%d Min., Modus=%d",
             out->latitude, out->longitude, (int)out->open_offset_min, (int)out->close_offset_min, (int)*mode);
}

esp_err_t settings_store_save(const settings_t *s)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }

    #define TRY(expr) do { err = (expr); if (err != ESP_OK) goto done; } while (0)
    TRY(nvs_set_i32(h, "lat_e6", (int32_t)llround(s->latitude * COORD_SCALE)));
    TRY(nvs_set_i32(h, "lon_e6", (int32_t)llround(s->longitude * COORD_SCALE)));
    TRY(nvs_set_i32(h, "open_off", s->open_offset_min));
    TRY(nvs_set_i32(h, "close_off", s->close_offset_min));
    TRY(nvs_set_i32(h, "cruise_sps", s->cruise_sps));
    TRY(nvs_set_i32(h, "ramp_ms", s->ramp_ms));
    TRY(nvs_set_i32(h, "runtime_s", s->max_runtime_s));
    TRY(nvs_set_i32(h, "break_ms", s->breakaway_ms));
    TRY(nvs_set_u8(h, "invert", s->invert_direction ? 1 : 0));
    TRY(nvs_set_u8(h, "keep_on", s->keep_motor_energized ? 1 : 0));
    TRY(nvs_set_u8(h, "soft_land", s->soft_landing ? 1 : 0));
    TRY(nvs_set_u8(h, NVS_KEY_VERSION, STORE_VERSION));
    TRY(nvs_commit(h));
    #undef TRY

done:
    nvs_close(h);
    return err;
}

esp_err_t settings_store_save_mode(op_mode_t mode, fault_reason_t fault)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_u8(h, "mode", (uint8_t)mode);
    if (err == ESP_OK) {
        err = nvs_set_u8(h, "fault", (uint8_t)fault);
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

uint32_t settings_store_load_travel(void)
{
    nvs_handle_t h;
    uint32_t v = 0;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) {
        return 0;
    }
    if (nvs_get_u32(h, "travel", &v) != ESP_OK) {
        v = 0;
    }
    nvs_close(h);
    return v;
}

esp_err_t settings_store_save_travel(uint32_t full_steps)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_u32(h, "travel", full_steps);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

void settings_store_load_counters(counters_t *c)
{
    c->steps  = 0;
    c->opens  = 0;
    c->closes = 0;

    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    uint64_t steps;
    if (nvs_get_u64(h, "cnt_steps", &steps) == ESP_OK) {
        c->steps = steps;
    }
    read_u32(h, "cnt_open", &c->opens);
    read_u32(h, "cnt_close", &c->closes);
    nvs_close(h);
}

esp_err_t settings_store_save_counters(const counters_t *c)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_u64(h, "cnt_steps", c->steps);
    if (err == ESP_OK) {
        err = nvs_set_u32(h, "cnt_open", c->opens);
    }
    if (err == ESP_OK) {
        err = nvs_set_u32(h, "cnt_close", c->closes);
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}
