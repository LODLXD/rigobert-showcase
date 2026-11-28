// Prueft die Rampenberechnung fuer den Schrittmotor.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "motion_profile.h"

static int failures = 0;

#define CHECK(cond, ...) do { if (!(cond)) { printf("FEHLER: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static motion_ramp_t ramp;

static int monotonic_non_increasing(const motion_ramp_t *r)
{
    for (uint32_t i = 1; i < r->len; i++) {
        if (r->period_us[i] > r->period_us[i - 1]) {
            return 0;
        }
    }
    return 1;
}

static double ramp_duration_ms(const motion_ramp_t *r)
{
    double us = 0;
    for (uint32_t i = 0; i < r->len; i++) {
        us += r->period_us[i];
    }
    return us / 1000.0;
}

static void test_standard_ramp(void)
{
    // Standardwerte: 100 -> 400 Schritte/s in 400 ms (Vollschritt)
    motion_build_ramp(&ramp, 100, 400, 400);
    CHECK(ramp.len > 10 && ramp.len < MOTION_RAMP_MAX, "Rampenlaenge unplausibel: %u", ramp.len);
    CHECK(ramp.period_us[0] == 10000, "erster Schritt muss der Startrate entsprechen (10000 us), ist %u", ramp.period_us[0]);
    CHECK(ramp.period_us[ramp.len - 1] == 2500, "letzter Schritt muss die Reisegeschwindigkeit sein (2500 us), ist %u", ramp.period_us[ramp.len - 1]);
    CHECK(monotonic_non_increasing(&ramp), "Perioden muessen monoton fallen (nie langsamer werden)");

    // Bei konstanter Beschleunigung ist die Dauer etwa die gewuenschte Rampenzeit.
    double d = ramp_duration_ms(&ramp);
    CHECK(d > 340.0 && d < 460.0, "Rampendauer soll ca. 400 ms sein, ist %.0f ms", d);
}

static void test_no_ramp(void)
{
    motion_build_ramp(&ramp, 100, 80, 400);   // Reise langsamer als Start
    CHECK(ramp.len == 1 && ramp.period_us[0] == 12500, "Reise <= Start: keine Rampe, sofort Reisegeschwindigkeit");

    motion_build_ramp(&ramp, 100, 400, 0);    // Rampenzeit 0
    CHECK(ramp.len == 1 && ramp.period_us[0] == 2500, "Rampenzeit 0: keine Rampe");
}

static void test_rate_is_capped(void)
{
    motion_build_ramp(&ramp, 100, 1000000, 100);
    CHECK(ramp.period_us[ramp.len - 1] == 1000000 / MOTION_MAX_STEP_RATE,
          "Reisegeschwindigkeit muss auf MOTION_MAX_STEP_RATE begrenzt werden, Periode ist %u", ramp.period_us[ramp.len - 1]);
}

static void test_table_cap(void)
{
    // Mikroschritt-Szenario (16x): die Rampe waere laenger als die Tabelle.
    motion_build_ramp(&ramp, 1600, 9600, 500);
    CHECK(ramp.len == MOTION_RAMP_MAX, "zu lange Rampe muss auf %d gekuerzt werden, ist %u", MOTION_RAMP_MAX, ramp.len);
    CHECK(monotonic_non_increasing(&ramp), "gekuerzte Rampe muss monoton bleiben");
    CHECK(ramp.period_us[ramp.len - 1] == 104, "gekuerzte Rampe endet trotzdem bei Reisegeschwindigkeit, ist %u", ramp.period_us[ramp.len - 1]);
}

static void test_period_lookup(void)
{
    motion_build_ramp(&ramp, 100, 400, 400);
    uint32_t last = ramp.len - 1;

    CHECK(motion_period_us(&ramp, 0, UINT32_MAX) == ramp.period_us[0], "Schritt 0 = Rampenanfang");
    CHECK(motion_period_us(&ramp, 5, UINT32_MAX) == ramp.period_us[5], "Schritt 5 = Rampeneintrag 5");
    CHECK(motion_period_us(&ramp, last + 1000, UINT32_MAX) == ramp.period_us[last], "nach der Rampe: konstante Reisegeschwindigkeit");

    // Abbremsen ab Schritt 5000: beginnt bei Reisegeschwindigkeit, endet bei Startgeschwindigkeit
    CHECK(motion_period_us(&ramp, 5000, 5000) == ramp.period_us[last], "Bremsbeginn: noch Reisegeschwindigkeit");
    CHECK(motion_period_us(&ramp, 5000 + last, 5000) == ramp.period_us[0], "Bremsende: Startgeschwindigkeit");
    CHECK(motion_period_us(&ramp, 5000 + last + 500, 5000) == ramp.period_us[0], "danach: Schleichfahrt bis zum Endschalter");

    uint32_t prev = 0;
    int ok = 1;
    for (uint32_t k = 0; k <= last; k++) {
        uint32_t p = motion_period_us(&ramp, 5000 + k, 5000);
        if (p < prev) ok = 0;
        prev = p;
    }
    CHECK(ok, "beim Abbremsen duerfen die Schritte nie schneller werden");

    // Ueberlappung: Anfahren und Abbremsen zugleich -> der langsamere Wert gilt
    CHECK(motion_period_us(&ramp, 3, 0) >= ramp.period_us[3], "bei Ueberlappung gilt der langsamere Wert");
}

static void test_decel_start(void)
{
    CHECK(motion_decel_start(4000, 200) == 4000 - 125 - 200, "Bremsbeginn bei 4000 Schritten Strecke: %u", motion_decel_start(4000, 200));
    CHECK(motion_decel_start(300, 200) == UINT32_MAX, "zu kurze Strecke: kein sanftes Anhalten");
    CHECK(motion_decel_start(0, 200) == UINT32_MAX, "unbekannte Strecke: kein sanftes Anhalten");
    CHECK(motion_decel_start(4000, 1) == UINT32_MAX, "ohne Rampe: kein sanftes Anhalten");
}

int main(void)
{
    test_standard_ramp();
    test_no_ramp();
    test_rate_is_capped();
    test_table_cap();
    test_period_lookup();
    test_decel_start();

    if (failures == 0) {
        printf("test_motion: OK\n");
        return 0;
    }
    printf("test_motion: %d Fehler\n", failures);
    return 1;
}
