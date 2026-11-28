#pragma once

// System-LED: die einzige LED der Klappe (GPIO 5), zeigt den Betriebsmodus.
//
// Eigener FreeRTOS-Task mit festem 20-ms-Takt, entkoppelt vom Rest der
// Firmware: Der Pegel wird bei jedem Takt aus Modus und Uhrzeit berechnet
// (led_pattern.c). Den Modus holt sich der Task ohne zu blockieren (try-lock);
// ist gerade kein Zugriff moeglich, gilt der zuletzt bekannte. So laeuft das
// Muster auch waehrend einer Motorfahrt, eines Timeouts, eines Flash-Zugriffs
// oder des WLAN-Aufbaus im Takt weiter.

#include <stdbool.h>
#include "control_logic.h"
#include "led_pattern.h"

// Liefert den aktuellen Modus, OHNE zu blockieren. false = gerade nicht
// verfuegbar (dann behaelt die LED das bisherige Muster).
typedef bool (*status_led_getter_t)(op_mode_t *mode);

// Startet den LED-Task. Der Pin muss bereits als Ausgang eingerichtet sein.
void status_led_start(int gpio, status_led_getter_t getter);

// Aktuelles Muster und Pegel (fuer /status und Tests)
led_pattern_t status_led_pattern(void);
bool          status_led_is_on(void);
