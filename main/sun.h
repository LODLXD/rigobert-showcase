#pragma once

// Sonnenauf-/untergang. Reine Rechenlogik ohne ESP-Abhaengigkeiten, damit sie
// am Rechner getestet werden kann (siehe test/).

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

// Berechnet Sonnenauf-/untergang (inkl. Versatz in Minuten) fuer das lokale
// Kalenderdatum year/month/day und gibt sie als UTC-Unix-Zeitstempel zurueck.
// Rueckgabe false, wenn die Sonne an diesem Ort/Tag nicht auf- oder untergeht
// (z. B. extreme Breitengrade).
bool sun_compute_events(int year, int month, int day, double lat, double lon,
                        int32_t open_offset_min, int32_t close_offset_min,
                        time_t *out_sunrise, time_t *out_sunset);
