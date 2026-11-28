#include "rlog_core.h"

#include <string.h>

uint16_t rlog_crc(const rlog_rec_t *rec)
{
    // CRC-16/CCITT-FALSE ueber alles ab `seq` (magic und crc selbst nicht).
    const uint8_t *p = (const uint8_t *)rec + 4;
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < RLOG_REC_SIZE - 4; i++) {
        crc ^= (uint16_t)p[i] << 8;
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

bool rlog_rec_valid(const rlog_rec_t *rec)
{
    return rec->magic == RLOG_MAGIC && rec->seq != 0 && rec->seq != 0xFFFFFFFFu && rec->crc == rlog_crc(rec);
}

static bool slot_is_erased(const rlog_ring_t *r, uint32_t slot)
{
    uint8_t buf[RLOG_REC_SIZE];
    if (r->flash.read(r->flash.ctx, slot * RLOG_REC_SIZE, buf, RLOG_REC_SIZE) != 0) {
        return false;
    }
    for (size_t i = 0; i < sizeof(buf); i++) {
        if (buf[i] != 0xFF) {
            return false;
        }
    }
    return true;
}

// Sektorweises Lesen: beim Start wird der ganze Bereich durchsucht - in
// ganzen Sektoren statt Eintrag fuer Eintrag geht das um ein Vielfaches schneller.
#define RLOG_MAX_SECTOR 4096
static uint8_t  s_sector_buf[RLOG_MAX_SECTOR];
static uint32_t s_sector_cached = 0xFFFFFFFFu;
static const void *s_sector_owner;

static bool read_slot(const rlog_ring_t *r, uint32_t slot, rlog_rec_t *rec)
{
    uint32_t sector = slot / r->slots_per_sector;
    if (r->flash.sector_size <= RLOG_MAX_SECTOR) {
        if (s_sector_cached != sector || s_sector_owner != r->flash.ctx) {
            if (r->flash.read(r->flash.ctx, sector * r->flash.sector_size, s_sector_buf, r->flash.sector_size) != 0) {
                s_sector_cached = 0xFFFFFFFFu;
                return false;
            }
            s_sector_cached = sector;
            s_sector_owner  = r->flash.ctx;
        }
        memcpy(rec, s_sector_buf + (slot % r->slots_per_sector) * RLOG_REC_SIZE, RLOG_REC_SIZE);
    } else if (r->flash.read(r->flash.ctx, slot * RLOG_REC_SIZE, rec, RLOG_REC_SIZE) != 0) {
        return false;
    }
    return rlog_rec_valid(rec);
}

// Nach Schreiben/Loeschen ist der Zwischenspeicher veraltet.
static void invalidate_cache(void)
{
    s_sector_cached = 0xFFFFFFFFu;
}

int rlog_ring_open(rlog_ring_t *r, const rlog_flash_t *flash)
{
    if (flash->sector_size < RLOG_REC_SIZE || flash->sector_size % RLOG_REC_SIZE != 0 ||
        flash->size < 2 * flash->sector_size || flash->size % flash->sector_size != 0) {
        return -1;
    }
    r->flash            = *flash;
    r->slots            = flash->size / RLOG_REC_SIZE;
    r->slots_per_sector = flash->sector_size / RLOG_REC_SIZE;
    r->last_seq         = 0;
    r->next_slot        = 0;
    invalidate_cache();

    rlog_rec_t rec;
    for (uint32_t slot = 0; slot < r->slots; slot++) {
        if (read_slot(r, slot, &rec) && rec.seq > r->last_seq) {
            r->last_seq  = rec.seq;
            r->next_slot = (slot + 1) % r->slots;
        }
    }
    return 0;
}

int rlog_ring_append(rlog_ring_t *r, rlog_rec_t *rec)
{
    rec->magic    = RLOG_MAGIC;
    rec->reserved = 0;
    rec->crc      = rlog_crc(rec);

    // Am Sektoranfang wird der (aelteste) Sektor geloescht. Mitten im Sektor muss
    // der Platz frei sein - sonst (z. B. Reste eines Stromausfalls) zum naechsten
    // Sektoranfang springen.
    for (int attempt = 0; attempt < 2; attempt++) {
        uint32_t slot = r->next_slot;
        if (slot % r->slots_per_sector == 0) {
            uint32_t sector_off = slot * RLOG_REC_SIZE;
            invalidate_cache();
            if (r->flash.erase(r->flash.ctx, sector_off, r->flash.sector_size) != 0) {
                return -1;
            }
        } else if (!slot_is_erased(r, slot)) {
            uint32_t next_sector = (slot / r->slots_per_sector + 1) * r->slots_per_sector;
            r->next_slot = next_sector % r->slots;
            continue;
        }

        invalidate_cache();
        if (r->flash.write(r->flash.ctx, slot * RLOG_REC_SIZE, rec, RLOG_REC_SIZE) != 0) {
            return -1;
        }
        r->next_slot = (slot + 1) % r->slots;
        if (rec->seq > r->last_seq) {
            r->last_seq = rec->seq;
        }
        return 0;
    }
    return -1;
}

size_t rlog_ring_read_latest(const rlog_ring_t *r, rlog_rec_t *out, size_t max)
{
    invalidate_cache();
    size_t n = 0;
    uint32_t below = 0xFFFFFFFFu; // naechster Eintrag muss eine kleinere Laufnummer haben
    rlog_rec_t rec;

    for (uint32_t i = 1; i <= r->slots && n < max; i++) {
        uint32_t slot = (r->next_slot + r->slots - i) % r->slots;
        if (!read_slot(r, slot, &rec)) {
            continue;
        }
        if (rec.seq >= below) {
            continue; // veraltet oder doppelt - gehoert nicht in die absteigende Folge
        }
        below = rec.seq;
        out[n++] = rec;
    }
    return n;
}
