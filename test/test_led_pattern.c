// Prueft die Blinkmuster der System-LED (GPIO 5).

#include <stdio.h>
#include "led_pattern.h"

static int failures = 0;

#define CHECK(cond, ...) do { if (!(cond)) { printf("FEHLER: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

// Zaehlt Einschaltvorgaenge in [from, to) bei 1-ms-Abtastung
static int rising_edges(led_pattern_t p, uint32_t from, uint32_t to)
{
    int n = 0;
    bool prev = led_pattern_level(p, from);
    for (uint32_t t = from + 1; t < to; t++) {
        bool cur = led_pattern_level(p, t);
        if (cur && !prev) n++;
        prev = cur;
    }
    return n;
}

static uint32_t on_time(led_pattern_t p, uint32_t from, uint32_t to)
{
    uint32_t n = 0;
    for (uint32_t t = from; t < to; t++) n += led_pattern_level(p, t);
    return n;
}

int main(void)
{
    CHECK(led_pattern_for_mode(MODE_AUTO) == LED_PATTERN_ON, "Automatik = dauerhaft an");
    CHECK(led_pattern_for_mode(MODE_MANUAL) == LED_PATTERN_FLASH, "Handbetrieb = kurz aufblitzen");
    CHECK(led_pattern_for_mode(MODE_FAULT) == LED_PATTERN_BLINK, "Fehler = langsam blinken");

    CHECK(on_time(LED_PATTERN_ON, 0, 5000) == 5000, "Automatik: immer an");

    // Handbetrieb: 100 ms an, 1500 ms aus
    CHECK(on_time(LED_PATTERN_FLASH, 0, 1600) == 100, "Handbetrieb: 100 ms an je 1,6 s (%u)", (unsigned)on_time(LED_PATTERN_FLASH, 0, 1600));
    CHECK(led_pattern_level(LED_PATTERN_FLASH, 0) && led_pattern_level(LED_PATTERN_FLASH, 99) &&
          !led_pattern_level(LED_PATTERN_FLASH, 100) && !led_pattern_level(LED_PATTERN_FLASH, 1599) &&
          led_pattern_level(LED_PATTERN_FLASH, 1600), "Handbetrieb: an 0-99 ms, aus 100-1599 ms, dann wieder an");
    CHECK(rising_edges(LED_PATTERN_FLASH, 0, 16000) == 9, "Handbetrieb: ein Aufblitzen je 1,6 s (%d in 16 s)", rising_edges(LED_PATTERN_FLASH, 0, 16000));

    // Fehler: 500 ms an, 500 ms aus
    CHECK(on_time(LED_PATTERN_BLINK, 0, 10000) == 5000, "Fehler: halb an, halb aus");
    CHECK(led_pattern_level(LED_PATTERN_BLINK, 0) && led_pattern_level(LED_PATTERN_BLINK, 499) &&
          !led_pattern_level(LED_PATTERN_BLINK, 500) && !led_pattern_level(LED_PATTERN_BLINK, 999) &&
          led_pattern_level(LED_PATTERN_BLINK, 1000), "Fehler: 500 ms an, 500 ms aus");
    CHECK(rising_edges(LED_PATTERN_BLINK, 0, 10000) == 9, "Fehler: ein Impuls je Sekunde (%d in 10 s)", rising_edges(LED_PATTERN_BLINK, 0, 10000));

    CHECK(on_time(LED_PATTERN_BLINK, 0xFFFFFF00u, 0xFFFFFFFFu) > 0, "laeuft auch am Zaehler-Ueberlauf");

    if (failures == 0) {
        printf("test_led_pattern: OK\n");
        return 0;
    }
    printf("test_led_pattern: %d Fehler\n", failures);
    return 1;
}
