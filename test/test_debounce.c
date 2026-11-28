// Prueft die Entprellung der Endschalter.

#include <stdio.h>
#include "debounce.h"

static int failures = 0;

#define CHECK(cond, ...) do { if (!(cond)) { printf("FEHLER: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

#define WIN 5

static void test_clean_edge(void)
{
    debounce_t d;
    debounce_init(&d, false, 1000);
    debounce_edge_t e = debounce_update(&d, true, 1001, WIN);
    CHECK(!e.changed && !d.stable, "direkt nach der Rohaenderung noch kein Wechsel");
    e = debounce_update(&d, true, 1005, WIN);
    CHECK(!e.changed, "nach 4 ms noch kein Wechsel");
    e = debounce_update(&d, true, 1006, WIN);
    CHECK(e.changed && e.state && d.stable, "nach 5 ms stabil: Wechsel auf aktiv");
    CHECK(e.since_ms == 1001, "gemeldet wird der Zeitpunkt der ersten Rohaenderung (1001), ist %u", (unsigned)e.since_ms);
    e = debounce_update(&d, true, 1100, WIN);
    CHECK(!e.changed, "gleicher Zustand: kein weiterer Wechsel");
}

static void test_bounce_is_ignored(void)
{
    debounce_t d;
    debounce_init(&d, false, 0);
    // Prellen/Vibration: wechselt jede Millisekunde
    for (uint32_t t = 1; t <= 40; t++) {
        debounce_edge_t e = debounce_update(&d, (t % 2) == 1, t, WIN);
        CHECK(!e.changed, "Prellen bei t=%u darf keinen Wechsel ausloesen", (unsigned)t);
    }
    CHECK(!d.stable, "Zustand bleibt inaktiv");

    // Kurzer Stoerimpuls von 3 ms
    debounce_update(&d, true, 100, WIN);
    debounce_update(&d, true, 102, WIN);
    debounce_edge_t e = debounce_update(&d, false, 103, WIN);
    CHECK(!e.changed && !d.stable, "3-ms-Impuls wird ignoriert");
}

static void test_release_after_bounce(void)
{
    debounce_t d;
    debounce_init(&d, true, 0);
    debounce_update(&d, false, 10, WIN);   // erste Aenderung
    debounce_update(&d, true, 11, WIN);    // prellt zurueck
    debounce_update(&d, false, 12, WIN);   // jetzt endgueltig frei
    debounce_edge_t e = debounce_update(&d, false, 16, WIN);
    CHECK(!e.changed, "erst 4 ms seit der letzten Rohaenderung");
    e = debounce_update(&d, false, 17, WIN);
    CHECK(e.changed && !e.state && e.since_ms == 12, "Wechsel auf frei, Zeitpunkt = letzte Rohaenderung (12), ist %u", (unsigned)e.since_ms);
}

static void test_timer_wraparound(void)
{
    debounce_t d;
    uint32_t t0 = 0xFFFFFFFEu; // kurz vor dem Ueberlauf (nach 49 Tagen)
    debounce_init(&d, false, t0);
    debounce_update(&d, true, t0 + 1, WIN);
    debounce_edge_t e = debounce_update(&d, true, t0 + 1 + WIN, WIN);  // laeuft ueber 0
    CHECK(e.changed && e.state, "Entprellung funktioniert auch ueber den Zaehler-Ueberlauf hinweg");
}

int main(void)
{
    test_clean_edge();
    test_bounce_is_ignored();
    test_release_after_bounce();
    test_timer_wraparound();

    if (failures == 0) {
        printf("test_debounce: OK\n");
        return 0;
    }
    printf("test_debounce: %d Fehler\n", failures);
    return 1;
}
