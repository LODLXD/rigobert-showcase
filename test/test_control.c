// Prueft Betriebsmodi, Befehlsregeln und Zeitplan-Entscheidung.

#include <stdio.h>
#include <string.h>
#include "control_logic.h"

static int failures = 0;

#define CHECK(cond, ...) do { if (!(cond)) { printf("FEHLER: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static void test_position(void)
{
    bool both;
    CHECK(ctrl_position(true, false, &both) == DOOR_OPEN && !both, "nur oben aktiv = offen");
    CHECK(ctrl_position(false, true, &both) == DOOR_CLOSED && !both, "nur unten aktiv = geschlossen");
    CHECK(ctrl_position(false, false, &both) == DOOR_UNKNOWN && !both, "keiner aktiv = unbekannt");
    CHECK(ctrl_position(true, true, &both) == DOOR_UNKNOWN && both, "beide aktiv = unbekannt + Fehler-Hinweis");
}

static void test_boot_mode(void)
{
    bool fb;
    CHECK(ctrl_boot_mode(MODE_AUTO, DOOR_CLOSED, false, &fb) == MODE_AUTO && !fb, "Automatik + bekannte Position -> Automatik");
    CHECK(ctrl_boot_mode(MODE_AUTO, DOOR_OPEN, false, &fb) == MODE_AUTO && !fb, "Automatik + offen -> Automatik");
    CHECK(ctrl_boot_mode(MODE_AUTO, DOOR_UNKNOWN, false, &fb) == MODE_MANUAL && fb, "Automatik + unbekannte Position -> Manuell (Rueckfall)");
    CHECK(ctrl_boot_mode(MODE_MANUAL, DOOR_CLOSED, false, &fb) == MODE_MANUAL && !fb, "Manuell bleibt Manuell");
    CHECK(ctrl_boot_mode(MODE_MANUAL, DOOR_UNKNOWN, false, &fb) == MODE_MANUAL && !fb, "Manuell + unbekannt -> Manuell, kein Rueckfall-Hinweis");
    CHECK(ctrl_boot_mode(MODE_FAULT, DOOR_CLOSED, false, &fb) == MODE_FAULT, "gespeicherte Stoerung ueberdauert den Neustart");
    CHECK(ctrl_boot_mode(MODE_AUTO, DOOR_UNKNOWN, true, &fb) == MODE_FAULT, "beide Endschalter aktiv -> Stoerung");
}

static void test_commands(void)
{
    // Automatik: Fahrbefehle per Hand gesperrt, der Zeitplan darf fahren
    CHECK(ctrl_check_command(MODE_AUTO, CMD_OPEN, SRC_WEB) == CTRL_REJECT_MODE, "Automatik: Oeffnen per Hand gesperrt");
    CHECK(ctrl_check_command(MODE_AUTO, CMD_CLOSE, SRC_WEB) == CTRL_REJECT_MODE, "Automatik: Schliessen per Hand gesperrt");
    CHECK(ctrl_check_command(MODE_AUTO, CMD_OPEN, SRC_SCHEDULE) == CTRL_OK, "Automatik: Zeitplan darf oeffnen");
    CHECK(ctrl_check_command(MODE_AUTO, CMD_CLOSE, SRC_SELFCORRECT) == CTRL_OK, "Automatik: Selbstkorrektur darf fahren");
    CHECK(ctrl_check_command(MODE_AUTO, CMD_CLOSE, SRC_RETRY) == CTRL_OK, "Automatik: Wiederholung darf fahren");
    CHECK(ctrl_check_command(MODE_AUTO, CMD_HOME, SRC_WEB) == CTRL_REJECT_MODE, "Automatik: Referenzfahrt gesperrt");
    CHECK(ctrl_check_command(MODE_AUTO, CMD_STOP, SRC_WEB) == CTRL_OK, "Automatik: STOP erlaubt");
    // Handbetrieb: nur Befehle per Hand, kein Zeitplan
    CHECK(ctrl_check_command(MODE_MANUAL, CMD_CLOSE, SRC_WEB) == CTRL_OK, "Handbetrieb: Schliessen erlaubt");
    CHECK(ctrl_check_command(MODE_MANUAL, CMD_OPEN, SRC_WEB) == CTRL_OK, "Handbetrieb: Oeffnen erlaubt");
    CHECK(ctrl_check_command(MODE_MANUAL, CMD_HOME, SRC_WEB) == CTRL_OK, "Handbetrieb: Referenzfahrt erlaubt");
    CHECK(ctrl_check_command(MODE_MANUAL, CMD_OPEN, SRC_SCHEDULE) == CTRL_REJECT_MODE, "Handbetrieb: Zeitplan faehrt nicht");
    CHECK(ctrl_check_command(MODE_MANUAL, CMD_CLOSE, SRC_RETRY) == CTRL_REJECT_MODE, "Handbetrieb: keine Wiederholung");
    // Fehler: alles gesperrt ausser STOP und Quittieren
    CHECK(ctrl_check_command(MODE_FAULT, CMD_OPEN, SRC_WEB) == CTRL_REJECT_FAULT, "Fehler: Oeffnen gesperrt");
    CHECK(ctrl_check_command(MODE_FAULT, CMD_CLOSE, SRC_SCHEDULE) == CTRL_REJECT_FAULT, "Fehler: auch der Zeitplan gesperrt");
    CHECK(ctrl_check_command(MODE_FAULT, CMD_HOME, SRC_WEB) == CTRL_REJECT_FAULT, "Fehler: Referenzfahrt gesperrt");
    CHECK(ctrl_check_command(MODE_FAULT, CMD_STOP, SRC_WEB) == CTRL_OK, "Fehler: STOP erlaubt");
    CHECK(ctrl_check_command(MODE_FAULT, CMD_ACK, SRC_WEB) == CTRL_OK, "Fehler: Quittieren erlaubt");
    CHECK(ctrl_check_command(MODE_AUTO, CMD_NONE, SRC_WEB) == CTRL_REJECT_MODE, "leerer Befehl abgelehnt");
}

static void test_stop_and_codes(void)
{
    CHECK(ctrl_mode_after_stop(MODE_AUTO) == MODE_MANUAL, "STOP in Automatik -> Handbetrieb");
    CHECK(ctrl_mode_after_stop(MODE_MANUAL) == MODE_MANUAL, "STOP im Handbetrieb bleibt Handbetrieb");
    CHECK(ctrl_mode_after_stop(MODE_FAULT) == MODE_FAULT, "STOP hebt einen Fehler nicht auf");
    CHECK(strcmp(ctrl_fault_code(FAULT_BREAKAWAY), "E1") == 0, "Blockade an Startposition = E1");
    CHECK(strcmp(ctrl_fault_code(FAULT_TIMEOUT), "E2") == 0, "Ziel nicht erreicht = E2");
    CHECK(strcmp(ctrl_fault_code(FAULT_ENDSTOPS_BOTH), "E3") == 0, "beide Endschalter = E3");
    CHECK(strcmp(ctrl_fault_code(FAULT_DRIVER), "E4") == 0, "Treiber = E4");
    CHECK(ctrl_fault_code(FAULT_NONE) == NULL, "kein Fehler = kein Code");
}

static void test_mode_change(void)
{
    CHECK(ctrl_check_mode_change(MODE_MANUAL, MODE_AUTO, DOOR_CLOSED, false) == CTRL_OK, "Manuell -> Automatik mit bekannter Position");
    CHECK(ctrl_check_mode_change(MODE_MANUAL, MODE_AUTO, DOOR_UNKNOWN, false) == CTRL_REJECT_POSITION, "Automatik ohne bekannte Position gesperrt");
    CHECK(ctrl_check_mode_change(MODE_MANUAL, MODE_AUTO, DOOR_CLOSED, true) == CTRL_REJECT_MOVING, "Automatik waehrend der Fahrt gesperrt");
    CHECK(ctrl_check_mode_change(MODE_AUTO, MODE_MANUAL, DOOR_UNKNOWN, true) == CTRL_OK, "nach Manuell geht immer");
    CHECK(ctrl_check_mode_change(MODE_FAULT, MODE_MANUAL, DOOR_CLOSED, false) == CTRL_REJECT_FAULT, "aus der Stoerung nur per Quittieren");
    CHECK(ctrl_check_mode_change(MODE_FAULT, MODE_AUTO, DOOR_CLOSED, false) == CTRL_REJECT_FAULT, "aus der Stoerung nicht direkt in Automatik");
    CHECK(ctrl_check_mode_change(MODE_MANUAL, MODE_FAULT, DOOR_CLOSED, false) == CTRL_REJECT_MODE, "Stoerung kann man nicht waehlen");
}

static void test_retry(void)
{
    CHECK(ctrl_retry_after_timeout(MODE_AUTO, SRC_SCHEDULE, 0), "Zeitplan-Fahrt: erster Fehler -> neuer Versuch");
    CHECK(ctrl_retry_after_timeout(MODE_AUTO, SRC_RETRY, CTRL_RETRY_MAX - 1), "letzter erlaubter Versuch");
    CHECK(!ctrl_retry_after_timeout(MODE_AUTO, SRC_RETRY, CTRL_RETRY_MAX), "danach Fehler-Modus");
    CHECK(ctrl_retry_after_timeout(MODE_AUTO, SRC_SELFCORRECT, 0), "Selbstkorrektur wird auch wiederholt");
    CHECK(!ctrl_retry_after_timeout(MODE_AUTO, SRC_WEB, 0), "manueller Befehl -> sofort Fehler-Modus");
    CHECK(!ctrl_retry_after_timeout(MODE_MANUAL, SRC_SCHEDULE, 0), "im Manuell-Modus keine Wiederholung");
}

#define OPEN_AT  1000
#define CLOSE_AT 5000

static void test_target(void)
{
    CHECK(sched_target(500, OPEN_AT, CLOSE_AT) == DOOR_CLOSED, "vor Sonnenaufgang: zu");
    CHECK(sched_target(1000, OPEN_AT, CLOSE_AT) == DOOR_OPEN, "ab Sonnenaufgang: offen");
    CHECK(sched_target(4999, OPEN_AT, CLOSE_AT) == DOOR_OPEN, "kurz vor Sonnenuntergang: offen");
    CHECK(sched_target(5000, OPEN_AT, CLOSE_AT) == DOOR_CLOSED, "ab Sonnenuntergang: zu");
    CHECK(sched_target(3000, 5000, 5000) == DOOR_CLOSED, "Schliessen nicht nach Oeffnen: bleibt zu");
    CHECK(sched_target(3000, 6000, 2000) == DOOR_CLOSED, "vertauschte Zeiten: bleibt zu");
}

static door_pos_t step(sched_tracker_t *t, long now, door_pos_t ist)
{
    return sched_tracker_step(t, sched_target((time_t)now, OPEN_AT, CLOSE_AT), ist);
}

static void test_selfcorrection(void)
{
    sched_tracker_t t = { DOOR_UNKNOWN };
    CHECK(step(&t, 100, DOOR_OPEN) == DOOR_CLOSED, "Neustart nachts VOR Sonnenaufgang, Klappe offen -> schliessen");
    t.last_target = DOOR_UNKNOWN;
    CHECK(step(&t, 9000, DOOR_OPEN) == DOOR_CLOSED, "Neustart nach Sonnenuntergang, Klappe offen -> schliessen");
    t.last_target = DOOR_UNKNOWN;
    CHECK(step(&t, 3000, DOOR_CLOSED) == DOOR_OPEN, "Neustart mittags, Klappe zu -> oeffnen");
    t.last_target = DOOR_UNKNOWN;
    CHECK(step(&t, 3000, DOOR_OPEN) == DOOR_UNKNOWN, "Neustart mittags, Klappe offen -> nichts tun");
    CHECK(step(&t, 3030, DOOR_OPEN) == DOOR_UNKNOWN, "und auch danach nichts");
}

static void test_normal_day(void)
{
    sched_tracker_t t = { DOOR_UNKNOWN };
    CHECK(step(&t, 500, DOOR_CLOSED) == DOOR_UNKNOWN, "nachts zu: nichts tun");
    CHECK(step(&t, 1000, DOOR_CLOSED) == DOOR_OPEN, "Sonnenaufgang: oeffnen");
    CHECK(step(&t, 1030, DOOR_UNKNOWN) == DOOR_UNKNOWN, "waehrend der Fahrt nicht erneut befehlen");
    CHECK(step(&t, 2000, DOOR_OPEN) == DOOR_UNKNOWN, "tagsueber nichts");
    CHECK(step(&t, 5000, DOOR_OPEN) == DOOR_CLOSED, "Sonnenuntergang: schliessen");
    CHECK(step(&t, 5030, DOOR_CLOSED) == DOOR_UNKNOWN, "danach nichts");
}

static void test_selfcheck_after_manual(void)
{
    // Im Handbetrieb mittags geschlossen, dann Automatik an: frischer Tracker
    // (neuer Automatik-Eintritt) -> Klappe muss sofort oeffnen.
    sched_tracker_t t = { DOOR_UNKNOWN };
    CHECK(step(&t, 3000, DOOR_CLOSED) == DOOR_OPEN, "Automatik an, mittags zu -> sofort oeffnen");
    t.last_target = DOOR_UNKNOWN;
    CHECK(step(&t, 9000, DOOR_OPEN) == DOOR_CLOSED, "Automatik an, abends offen -> sofort schliessen");
}

static void test_queue_full_retry(void)
{
    // Der Aufrufer arbeitet auf einer Kopie und uebernimmt sie nur bei Erfolg.
    sched_tracker_t committed = { DOOR_OPEN };
    sched_tracker_t attempt = committed;
    CHECK(step(&attempt, 5100, DOOR_OPEN) == DOOR_CLOSED, "erster Versuch: schliessen");
    attempt = committed;  // Einreihen fehlgeschlagen
    CHECK(step(&attempt, 5130, DOOR_OPEN) == DOOR_CLOSED, "beim naechsten Durchlauf immer noch faellig");
}

int main(void)
{
    test_position();
    test_boot_mode();
    test_commands();
    test_stop_and_codes();
    test_mode_change();
    test_retry();
    test_target();
    test_selfcorrection();
    test_normal_day();
    test_selfcheck_after_manual();
    test_queue_full_retry();

    if (failures == 0) {
        printf("test_control: OK\n");
        return 0;
    }
    printf("test_control: %d Fehler\n", failures);
    return 1;
}
