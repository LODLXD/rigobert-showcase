#pragma once

// Blinkmuster der System-LED (die einzige LED der Klappe, GPIO 5). Reine Logik
// ohne ESP-Abhaengigkeiten (siehe test/test_led_pattern.c): Aus Modus und
// Zeitpunkt folgt der Pegel. Dadurch reagiert die LED sofort auf einen
// Moduswechsel und haelt ihren Rhythmus, egal wie oft der LED-Task laeuft.
//
//   Automatik:   dauerhaft an
//   Handbetrieb: kurz aufblitzen (100 ms an, 1500 ms aus)
//   Fehler:      langsam blinken (500 ms an, 500 ms aus)

#include <stdbool.h>
#include <stdint.h>
#include "control_logic.h"

#define LED_FLASH_ON_MS   100    // Handbetrieb: kurz an ...
#define LED_FLASH_OFF_MS  1500   // ... dann lange aus
#define LED_BLINK_HALF_MS 500    // Fehler: 500 ms an, 500 ms aus

typedef enum {
    LED_PATTERN_ON = 0,    // Automatik
    LED_PATTERN_FLASH,     // Handbetrieb
    LED_PATTERN_BLINK,     // Fehler
} led_pattern_t;

led_pattern_t led_pattern_for_mode(op_mode_t mode);

// Pegel (true = an) des Musters zum Zeitpunkt t_ms (beliebiger Zeitgeber)
bool led_pattern_level(led_pattern_t pattern, uint32_t t_ms);

// Name fuer die Schnittstelle: "on", "flash", "blink"
const char *led_pattern_name(led_pattern_t pattern);
