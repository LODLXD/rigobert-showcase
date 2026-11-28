#include "motion_profile.h"

#include <math.h>

static uint16_t period_from_rate(double rate)
{
    double p = round(1000000.0 / rate);
    if (p < 1.0) {
        p = 1.0;
    }
    if (p > 65535.0) {
        p = 65535.0;
    }
    return (uint16_t)p;
}

void motion_build_ramp(motion_ramp_t *ramp, uint32_t start_rate, uint32_t cruise_rate, uint32_t ramp_ms)
{
    if (start_rate < 1) {
        start_rate = 1;
    }
    if (cruise_rate < 1) {
        cruise_rate = 1;
    }
    if (cruise_rate > MOTION_MAX_STEP_RATE) {
        cruise_rate = MOTION_MAX_STEP_RATE;
    }

    uint16_t cruise_period = period_from_rate((double)cruise_rate);

    if (cruise_rate <= start_rate || ramp_ms == 0) {
        ramp->period_us[0] = cruise_period;
        ramp->len = 1;
        return;
    }

    // Konstante Beschleunigung: v(n) = sqrt(v0^2 + 2*a*n) nach n Schritten.
    double v0 = (double)start_rate;
    double vc = (double)cruise_rate;
    double accel = (vc - v0) / ((double)ramp_ms / 1000.0);  // Schritte/s^2
    double wanted = (vc * vc - v0 * v0) / (2.0 * accel);    // Schritte bis Reisegeschwindigkeit

    uint32_t n = (uint32_t)ceil(wanted);
    if (n < 2) {
        n = 2;
    }
    if (n > MOTION_RAMP_MAX) {
        n = MOTION_RAMP_MAX;
    }
    accel = (vc * vc - v0 * v0) / (2.0 * (double)n);        // exakt fuer n Schritte

    for (uint32_t i = 0; i < n; i++) {
        double v = sqrt(v0 * v0 + 2.0 * accel * (double)i);
        if (v > vc) {
            v = vc;
        }
        ramp->period_us[i] = period_from_rate(v);
    }
    ramp->period_us[n - 1] = cruise_period; // letzter Schritt exakt Reisegeschwindigkeit
    ramp->len = n;
}

uint32_t motion_decel_start(uint32_t travel_steps, uint32_t ramp_len)
{
    if (ramp_len < 2) {
        return UINT32_MAX;
    }

    uint32_t margin = travel_steps / 32; // ca. 3 %: Rest langsam bis zum Endschalter
    if (travel_steps <= 2 * ramp_len + margin) {
        return UINT32_MAX;
    }
    return travel_steps - margin - ramp_len;
}
