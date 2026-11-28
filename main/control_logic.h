#pragma once

// Betriebsmodi, Regeln fuer Befehle und Zeitplan-Entscheidung. Reine Logik ohne
// ESP-Abhaengigkeiten (siehe test/test_control.c). main.c fuehrt aus, was hier
// entschieden wird.

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

// Position der Klappe, abgeleitet aus den (entprellten) Endschaltern
typedef enum {
    DOOR_UNKNOWN = 0,
    DOOR_OPEN,
    DOOR_CLOSED,
} door_pos_t;

// Betriebsmodus. Die Zahlenwerte werden im NVS gespeichert - nicht aendern.
typedef enum {
    MODE_MANUAL = 0,   // Handbetrieb: nur Befehle aus der Weboberflaeche, Zeitplan ist aus
    MODE_AUTO   = 1,   // Automatik: Zeitplan nach Sonnenauf-/untergang, Fahrbefehle per Hand gesperrt
    MODE_FAULT  = 2,   // Fehler: jede Motorbewegung gesperrt, bis quittiert wird
} op_mode_t;

// Grund eines Fehlers. Werte werden im NVS und im Log gespeichert - nicht aendern.
// Die Fehlercodes fuer Anzeige und Log liefert ctrl_fault_code().
typedef enum {
    FAULT_NONE          = 0,
    FAULT_TIMEOUT       = 1,  // E2: Zielposition nicht in der maximalen Laufzeit erreicht
    FAULT_ENDSTOPS_BOTH = 2,  // E3: beide Endschalter gleichzeitig betaetigt (Verkabelung pruefen)
    FAULT_DRIVER        = 3,  // E4: Schrittgenerator liess sich nicht starten
    FAULT_BREAKAWAY     = 4,  // E1: Blockade an Startposition - Endschalter wurde nicht frei
} fault_reason_t;

#define FAULT_REASON_MAX FAULT_BREAKAWAY

// Befehle. Werte erscheinen im Log - nicht aendern.
typedef enum {
    CMD_NONE  = 0,
    CMD_OPEN  = 1,
    CMD_CLOSE = 2,
    CMD_STOP  = 3,
    CMD_HOME  = 4,   // Referenzfahrt: kontrolliert nach oben bis zum Endschalter "offen"
    CMD_ACK   = 5,   // Fehler quittieren
} door_cmd_t;

// Wer einen Befehl ausgeloest hat. Werte erscheinen im Log - nicht aendern.
typedef enum {
    SRC_WEB         = 0,
    SRC_SCHEDULE    = 1,  // Zeitplan: Sonnenauf-/untergang erreicht
    SRC_SELFCORRECT = 2,  // Selbstkorrektur: Klappe steht nicht in der Soll-Stellung
    SRC_RETRY       = 3,  // erneuter Versuch nach Abbruch durch die Zeitueberwachung
} cmd_source_t;

// Ergebnis einer Pruefung. Werte erscheinen im Log - nicht aendern.
typedef enum {
    CTRL_OK = 0,
    CTRL_REJECT_FAULT    = 1,  // Fehler aktiv, erst quittieren
    CTRL_REJECT_MODE     = 2,  // im aktuellen Modus nicht erlaubt
    CTRL_REJECT_POSITION = 3,  // Position unbekannt (Automatik braucht einen erreichten Endschalter)
    CTRL_REJECT_MOVING   = 4,  // Klappe faehrt gerade
} ctrl_verdict_t;

// Nach einem Abbruch durch die Zeitueberwachung (Losbrech-Zeit oder maximale
// Laufzeit) im Automatik-Modus wird ein Zeitplan-Befehl so oft erneut versucht,
// bevor der Fehler-Modus greift. Grund: eine kurz blockierte Klappe (z. B. ein
// Huhn in der Tuer, leicht angefroren) soll nicht die ganze Nacht offen bleiben.
// Befehle aus dem Handbetrieb fuehren sofort in den Fehler-Modus.
#define CTRL_RETRY_MAX     3
#define CTRL_RETRY_DELAY_S 300

// Position aus den entprellten Endschaltern. *both = beide gleichzeitig aktiv.
door_pos_t ctrl_position(bool open_active, bool closed_active, bool *both);

// Modus nach dem Einschalten:
// - beide Endschalter aktiv          -> FAULT
// - gespeichert FAULT                -> FAULT (ein Fehler ueberdauert einen Neustart)
// - gespeichert AUTO + Position bekannt -> AUTO
// - gespeichert AUTO + Position unbekannt -> MANUAL/Handbetrieb (*fell_back = true):
//   KEINE automatische Referenzfahrt, die Klappe bewegt sich nach dem
//   Einschalten nicht von selbst aus einer unbekannten Stellung.
// - sonst MANUAL
op_mode_t ctrl_boot_mode(op_mode_t stored, door_pos_t pos, bool both_active, bool *fell_back);

// Darf dieser Befehl im aktuellen Modus ausgefuehrt werden?
// - STOP und Quittieren: immer
// - Fehler-Modus: sonst nichts
// - Automatik: Oeffnen/Schliessen nur durch den Zeitplan (Zeitplan, Selbst-
//   korrektur, Wiederholung); Befehle aus der Weboberflaeche sind gesperrt
// - Handbetrieb: Oeffnen/Schliessen/Referenzfahrt nur aus der Weboberflaeche
ctrl_verdict_t ctrl_check_command(op_mode_t mode, door_cmd_t cmd, cmd_source_t src);

// Modus nach einem STOP-Befehl: immer Handbetrieb - ausser ein Fehler steht an,
// der bleibt bestehen, bis er quittiert ist.
op_mode_t ctrl_mode_after_stop(op_mode_t mode);

// Fehlercode fuer Anzeige und Log ("E1".."E4"), NULL bei FAULT_NONE.
const char *ctrl_fault_code(fault_reason_t f);

// Darf von `current` nach `wanted` gewechselt werden (Umschalter in der
// Weboberflaeche)? Automatik nur mit bekannter Position und stehender Klappe;
// aus dem Fehler-Modus nur per Quittieren; FAULT kann man nicht waehlen.
ctrl_verdict_t ctrl_check_mode_change(op_mode_t current, op_mode_t wanted, door_pos_t pos, bool moving);

// Abbruch durch die Zeitueberwachung: erneuter Versuch (true) oder Fehler-Modus (false)?
bool ctrl_retry_after_timeout(op_mode_t mode, cmd_source_t src, int retries_used);

// ---------------------------------------------------------------------------
// Zeitplan
// ---------------------------------------------------------------------------

// Soll-Stellung zum Zeitpunkt `now`: offen zwischen Oeffnen- und Schliessen-
// Zeitpunkt des Tages, sonst geschlossen. Liegt das Schliessen (durch Versaetze)
// nicht nach dem Oeffnen, bleibt die Klappe geschlossen.
door_pos_t sched_target(time_t now, time_t open_at, time_t close_at);

// Merkt sich die zuletzt gesehene Soll-Stellung. DOOR_UNKNOWN = frisch in den
// Automatik-Modus gewechselt (Neustart oder Umschalten) - dann folgt sofort der
// Soll-Ist-Abgleich.
typedef struct {
    door_pos_t last_target;
} sched_tracker_t;

// Liefert die Stellung, in die jetzt gefahren werden soll, oder DOOR_UNKNOWN.
// - Frisch im Automatik-Modus: Selbstkorrektur, falls Ist != Soll.
// - Danach nur bei einem Wechsel der Soll-Stellung (Sonnenauf-/untergang).
// Auf einer Kopie aufrufen und nur uebernehmen, wenn der Befehl eingereiht wurde.
door_pos_t sched_tracker_step(sched_tracker_t *t, door_pos_t target, door_pos_t ist);
