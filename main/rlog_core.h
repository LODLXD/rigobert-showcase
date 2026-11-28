#pragma once

// Rollierendes Protokoll ("Rolling Log") im Flash: Ringpuffer aus Eintraegen
// fester Groesse in einer eigenen Partition. Reine Logik mit austauschbarem
// Flash-Zugriff, damit sie am Rechner getestet werden kann (siehe
// test/test_rlog.c, dort mit einem simulierten NOR-Flash).
//
// Robust gegen Stromausfall: Jeder Eintrag traegt Kennung, Laufnummer und
// Pruefsumme. Halb geschriebene oder beschaedigte Eintraege werden beim Lesen
// ignoriert. Geloescht wird immer der aelteste Sektor am Stueck.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RLOG_REC_SIZE 32
#define RLOG_MAGIC    0x52A7

typedef struct {
    uint16_t magic;
    uint16_t crc;        // CRC-16/CCITT ueber alle Bytes ab `seq`
    uint32_t seq;        // fortlaufende Nummer, 1, 2, 3, ...
    uint32_t epoch_s;    // Datum/Uhrzeit (Unix-Zeit), 0 = Uhr noch nicht gestellt
    uint32_t uptime_ms;  // Millisekunden seit dem Einschalten
    uint16_t epoch_ms;   // Millisekunden-Anteil zu epoch_s
    uint8_t  event;      // Ereignis (siehe rlog.h)
    uint8_t  arg;
    int32_t  value;
    int32_t  value2;
    uint32_t reserved;
} rlog_rec_t;

_Static_assert(sizeof(rlog_rec_t) == RLOG_REC_SIZE, "rlog_rec_t muss 32 Byte gross sein");

// Flash-Zugriff (Rueckgabe 0 = ok). Schreiben kann wie bei NOR-Flash nur Bits
// von 1 auf 0 setzen; Loeschen setzt einen Sektor auf 0xFF.
typedef struct {
    void    *ctx;
    uint32_t size;         // Groesse des Bereichs in Byte (Vielfaches von sector_size)
    uint32_t sector_size;  // z. B. 4096
    int (*read)(void *ctx, uint32_t offset, void *buf, uint32_t len);
    int (*write)(void *ctx, uint32_t offset, const void *buf, uint32_t len);
    int (*erase)(void *ctx, uint32_t offset, uint32_t len);
} rlog_flash_t;

typedef struct {
    rlog_flash_t flash;
    uint32_t     slots;          // Anzahl Eintraege im Bereich
    uint32_t     slots_per_sector;
    uint32_t     next_slot;      // hier wird als Naechstes geschrieben
    uint32_t     last_seq;       // hoechste gueltige Laufnummer (0 = leer)
} rlog_ring_t;

// Durchsucht den Bereich und findet die Schreibposition. 0 = ok.
int rlog_ring_open(rlog_ring_t *r, const rlog_flash_t *flash);

// Schreibt einen Eintrag (Laufnummer muss gesetzt sein; magic/crc werden hier
// berechnet). Loescht bei Bedarf den aeltesten Sektor. 0 = ok.
int rlog_ring_append(rlog_ring_t *r, rlog_rec_t *rec);

// Liest die neuesten gueltigen Eintraege, neuester zuerst. Rueckgabe: Anzahl.
size_t rlog_ring_read_latest(const rlog_ring_t *r, rlog_rec_t *out, size_t max);

// Pruefsumme und Gueltigkeit (fuer Tests und zum Lesen)
uint16_t rlog_crc(const rlog_rec_t *rec);
bool     rlog_rec_valid(const rlog_rec_t *rec);
