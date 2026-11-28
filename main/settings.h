#pragma once

// Einstellungen (Zeitplan + Motor): Struct, Grenzwerte, Pruefung und Umrechnung
// aelterer Speicherformate. Reine Logik ohne ESP-Abhaengigkeiten (siehe
// test/test_settings.c). Das Speichern in NVS steht in settings_store.c.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Werkseinstellungen - gelten beim ersten Start und fuer jedes fehlende oder
// ungueltige Feld. Danach ueber die Weboberflaeche (Zahnrad) anpassbar.
#define DEFAULT_CRUISE_SPS     500   // Reisegeschwindigkeit in Vollschritten pro Sekunde
#define DEFAULT_RAMP_MS        50    // Beschleunigungszeit bis zur Reisegeschwindigkeit
#define DEFAULT_MAX_RUNTIME_S  60    // Stufe 2: max. Fahrzeit bis zum Ziel-Endschalter
#define DEFAULT_BREAKAWAY_MS   3000  // Stufe 1: so schnell muss der Start-Endschalter frei werden

// Zulaessige Bereiche
#define SETTINGS_OFFSET_MAX_MIN   720   // Versatz Sonnenauf-/untergang: +-12 h
#define SETTINGS_CRUISE_SPS_MIN   20
#define SETTINGS_CRUISE_SPS_MAX   1500
#define SETTINGS_RAMP_MS_MIN      0     // 0 = keine Rampe
#define SETTINGS_RAMP_MS_MAX      2000
#define SETTINGS_RUNTIME_S_MIN    5
#define SETTINGS_RUNTIME_S_MAX    600
#define SETTINGS_BREAKAWAY_MS_MIN 500
#define SETTINGS_BREAKAWAY_MS_MAX 30000   // und immer kleiner als die maximale Laufzeit

typedef struct {
    // Zeitplan (ob er aktiv ist, entscheidet der Betriebsmodus, siehe control_logic.h)
    double  latitude;
    double  longitude;
    int32_t open_offset_min;      // Minuten relativ zum Sonnenaufgang (negativ = frueher)
    int32_t close_offset_min;     // Minuten relativ zum Sonnenuntergang (negativ = frueher)
    // Motor
    int32_t cruise_sps;           // Reisegeschwindigkeit in Vollschritten/s
    int32_t ramp_ms;              // Beschleunigungszeit (0 = keine Rampe)
    // Zweistufiger Schutz (siehe move_door in main.c):
    int32_t breakaway_ms;         // Stufe 1, Losbrech-Zeit: Startet die Klappe an einem Endschalter,
                                  // muss er in dieser Zeit frei werden (sonst Fehler E1)
    int32_t max_runtime_s;        // Stufe 2, maximale Laufzeit: in dieser Zeit muss der Ziel-
                                  // Endschalter erreicht sein (sonst Fehler E2)
    bool    invert_direction;     // Drehrichtung umkehren. false = Standard-Verkabelung
    bool    keep_motor_energized; // Motor nach der Fahrt bestromt lassen (Haltemoment).
                                  // false = Standby: Treiber nach jeder Fahrt stromlos
    bool    soft_landing;         // vor dem Endschalter abbremsen (nutzt die gelernte Strecke)
} settings_t;

// Standard: Standort Stuttgart (Stadtmitte), Oeffnen zum Sonnenaufgang,
// Schliessen 20 Min. nach Sonnenuntergang (Nachzuegler-Puffer).
void settings_set_defaults(settings_t *s);

// Prueft alle Felder. Bei einem Verstoss false und *err zeigt auf einen
// statischen Fehlertext (fuer die HTTP-Antwort).
bool settings_validate(const settings_t *s, const char **err);

// Ersetzt jedes ungueltige Feld durch den Standardwert (NaN zaehlt als
// ungueltig). Rueckgabe: Anzahl ersetzter Felder.
int settings_sanitize(settings_t *s);

// ===========================================================================
// Aeltere Speicherformate. Beim Update werden sie einmalig umgerechnet, so dass
// sich die Klappe danach physikalisch genauso verhaelt wie vorher.
// ===========================================================================

// ---- Format 2 (Firmware 1.4.1 - 1.6.0): einzelne NVS-Keys ----
typedef struct {
    bool     enabled;            // Zeitplan aktiv (heute: Betriebsmodus Automatik)
    double   latitude;
    double   longitude;
    int32_t  open_offset_min;
    int32_t  close_offset_min;
    int32_t  cruise_sps;
    int32_t  ramp_ms;
    uint32_t max_steps_per_move; // alte, schrittbasierte Sicherheitsabschaltung
    bool     invert_direction;   // alte Bedeutung der Drehrichtung
    bool     motor_standby;      // alte Bedeutung: true = stromlos nach der Fahrt
    bool     soft_landing;
} settings_v2_t;

// Standardwerte von Format 2 (fuer Keys, die in einem alten Speicher fehlen).
void settings_v2_set_defaults(settings_v2_t *v2);

// Format 2 -> aktuelles Format. *auto_mode = ob der Zeitplan aktiv war.
// - Drehrichtung: Die Logik des DIR-Pins ist seit 2.0.0 getauscht. Der
//   gespeicherte Wert wird deshalb umgedreht - die Klappe faehrt danach
//   physikalisch in dieselbe Richtung wie vorher.
// - Standby: keep_motor_energized = !motor_standby (gleiches Verhalten).
// - Die unveraenderten Werkseinstellungen von 1.5.0 (400 Schritte/s, 400 ms)
//   werden durch die neuen ersetzt; eigene Werte bleiben erhalten.
// - Sicherheits-Schrittzahl -> Maximallaufzeit (siehe settings_runtime_from_steps).
void settings_from_v2(const settings_v2_t *v2, settings_t *out, bool *auto_mode);

// Rechnet die alte Sicherheits-Schrittzahl in eine Maximallaufzeit um:
// Fahrzeit der Schritte bei Reisegeschwindigkeit plus Rampe, aufgerundet. Beim
// alten Standardwert (20000) mindestens der neue Standard (60 s) - bei langsamer
// eigener Geschwindigkeit entsprechend mehr, damit keine Fahrt, die bisher
// erlaubt war, jetzt als Fehler abbricht.
int32_t settings_runtime_from_steps(uint32_t max_steps, int32_t cruise_sps, int32_t ramp_ms);

// Rechnet die Einstellung "Pause zwischen Schritten in ms" (Firmware <= 1.4.1)
// in eine Reisegeschwindigkeit um. Der alte Standardwert (6 ms) wird durch den
// Standard von Format 2 (400) ersetzt.
int32_t settings_cruise_from_step_delay(int32_t step_delay_ms);

// ---- Format 1 (Firmware 1.3.0/1.4.0): ein einziger Struct-Blob ----
// Bildet das alte Layout 1:1 nach (alle bools als uint8_t: gleiche Groesse
// und Ausrichtung wie bool).
typedef struct {
    uint8_t  enabled;
    double   latitude;
    double   longitude;
    int32_t  open_offset_min;
    int32_t  close_offset_min;
    int32_t  step_delay_ms;
    uint32_t max_steps_per_move;
    uint8_t  invert_direction;
    uint8_t  motor_standby;
} legacy_settings_t;

// Wandelt einen alten Blob in Format 2 um. false, wenn die Groesse nicht passt.
bool settings_v2_from_legacy_blob(const void *blob, size_t size, settings_v2_t *out);
