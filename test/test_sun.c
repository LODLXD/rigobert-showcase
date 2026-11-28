// Prueft die Sonnenauf-/untergangs-Berechnung gegen Referenzwerte, die mit der
// unabhaengigen NOAA-Solarrechnung fuer Stuttgart (48.7758 N, 9.1829 E)
// ermittelt wurden. Erlaubte Abweichung: 90 Sekunden.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "sun.h"

#define LAT 48.7758
#define LON 9.1829
#define TOLERANCE_S 90

static int failures = 0;

#define CHECK(cond, ...) do { if (!(cond)) { printf("FEHLER: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static time_t day_start_utc(int y, int m, int d)
{
    struct tm t = { .tm_year = y - 1900, .tm_mon = m - 1, .tm_mday = d };
    return timegm(&t);
}

#define hms(h, m, s) ((h) * 3600 + (m) * 60 + (s))

typedef struct {
    int y, m, d;
    int sunrise_utc_s;  // Sekunden seit 00:00 UTC (NOAA)
    int sunset_utc_s;
} ref_t;

static const ref_t REFS[] = {
    { 2026,  1,  1, hms(7,16,23), hms(15,37,27) },
    { 2026,  3, 20, hms(5,26,25), hms(17,35,55) },
    { 2026,  3, 29, hms(5, 7,32), hms(17,49,25) },  // Tag der Sommerzeit-Umstellung
    { 2026,  6, 21, hms(3,20, 0), hms(19,30,10) },
    { 2026,  9, 20, hms(5, 6,48), hms(17,25,45) },
    { 2026, 10, 25, hms(5,58,43), hms(16,15,10) },  // Tag der Winterzeit-Umstellung
    { 2026, 12, 21, hms(7,13,34), hms(15,29, 5) },
    { 2028,  2, 29, hms(6, 6,18), hms(17, 5,51) },  // Schalttag
    { 2028, 12, 31, hms(7,16,22), hms(15,36,45) },
};

int main(void)
{
    for (unsigned i = 0; i < sizeof(REFS) / sizeof(REFS[0]); i++) {
        const ref_t *r = &REFS[i];
        time_t rise, set;
        bool ok = sun_compute_events(r->y, r->m, r->d, LAT, LON, 0, 0, &rise, &set);
        CHECK(ok, "%04d-%02d-%02d: keine Sonnenzeiten berechnet", r->y, r->m, r->d);
        if (!ok) continue;

        time_t base = day_start_utc(r->y, r->m, r->d);
        long d_rise = (long)(rise - base) - r->sunrise_utc_s;
        long d_set  = (long)(set - base) - r->sunset_utc_s;
        CHECK(labs(d_rise) <= TOLERANCE_S, "%04d-%02d-%02d Sonnenaufgang weicht um %ld s ab", r->y, r->m, r->d, d_rise);
        CHECK(labs(d_set) <= TOLERANCE_S, "%04d-%02d-%02d Sonnenuntergang weicht um %ld s ab", r->y, r->m, r->d, d_set);
    }

    // Versatz wird in Minuten auf die jeweilige Zeit aufgeschlagen (auch negativ).
    time_t r0, s0, r1, s1;
    CHECK(sun_compute_events(2026, 9, 20, LAT, LON, 0, 0, &r0, &s0), "Basisberechnung");
    CHECK(sun_compute_events(2026, 9, 20, LAT, LON, 30, -45, &r1, &s1), "Berechnung mit Versatz");
    CHECK(r1 - r0 == 30 * 60, "Oeffnen-Versatz +30 Min. ergibt %ld s", (long)(r1 - r0));
    CHECK(s1 - s0 == -45 * 60, "Schliessen-Versatz -45 Min. ergibt %ld s", (long)(s1 - s0));

    // Polarnacht/Mitternachtssonne: keine Sonnenzeiten -> false statt Unsinn.
    time_t pr, ps;
    CHECK(!sun_compute_events(2026, 6, 21, 80.0, 15.0, 0, 0, &pr, &ps), "Mitternachtssonne bei 80 N muss false liefern");
    CHECK(!sun_compute_events(2026, 12, 21, 80.0, 15.0, 0, 0, &pr, &ps), "Polarnacht bei 80 N muss false liefern");

    if (failures == 0) {
        printf("test_sun: OK\n");
        return 0;
    }
    printf("test_sun: %d Fehler\n", failures);
    return 1;
}
