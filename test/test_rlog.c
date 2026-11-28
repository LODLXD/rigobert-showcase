// Prueft den Log-Ringpuffer mit einem simulierten NOR-Flash (Schreiben kann nur
// Bits loeschen, Loeschen setzt einen Sektor auf 0xFF) - inklusive Ueberlauf,
// Neustart und Stromausfall mitten im Schreiben.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rlog_core.h"

static int failures = 0;

#define CHECK(cond, ...) do { if (!(cond)) { printf("FEHLER: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

#define SECTOR  4096
#define SECTORS 16
#define SIZE    (SECTOR * SECTORS)

typedef struct {
    uint8_t mem[SIZE];
    int     erases;
    int     fail_write_after; // simuliert Stromausfall: nach so vielen Bytes abbrechen (-1 = aus)
} sim_flash_t;

static int sim_read(void *ctx, uint32_t off, void *buf, uint32_t len)
{
    sim_flash_t *f = ctx;
    if (off + len > SIZE) return -1;
    memcpy(buf, f->mem + off, len);
    return 0;
}

static int sim_write(void *ctx, uint32_t off, const void *buf, uint32_t len)
{
    sim_flash_t *f = ctx;
    if (off + len > SIZE) return -1;
    const uint8_t *b = buf;
    for (uint32_t i = 0; i < len; i++) {
        if (f->fail_write_after == 0) return -1;
        if (f->fail_write_after > 0) f->fail_write_after--;
        f->mem[off + i] &= b[i];   // NOR: nur 1 -> 0
    }
    return 0;
}

static int sim_erase(void *ctx, uint32_t off, uint32_t len)
{
    sim_flash_t *f = ctx;
    if (off % SECTOR || len % SECTOR || off + len > SIZE) return -1;
    memset(f->mem + off, 0xFF, len);
    f->erases++;
    return 0;
}

static sim_flash_t *new_flash(uint8_t fill)
{
    sim_flash_t *f = calloc(1, sizeof(*f));
    memset(f->mem, fill, SIZE);
    f->fail_write_after = -1;
    return f;
}

static rlog_flash_t desc(sim_flash_t *f)
{
    rlog_flash_t d = { f, SIZE, SECTOR, sim_read, sim_write, sim_erase };
    return d;
}

static void append_n(rlog_ring_t *r, uint32_t first_seq, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        rlog_rec_t rec = { 0 };
        rec.seq = first_seq + i;
        rec.event = 3;
        rec.value = (int32_t)(first_seq + i) * 10;
        rec.uptime_ms = 1000 + first_seq + i;
        if (rlog_ring_append(r, &rec) != 0) {
            CHECK(0, "Schreiben von Eintrag %u fehlgeschlagen", (unsigned)(first_seq + i));
            return;
        }
    }
}

static rlog_rec_t out[4096];

static void test_empty_and_basic(void)
{
    sim_flash_t *f = new_flash(0xFF);
    rlog_flash_t d = desc(f);
    rlog_ring_t r;
    CHECK(rlog_ring_open(&r, &d) == 0 && r.last_seq == 0, "leerer Speicher: nichts gefunden");
    append_n(&r, 1, 10);
    size_t n = rlog_ring_read_latest(&r, out, 500);
    CHECK(n == 10 && out[0].seq == 10 && out[9].seq == 1, "10 Eintraege, neuester zuerst");
    CHECK(out[0].value == 100, "Inhalt bleibt erhalten");
    free(f);
}

static void test_wrap_keeps_at_least_500(void)
{
    sim_flash_t *f = new_flash(0xFF);
    rlog_flash_t d = desc(f);
    rlog_ring_t r;
    rlog_ring_open(&r, &d);
    uint32_t total = (SIZE / RLOG_REC_SIZE) * 3 + 77;  // dreimal ringsherum
    append_n(&r, 1, total);
    size_t n = rlog_ring_read_latest(&r, out, 500);
    CHECK(n == 500, "nach mehrfachem Ueberlauf stehen 500 Eintraege bereit, sind %zu", n);
    int ok = 1;
    for (size_t i = 0; i < n; i++) {
        if (out[i].seq != total - i) ok = 0;
    }
    CHECK(ok, "lueckenlos und absteigend");
    CHECK(f->erases < (int)(total / (SECTOR / RLOG_REC_SIZE)) + 2, "je Sektorfuellung nur ein Loeschvorgang (%d)", f->erases);
    free(f);
}

static void test_reopen_continues(void)
{
    sim_flash_t *f = new_flash(0xFF);
    rlog_flash_t d = desc(f);
    rlog_ring_t r;
    rlog_ring_open(&r, &d);
    append_n(&r, 1, 300);

    rlog_ring_t r2;  // "Neustart"
    CHECK(rlog_ring_open(&r2, &d) == 0 && r2.last_seq == 300, "nach Neustart letzte Nummer gefunden (%u)", (unsigned)r2.last_seq);
    append_n(&r2, 301, 300);
    size_t n = rlog_ring_read_latest(&r2, out, 500);
    CHECK(n == 500 && out[0].seq == 600 && out[499].seq == 101, "Fortsetzung nach Neustart lueckenlos");
    free(f);
}

static void test_power_loss_mid_write(void)
{
    sim_flash_t *f = new_flash(0xFF);
    rlog_flash_t d = desc(f);
    rlog_ring_t r;
    rlog_ring_open(&r, &d);
    append_n(&r, 1, 50);

    // Stromausfall nach 11 von 32 Bytes
    f->fail_write_after = 11;
    rlog_rec_t rec = { .seq = 51, .event = 3 };
    CHECK(rlog_ring_append(&r, &rec) != 0, "simulierter Abbruch wird gemeldet");
    f->fail_write_after = -1;

    rlog_ring_t r2;
    rlog_ring_open(&r2, &d);
    CHECK(r2.last_seq == 50, "halber Eintrag wird ignoriert, letzte gueltige Nummer 50 (%u)", (unsigned)r2.last_seq);
    append_n(&r2, 51, 20);
    size_t n = rlog_ring_read_latest(&r2, out, 500);
    CHECK(n == 70 && out[0].seq == 70 && out[69].seq == 1, "danach geht es sauber weiter (%zu Eintraege)", n);
    free(f);
}

static void test_garbage_partition(void)
{
    // Bereich enthaelt Muell (z. B. Reste einer frueheren, groesseren Firmware)
    sim_flash_t *f = new_flash(0x00);
    for (int i = 0; i < SIZE; i++) f->mem[i] = (uint8_t)(i * 37 + 11);
    rlog_flash_t d = desc(f);
    rlog_ring_t r;
    CHECK(rlog_ring_open(&r, &d) == 0 && r.last_seq == 0, "Muell wird nicht als Eintrag erkannt");
    append_n(&r, 1, 200);
    size_t n = rlog_ring_read_latest(&r, out, 500);
    CHECK(n == 200 && out[0].seq == 200, "Schreiben in vorher vermuellten Bereich klappt");
    free(f);
}

static void test_corrupted_record_skipped(void)
{
    sim_flash_t *f = new_flash(0xFF);
    rlog_flash_t d = desc(f);
    rlog_ring_t r;
    rlog_ring_open(&r, &d);
    append_n(&r, 1, 10);
    f->mem[5 * RLOG_REC_SIZE + 20] ^= 0x01;   // ein Bit in Eintrag 6 kippt
    size_t n = rlog_ring_read_latest(&r, out, 500);
    CHECK(n == 9, "beschaedigter Eintrag wird ausgelassen (%zu)", n);
    free(f);
}

int main(void)
{
    test_empty_and_basic();
    test_wrap_keeps_at_least_500();
    test_reopen_continues();
    test_power_loss_mid_write();
    test_garbage_partition();
    test_corrupted_record_skipped();

    if (failures == 0) {
        printf("test_rlog: OK\n");
        return 0;
    }
    printf("test_rlog: %d Fehler\n", failures);
    return 1;
}
