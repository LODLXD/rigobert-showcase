#include "settings.h"

#include <math.h>
#include <string.h>

void settings_set_defaults(settings_t *s)
{
    s->latitude             = 48.7758;
    s->longitude            = 9.1829;
    s->open_offset_min      = 0;
    s->close_offset_min     = 20;
    s->cruise_sps           = DEFAULT_CRUISE_SPS;
    s->ramp_ms              = DEFAULT_RAMP_MS;
    s->max_runtime_s        = DEFAULT_MAX_RUNTIME_S;
    s->breakaway_ms         = DEFAULT_BREAKAWAY_MS;
    s->invert_direction     = false;
    s->keep_motor_energized = false;
    s->soft_landing         = false;
}

// Vergleiche so formuliert, dass NaN durchfaellt (jeder Vergleich mit NaN ist false).
static bool lat_ok(double v)      { return v >= -90.0 && v <= 90.0; }
static bool lon_ok(double v)      { return v >= -180.0 && v <= 180.0; }
static bool offset_ok(int32_t v)  { return v >= -SETTINGS_OFFSET_MAX_MIN && v <= SETTINGS_OFFSET_MAX_MIN; }
static bool cruise_ok(int32_t v)  { return v >= SETTINGS_CRUISE_SPS_MIN && v <= SETTINGS_CRUISE_SPS_MAX; }
static bool ramp_ok(int32_t v)    { return v >= SETTINGS_RAMP_MS_MIN && v <= SETTINGS_RAMP_MS_MAX; }
static bool runtime_ok(int32_t v) { return v >= SETTINGS_RUNTIME_S_MIN && v <= SETTINGS_RUNTIME_S_MAX; }
static bool breakaway_ok(int32_t v) { return v >= SETTINGS_BREAKAWAY_MS_MIN && v <= SETTINGS_BREAKAWAY_MS_MAX; }

bool settings_validate(const settings_t *s, const char **err)
{
    const char *msg = NULL;

    if (!lat_ok(s->latitude)) {
        msg = "Breitengrad ausserhalb [-90,90]";
    } else if (!lon_ok(s->longitude)) {
        msg = "Laengengrad ausserhalb [-180,180]";
    } else if (!offset_ok(s->open_offset_min)) {
        msg = "Oeffnen-Versatz ausserhalb [-720,720] Min.";
    } else if (!offset_ok(s->close_offset_min)) {
        msg = "Schliessen-Versatz ausserhalb [-720,720] Min.";
    } else if (!cruise_ok(s->cruise_sps)) {
        msg = "Reisegeschwindigkeit ausserhalb [20,1500] Schritte/s";
    } else if (!ramp_ok(s->ramp_ms)) {
        msg = "Beschleunigung ausserhalb [0,2000] ms";
    } else if (!runtime_ok(s->max_runtime_s)) {
        msg = "Maximale Laufzeit ausserhalb [5,600] s";
    } else if (!breakaway_ok(s->breakaway_ms)) {
        msg = "Losbrech-Zeit ausserhalb [0.5,30] s";
    } else if ((int64_t)s->breakaway_ms >= (int64_t)s->max_runtime_s * 1000) {
        msg = "Losbrech-Zeit muss kleiner als die maximale Laufzeit sein";
    }

    if (msg != NULL) {
        if (err != NULL) {
            *err = msg;
        }
        return false;
    }
    return true;
}

int settings_sanitize(settings_t *s)
{
    settings_t def;
    settings_set_defaults(&def);
    int fixed = 0;

    if (!lat_ok(s->latitude))            { s->latitude = def.latitude; fixed++; }
    if (!lon_ok(s->longitude))           { s->longitude = def.longitude; fixed++; }
    if (!offset_ok(s->open_offset_min))  { s->open_offset_min = def.open_offset_min; fixed++; }
    if (!offset_ok(s->close_offset_min)) { s->close_offset_min = def.close_offset_min; fixed++; }
    if (!cruise_ok(s->cruise_sps))       { s->cruise_sps = def.cruise_sps; fixed++; }
    if (!ramp_ok(s->ramp_ms))            { s->ramp_ms = def.ramp_ms; fixed++; }
    if (!runtime_ok(s->max_runtime_s))   { s->max_runtime_s = def.max_runtime_s; fixed++; }
    if (!breakaway_ok(s->breakaway_ms))  { s->breakaway_ms = def.breakaway_ms; fixed++; }
    if ((int64_t)s->breakaway_ms >= (int64_t)s->max_runtime_s * 1000) {
        // Stufe 1 muss vor Stufe 2 greifen: auf die halbe Laufzeit begrenzen
        int32_t half = s->max_runtime_s * 500;
        s->breakaway_ms = half < SETTINGS_BREAKAWAY_MS_MIN ? SETTINGS_BREAKAWAY_MS_MIN : half;
        fixed++;
    }

    return fixed;
}

// ---------------------------------------------------------------------------
// Aeltere Formate
// ---------------------------------------------------------------------------

#define V2_DEFAULT_CRUISE_SPS  400
#define V2_DEFAULT_RAMP_MS     400
#define V2_DEFAULT_MAX_STEPS   20000

void settings_v2_set_defaults(settings_v2_t *v2)
{
    v2->enabled            = true;
    v2->latitude           = 48.7758;
    v2->longitude          = 9.1829;
    v2->open_offset_min    = 0;
    v2->close_offset_min   = 20;
    v2->cruise_sps         = V2_DEFAULT_CRUISE_SPS;
    v2->ramp_ms            = V2_DEFAULT_RAMP_MS;
    v2->max_steps_per_move = V2_DEFAULT_MAX_STEPS;
    v2->invert_direction   = false;
    v2->motor_standby      = false;
    v2->soft_landing       = false;
}

int32_t settings_runtime_from_steps(uint32_t max_steps, int32_t cruise_sps, int32_t ramp_ms)
{
    if (cruise_sps <= 0) {
        return DEFAULT_MAX_RUNTIME_S;
    }
    double seconds = (double)max_steps / (double)cruise_sps + (double)(ramp_ms > 0 ? ramp_ms : 0) / 1000.0;
    double s = ceil(seconds);
    if (max_steps == V2_DEFAULT_MAX_STEPS && s < DEFAULT_MAX_RUNTIME_S) {
        // nie angepasste Schrittzahl: mindestens die neue Werkseinstellung
        s = DEFAULT_MAX_RUNTIME_S;
    }
    if (s < SETTINGS_RUNTIME_S_MIN) {
        return SETTINGS_RUNTIME_S_MIN;
    }
    if (s > SETTINGS_RUNTIME_S_MAX) {
        return SETTINGS_RUNTIME_S_MAX;
    }
    return (int32_t)s;
}

void settings_from_v2(const settings_v2_t *v2, settings_t *out, bool *auto_mode)
{
    settings_set_defaults(out);
    out->latitude         = v2->latitude;
    out->longitude        = v2->longitude;
    out->open_offset_min  = v2->open_offset_min;
    out->close_offset_min = v2->close_offset_min;

    if (v2->cruise_sps == V2_DEFAULT_CRUISE_SPS && v2->ramp_ms == V2_DEFAULT_RAMP_MS) {
        // nie angepasst -> neue Werkseinstellung
        out->cruise_sps = DEFAULT_CRUISE_SPS;
        out->ramp_ms    = DEFAULT_RAMP_MS;
    } else {
        out->cruise_sps = v2->cruise_sps;
        out->ramp_ms    = v2->ramp_ms;
    }

    out->max_runtime_s        = settings_runtime_from_steps(v2->max_steps_per_move, out->cruise_sps, out->ramp_ms);
    out->invert_direction     = !v2->invert_direction;
    out->keep_motor_energized = !v2->motor_standby;
    out->soft_landing         = v2->soft_landing;

    if (auto_mode != NULL) {
        *auto_mode = v2->enabled;
    }
    settings_sanitize(out);
}

int32_t settings_cruise_from_step_delay(int32_t step_delay_ms)
{
    if (step_delay_ms < 1 || step_delay_ms == 6) {
        return V2_DEFAULT_CRUISE_SPS; // unbrauchbar oder der alte (laute) Standard
    }
    // Ein Schritt dauerte "Pause + 1 ms Impuls".
    double sps = 1000.0 / ((double)step_delay_ms + 1.0);
    if (sps < SETTINGS_CRUISE_SPS_MIN) {
        return SETTINGS_CRUISE_SPS_MIN;
    }
    if (sps > SETTINGS_CRUISE_SPS_MAX) {
        return SETTINGS_CRUISE_SPS_MAX;
    }
    return (int32_t)(sps + 0.5);
}

bool settings_v2_from_legacy_blob(const void *blob, size_t size, settings_v2_t *out)
{
    if (blob == NULL || size != sizeof(legacy_settings_t)) {
        return false;
    }

    legacy_settings_t old;
    memcpy(&old, blob, sizeof(old));

    settings_v2_set_defaults(out);
    out->enabled            = old.enabled != 0;
    out->latitude           = old.latitude;
    out->longitude          = old.longitude;
    out->open_offset_min    = old.open_offset_min;
    out->close_offset_min   = old.close_offset_min;
    out->cruise_sps         = settings_cruise_from_step_delay(old.step_delay_ms);
    out->max_steps_per_move = old.max_steps_per_move;
    out->invert_direction   = old.invert_direction == 1;
    // In Blobs aus Firmware 1.3.0 lag an dieser Stelle noch Fuellmaterial des
    // Structs (unbestimmter Inhalt). Nur exakt 1 gilt als "an".
    out->motor_standby      = old.motor_standby == 1;
    return true;
}
