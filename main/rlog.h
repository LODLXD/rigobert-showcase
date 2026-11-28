#pragma once

// Diagnose-Protokoll: die letzten RLOG_KEEP Ereignisse mit Datum, Uhrzeit und
// Millisekunden. Liegt dauerhaft in der Flash-Partition "rlog" (siehe
// partitions.csv, rlog_core.c) und zusaetzlich als Kopie im RAM fuer /log.
//
// Waehrend der Motor faehrt, wird NICHT in den Flash geschrieben: ein
// Flash-Zugriff haelt kurz alle Interrupts an, die nicht im IRAM liegen - auch
// den Schritt-Timer. Das gaebe hoerbare Aussetzer. Die Eintraege werden
// gesammelt und direkt nach der Fahrt geschrieben. Folge: Setzt der ESP32
// waehrend einer Fahrt zurueck (Stromausfall, Watchdog), fehlen die Eintraege
// dieser Fahrt; der Grund des Neustarts steht im naechsten BOOT-Eintrag.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "rlog_core.h"

#define RLOG_KEEP 500

// Ereignisse. Die Zahlen stehen im Flash und werden von der Weboberflaeche
// uebersetzt (script.js, LOG_EVENTS) - nicht umnummerieren.
typedef enum {
    EV_BOOT         = 1,   // arg: Reset-Grund (esp_reset_reason_t), value: Firmware-Hauptversion*100+Neben
    EV_TIME_SYNC    = 2,   // Uhr per NTP gestellt
    EV_CMD          = 3,   // Befehl empfangen. arg: door_cmd_t, value: cmd_source_t
    EV_CMD_REJECTED = 4,   // Befehl abgelehnt. arg: door_cmd_t, value: ctrl_verdict_t
    EV_MODE         = 5,   // Moduswechsel. arg: op_mode_t (0 Handbetrieb, 1 Automatik, 2 Fehler), value: Grund (mode_reason_t in main.c)
    EV_DIR          = 6,   // DIR-Pin gesetzt. arg: Pegel, value: 1 = Richtung oeffnen
    EV_ENABLE       = 7,   // EN-Pin. arg: 1 = Treiber aktiv, 0 = stromlos
    EV_MOTOR_START  = 8,   // arg: 1 = oeffnen, value: Reisegeschwindigkeit, value2: Rampe ms
    EV_MOTOR_STOP   = 9,   // arg: Grund (move_end_t in main.c), value: Vollschritte, value2: Dauer ms
    EV_SW_OPEN      = 10,  // Endschalter oben (offen). arg: 1 = betaetigt, 0 = frei
    EV_SW_CLOSED    = 11,  // Endschalter unten (geschlossen). arg: 1 = betaetigt, 0 = frei
    EV_FAULT        = 12,  // Fehler. arg: fault_reason_t (Fehlercode: ctrl_fault_code)
    EV_FAULT_ACK    = 13,  // Fehler quittiert. arg: fault_reason_t
    EV_RETRY        = 14,  // neuer Versuch geplant. arg: Versuch Nr., value: Sekunden bis dahin, value2: fault_reason_t
    EV_SETTINGS     = 15,  // Einstellungen gespeichert
    EV_LOG_DROPPED  = 16,  // value: Anzahl verworfener Eintraege (Puffer voll)
    EV_NET          = 17,  // arg: 1 = IP erhalten (value = IPv4), 0 = Verbindung verloren
    EV_SELFCHECK    = 18,  // Soll-Ist-Abgleich nach Automatik-Eintritt. arg: Ist (door_pos_t),
                           // value: Soll (0 = unbekannt), value2: 1 Fahrt ausgeloest, 0 steht richtig, 2 wartet auf Uhrzeit
} rlog_event_t;

// Sucht die Partition, laedt die letzten Eintraege und startet den Schreib-Task.
// Ohne Partition (alte Partitionstabelle) laeuft das Log nur im RAM weiter.
void rlog_init(void);

// Eintrag mit dem aktuellen Zeitpunkt
void rlog_add(rlog_event_t ev, uint8_t arg, int32_t value, int32_t value2);

// Eintrag fuer einen frueheren Zeitpunkt (esp_timer_get_time() in Mikrosekunden),
// z. B. die erste Pegelaenderung eines Endschalters vor der Entprellung.
void rlog_add_at(int64_t uptime_us, rlog_event_t ev, uint8_t arg, int32_t value, int32_t value2);

// Motor faehrt (true): keine Flash-Zugriffe. Wartet ggf., bis ein laufender
// Schreibvorgang beendet ist.
void rlog_set_motion(bool moving);

// Kopiert die neuesten Eintraege (neuester zuerst). Rueckgabe: Anzahl.
size_t rlog_copy_latest(rlog_rec_t *out, size_t max);

// true, wenn das Log im Flash gespeichert wird (Partition vorhanden)
bool rlog_is_persistent(void);
