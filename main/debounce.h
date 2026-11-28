#pragma once

// Software-Entprellung fuer einen Endschalter. Reine Logik ohne ESP-
// Abhaengigkeiten (siehe test/test_debounce.c).
//
// Ein neuer Zustand gilt erst, wenn der Rohpegel mindestens `window_ms` lang
// stabil anliegt. Kurze Stoerimpulse und Prellen durch Vibrationen werden so
// ignoriert. Als Zeitpunkt des Wechsels wird die ERSTE Rohaenderung gemeldet -
// damit bleiben Zeitmessungen (Log) genau, obwohl die Bestaetigung spaeter kommt.

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool     stable;          // entprellter Zustand (true = Endschalter betaetigt)
    bool     candidate;       // zuletzt gelesener Rohzustand
    uint32_t candidate_since; // seit wann der Rohzustand so anliegt (ms)
} debounce_t;

typedef struct {
    bool     changed;         // entprellter Zustand hat sich gerade geaendert
    bool     state;           // neuer entprellter Zustand
    uint32_t since_ms;        // Zeitpunkt der ersten Rohaenderung
} debounce_edge_t;

// Startzustand: der aktuelle Rohpegel gilt sofort als stabil.
void debounce_init(debounce_t *d, bool raw, uint32_t now_ms);

// Neuen Rohwert einspeisen. Zeiten in Millisekunden (Ueberlauf-sicher).
debounce_edge_t debounce_update(debounce_t *d, bool raw, uint32_t now_ms, uint32_t window_ms);
