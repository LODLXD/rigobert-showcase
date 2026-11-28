#pragma once

// Persistenz in NVS (nur auf dem ESP32 nutzbar): Einstellungen, Betriebsmodus,
// Zaehler und gelernte Strecke. Alles ueberlebt Neustart und Stromausfall.

#include "esp_err.h"
#include "control_logic.h"
#include "settings.h"

// Laedt Einstellungen und zuletzt aktiven Modus. Fehlende oder ungueltige Werte
// werden durch Standardwerte ersetzt; aeltere Speicherformate (Firmware bis
// 1.6.0) werden einmalig umgerechnet und im neuen Format gespeichert.
void settings_store_load(settings_t *out, op_mode_t *mode, fault_reason_t *fault);

// Speichert alle Einstellungen (jedes Feld als eigener NVS-Key).
esp_err_t settings_store_save(const settings_t *s);

// Betriebsmodus und Fehlergrund (FAULT_NONE ausser im Fehler-Modus).
esp_err_t settings_store_save_mode(op_mode_t mode, fault_reason_t fault);

// Gelernte Strecke zwischen den Endschaltern in Vollschritten (0 = unbekannt).
uint32_t  settings_store_load_travel(void);
esp_err_t settings_store_save_travel(uint32_t full_steps);

// Betriebszaehler
typedef struct {
    uint64_t steps;   // insgesamt ausgegebene Vollschritte
    uint32_t opens;   // erfolgreich geoeffnet (Endschalter erreicht)
    uint32_t closes;  // erfolgreich geschlossen
} counters_t;

void      settings_store_load_counters(counters_t *c);
esp_err_t settings_store_save_counters(const counters_t *c);
