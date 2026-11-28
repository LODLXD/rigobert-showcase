// Prueft Grenzwerte, Bereinigung und die Umrechnung aelterer Speicherformate.

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "settings.h"

static int failures = 0;

#define CHECK(cond, ...) do { if (!(cond)) { printf("FEHLER: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static void test_defaults(void)
{
    settings_t s;
    settings_set_defaults(&s);
    const char *err = NULL;
    CHECK(settings_validate(&s, &err), "Standardwerte muessen gueltig sein (%s)", err ? err : "-");
    CHECK(s.cruise_sps == 500 && s.ramp_ms == 50, "neue Werkseinstellung 500 Schritte/s, 50 ms");
    CHECK(s.max_runtime_s == 60, "Maximallaufzeit 60 s");
    CHECK(s.breakaway_ms == 3000, "Losbrech-Zeit 3 s");
    CHECK(!s.keep_motor_energized, "Standard = Standby (Motor nach der Fahrt stromlos)");
    CHECK(!s.invert_direction && !s.soft_landing, "Drehrichtung Standard, sanftes Anhalten aus");
    CHECK(s.close_offset_min == 20 && s.open_offset_min == 0, "Zeitplan 0/+20 Min.");
}

static void test_validate(void)
{
    settings_t s;
    const char *err = NULL;

    settings_set_defaults(&s); s.max_runtime_s = 4;
    CHECK(!settings_validate(&s, &err) && err != NULL, "Laufzeit 4 s abgelehnt");
    settings_set_defaults(&s); s.max_runtime_s = 601;
    CHECK(!settings_validate(&s, &err), "Laufzeit 601 s abgelehnt");
    settings_set_defaults(&s); s.max_runtime_s = 5;
    CHECK(settings_validate(&s, &err), "Laufzeit 5 s gueltig");
    settings_set_defaults(&s); s.breakaway_ms = 499;
    CHECK(!settings_validate(&s, &err), "Losbrech-Zeit 0,499 s abgelehnt");
    settings_set_defaults(&s); s.breakaway_ms = 30001;
    CHECK(!settings_validate(&s, &err), "Losbrech-Zeit 30,001 s abgelehnt");
    settings_set_defaults(&s); s.breakaway_ms = 500;
    CHECK(settings_validate(&s, &err), "Losbrech-Zeit 0,5 s gueltig");
    settings_set_defaults(&s); s.max_runtime_s = 5; s.breakaway_ms = 5000;
    CHECK(!settings_validate(&s, &err) && strstr(err, "kleiner") != NULL, "Losbrech-Zeit muss kleiner als die Laufzeit sein");
    settings_set_defaults(&s); s.max_runtime_s = 5; s.breakaway_ms = 4900;
    CHECK(settings_validate(&s, &err), "Losbrech-Zeit knapp unter der Laufzeit gueltig");
    settings_set_defaults(&s); s.open_offset_min = 721;
    CHECK(!settings_validate(&s, &err), "Versatz 721 abgelehnt");
    settings_set_defaults(&s); s.latitude = NAN;
    CHECK(!settings_validate(&s, &err), "NaN abgelehnt");
    settings_set_defaults(&s); s.cruise_sps = 1501;
    CHECK(!settings_validate(&s, &err), "Reisegeschwindigkeit 1501 abgelehnt");
    settings_set_defaults(&s); s.ramp_ms = 0;
    CHECK(settings_validate(&s, &err), "Rampe 0 (keine) gueltig");
}

static void test_sanitize(void)
{
    settings_t s;
    settings_set_defaults(&s);
    s.latitude = 50.0;
    s.max_runtime_s = 0;
    s.longitude = NAN;
    CHECK(settings_sanitize(&s) == 2, "2 ungueltige Felder ersetzt");
    CHECK(s.latitude == 50.0 && s.max_runtime_s == 60 && !isnan(s.longitude), "nur ungueltige Felder ersetzt");

    settings_set_defaults(&s);
    s.max_runtime_s = 5;
    s.breakaway_ms = 8000;   // einzeln gueltig, aber nicht kleiner als die Laufzeit
    CHECK(settings_sanitize(&s) == 1 && s.breakaway_ms == 2500, "Losbrech-Zeit >= Laufzeit wird auf die halbe Laufzeit begrenzt (%d)", (int)s.breakaway_ms);
}

static settings_v2_t make_v2(void)
{
    settings_v2_t v2;
    settings_v2_set_defaults(&v2);
    v2.enabled = true;
    v2.latitude = 52.52;
    v2.longitude = 13.405;
    v2.open_offset_min = -10;
    v2.close_offset_min = 35;
    return v2;
}

static void test_v2_direction_and_standby_keep_behavior(void)
{
    settings_t s;
    bool autom;

    settings_v2_t v2 = make_v2();
    v2.invert_direction = true;   // Klappe brauchte bisher "umkehren"
    v2.motor_standby = false;     // Motor blieb bisher bestromt
    settings_from_v2(&v2, &s, &autom);
    CHECK(!s.invert_direction, "bisher 'umkehren' -> jetzt Standard (Richtung im Code getauscht)");
    CHECK(s.keep_motor_energized, "bisher bestromt -> bleibt bestromt");
    CHECK(autom, "Zeitplan war aktiv -> Automatik");

    v2.invert_direction = false;
    v2.motor_standby = true;
    v2.enabled = false;
    settings_from_v2(&v2, &s, &autom);
    CHECK(s.invert_direction, "bisher Standard -> jetzt 'umkehren' (physikalisch gleiche Richtung)");
    CHECK(!s.keep_motor_energized, "bisher Standby -> bleibt Standby");
    CHECK(!autom, "Zeitplan war aus -> Manuell");
}

static void test_v2_speed_and_runtime(void)
{
    settings_t s;
    settings_v2_t v2 = make_v2();
    settings_from_v2(&v2, &s, NULL);
    CHECK(s.cruise_sps == 500 && s.ramp_ms == 50, "unveraenderte Werkseinstellung 400/400 -> neue 500/50");
    CHECK(s.max_runtime_s == 60, "alte Standard-Schrittzahl 20000 -> 60 s");
    CHECK(s.breakaway_ms == 3000, "Losbrech-Zeit gab es vorher nicht -> Standard 3 s");
    CHECK(s.latitude == 52.52 && s.open_offset_min == -10 && s.close_offset_min == 35, "Standort/Versatz uebernommen");

    v2.cruise_sps = 500;
    v2.ramp_ms = 50;
    v2.max_steps_per_move = 12000;
    settings_from_v2(&v2, &s, NULL);
    CHECK(s.cruise_sps == 500 && s.ramp_ms == 50, "eigene Werte bleiben");
    CHECK(s.max_runtime_s == 25, "12000 Schritte bei 500/s + 50 ms Rampe = 24,05 s -> 25 s, ist %d", (int)s.max_runtime_s);

    v2.cruise_sps = 300;
    v2.ramp_ms = 400;
    v2.max_steps_per_move = 100;
    settings_from_v2(&v2, &s, NULL);
    CHECK(s.cruise_sps == 300 && s.ramp_ms == 400, "eigene Werte 300/400 bleiben (nicht die alte Kombination)");
    CHECK(s.max_runtime_s == SETTINGS_RUNTIME_S_MIN, "sehr kleine Schrittzahl -> Mindestlaufzeit");
}

static void test_runtime_from_steps(void)
{
    CHECK(settings_runtime_from_steps(20000, 400, 400) == 60, "alter Standard -> 60");
    CHECK(settings_runtime_from_steps(20000, 300, 0) == 67, "alter Standard bei langsamen 300 Schritten/s -> 67 s (bisher erlaubte Fahrzeit), ist %d",
          (int)settings_runtime_from_steps(20000, 300, 0));
    CHECK(settings_runtime_from_steps(20000, 500, 50) == 60, "alter Standard bei 500 Schritten/s -> Mindestwert 60 s");
    CHECK(settings_runtime_from_steps(200000, 20, 0) == SETTINGS_RUNTIME_S_MAX, "riesig -> Maximum");
    CHECK(settings_runtime_from_steps(5000, 0, 0) == 60, "kaputte Geschwindigkeit -> Standard");
}

static legacy_settings_t make_legacy(void)
{
    legacy_settings_t old;
    memset(&old, 0, sizeof(old));
    old.enabled = 1;
    old.latitude = 52.52;
    old.longitude = 13.405;
    old.open_offset_min = -10;
    old.close_offset_min = 35;
    old.step_delay_ms = 6;
    old.max_steps_per_move = 20000;
    old.invert_direction = 1;
    old.motor_standby = 0;
    return old;
}

static void test_legacy_blob_chain(void)
{
    legacy_settings_t old = make_legacy();
    settings_v2_t v2;
    settings_t s;
    bool autom = false;
    CHECK(settings_v2_from_legacy_blob(&old, sizeof(old), &v2), "alter Blob erkannt");
    settings_from_v2(&v2, &s, &autom);
    CHECK(autom && s.latitude == 52.52 && s.close_offset_min == 35, "Zeitplan und Standort ueber beide Stufen uebernommen");
    CHECK(s.cruise_sps == 500 && s.ramp_ms == 50 && s.max_runtime_s == 60, "alte Standardwerte -> neue Standardwerte");
    CHECK(!s.invert_direction && s.keep_motor_energized, "Richtung und Bestromung physikalisch unveraendert");

    old.step_delay_ms = 9;  // eigene Geschwindigkeit: 100 Schritte/s
    settings_v2_from_legacy_blob(&old, sizeof(old), &v2);
    settings_from_v2(&v2, &s, NULL);
    CHECK(s.cruise_sps == 100, "eigene alte Geschwindigkeit 9 ms -> 100 Schritte/s, ist %d", (int)s.cruise_sps);
}

static void test_legacy_garbage_and_size(void)
{
    legacy_settings_t old = make_legacy();
    old.motor_standby = 0xA7;  // Fuellbyte aus Firmware 1.3.0
    settings_v2_t v2;
    CHECK(settings_v2_from_legacy_blob(&old, sizeof(old), &v2) && !v2.motor_standby, "Fuellbyte schaltet Standby nicht ein");
    CHECK(!settings_v2_from_legacy_blob(&old, sizeof(old) - 1, &v2), "falsche Groesse abgelehnt");
    CHECK(!settings_v2_from_legacy_blob(NULL, sizeof(old), &v2), "NULL abgelehnt");

    old = make_legacy();
    old.open_offset_min = 5000000;
    settings_t s;
    settings_v2_from_legacy_blob(&old, sizeof(old), &v2);
    settings_from_v2(&v2, &s, NULL);
    CHECK(s.open_offset_min == 0 && s.latitude == 52.52, "ungueltiger Wert bereinigt, gueltige bleiben");
}

static void test_cruise_from_step_delay(void)
{
    CHECK(settings_cruise_from_step_delay(6) == 400, "alter Standard 6 ms -> 400 (Format-2-Standard)");
    CHECK(settings_cruise_from_step_delay(3) == 250, "3 ms -> 250");
    CHECK(settings_cruise_from_step_delay(100) == SETTINGS_CRUISE_SPS_MIN, "100 ms -> Minimum");
    CHECK(settings_cruise_from_step_delay(0) == 400, "ungueltig -> Standard");
}

int main(void)
{
    test_defaults();
    test_validate();
    test_sanitize();
    test_v2_direction_and_standby_keep_behavior();
    test_v2_speed_and_runtime();
    test_runtime_from_steps();
    test_legacy_blob_chain();
    test_legacy_garbage_and_size();
    test_cruise_from_step_delay();

    if (failures == 0) {
        printf("test_settings: OK\n");
        return 0;
    }
    printf("test_settings: %d Fehler\n", failures);
    return 1;
}
