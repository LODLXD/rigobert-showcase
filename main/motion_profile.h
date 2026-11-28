#pragma once

// Geschwindigkeitsprofil fuer den Schrittmotor: Beschleunigungsrampe (und
// optionales sanftes Abbremsen). Reine Rechenlogik ohne ESP-Abhaengigkeiten,
// damit sie am Rechner getestet werden kann (siehe test/test_motion.c).
//
// Warum eine Rampe: Ein Schrittmotor im Vollschritt hat bei niedrigen
// Schrittfrequenzen (typisch ca. 100-250 Schritte/s) eine Resonanzstelle, die
// als lautes Rattern hoerbar ist. Die Rampe faehrt schnell durch diesen Bereich
// und bleibt dann auf einer hoeheren Reisegeschwindigkeit - dort laeuft der
// Motor deutlich ruhiger. Zusaetzlich verhindert sie Schrittverluste beim Start.
//
// Alle Raten sind in (Mikro-)Schritten pro Sekunde, Zeiten in Mikrosekunden.

#include <stdint.h>

#define MOTION_RAMP_MAX      2048     // max. Rampenlaenge in Schritten (Tabellengroesse)
#define MOTION_START_SPS     100      // Startgeschwindigkeit der Rampe in Vollschritten/s
#define MOTION_MAX_STEP_RATE 10000    // hoechste erlaubte Schrittfrequenz (begrenzt die Interrupt-Last)

typedef struct {
    uint16_t period_us[MOTION_RAMP_MAX]; // Dauer je Schritt, vom langsamsten zum schnellsten
    uint32_t len;                        // belegte Eintraege (>= 1); der letzte = Reisegeschwindigkeit
} motion_ramp_t;

// Baut die Beschleunigungsrampe von start_rate auf cruise_rate, die in etwa
// ramp_ms dauert. cruise_rate <= start_rate oder ramp_ms == 0 ergibt keine Rampe
// (len == 1, sofort Reisegeschwindigkeit). Wird die Rampe zu lang fuer die
// Tabelle, wird sie auf MOTION_RAMP_MAX Schritte gekuerzt (steiler).
void motion_build_ramp(motion_ramp_t *ramp, uint32_t start_rate, uint32_t cruise_rate, uint32_t ramp_ms);

// Schrittdauer (Mikrosekunden) fuer Schritt Nr. `step` (0-basiert). Ab Schritt
// `decel_from` wird die Rampe rueckwaerts durchlaufen (Abbremsen); UINT32_MAX
// bedeutet: nicht abbremsen. Ueberlappen sich Anfahren und Abbremsen, gilt der
// jeweils langsamere Wert. Als inline-Funktion, damit sie im Interrupt ohne
// Funktionsaufruf laeuft.
static inline __attribute__((always_inline))
uint32_t motion_period_us(const motion_ramp_t *ramp, uint32_t step, uint32_t decel_from)
{
    uint32_t last   = ramp->len - 1;
    uint32_t period = ramp->period_us[step < last ? step : last];

    if (step >= decel_from) {
        uint32_t k   = step - decel_from;       // Schritte seit Bremsbeginn
        uint32_t idx = k < last ? last - k : 0; // rueckwaerts durch die Rampe
        uint32_t p   = ramp->period_us[idx];
        if (p > period) {
            period = p;
        }
    }
    return period;
}

// Ab welchem Schritt bei bekannter Strecke (`travel_steps`) abgebremst werden
// soll, damit die Klappe langsam am Endschalter ankommt. Die letzten ca. 3 % der
// Strecke werden mit Startgeschwindigkeit gefahren. UINT32_MAX, wenn die Strecke
// fuer Anfahren + Abbremsen zu kurz ist oder keine Rampe existiert (ramp_len < 2).
uint32_t motion_decel_start(uint32_t travel_steps, uint32_t ramp_len);
