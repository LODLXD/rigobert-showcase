#include "debounce.h"

void debounce_init(debounce_t *d, bool raw, uint32_t now_ms)
{
    d->stable          = raw;
    d->candidate       = raw;
    d->candidate_since = now_ms;
}

debounce_edge_t debounce_update(debounce_t *d, bool raw, uint32_t now_ms, uint32_t window_ms)
{
    debounce_edge_t edge = { .changed = false, .state = d->stable, .since_ms = 0 };

    if (raw != d->candidate) {
        d->candidate       = raw;
        d->candidate_since = now_ms;
    }

    // Differenz statt Vergleich der Absolutwerte: bleibt beim Ueberlauf korrekt.
    if (d->candidate != d->stable && (uint32_t)(now_ms - d->candidate_since) >= window_ms) {
        d->stable      = d->candidate;
        edge.changed   = true;
        edge.state     = d->stable;
        edge.since_ms  = d->candidate_since;
    }
    return edge;
}
