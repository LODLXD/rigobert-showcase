#include "control_logic.h"

door_pos_t ctrl_position(bool open_active, bool closed_active, bool *both)
{
    if (both != NULL) {
        *both = open_active && closed_active;
    }
    if (open_active && closed_active) {
        return DOOR_UNKNOWN;
    }
    if (open_active) {
        return DOOR_OPEN;
    }
    if (closed_active) {
        return DOOR_CLOSED;
    }
    return DOOR_UNKNOWN;
}

op_mode_t ctrl_boot_mode(op_mode_t stored, door_pos_t pos, bool both_active, bool *fell_back)
{
    if (fell_back != NULL) {
        *fell_back = false;
    }
    if (both_active || stored == MODE_FAULT) {
        return MODE_FAULT;
    }
    if (stored == MODE_AUTO) {
        if (pos != DOOR_UNKNOWN) {
            return MODE_AUTO;
        }
        if (fell_back != NULL) {
            *fell_back = true;
        }
    }
    return MODE_MANUAL;
}

ctrl_verdict_t ctrl_check_command(op_mode_t mode, door_cmd_t cmd, cmd_source_t src)
{
    if (cmd == CMD_STOP || cmd == CMD_ACK) {
        return CTRL_OK;
    }
    if (cmd != CMD_OPEN && cmd != CMD_CLOSE && cmd != CMD_HOME) {
        return CTRL_REJECT_MODE;
    }
    if (mode == MODE_FAULT) {
        return CTRL_REJECT_FAULT;
    }

    bool from_schedule = src == SRC_SCHEDULE || src == SRC_SELFCORRECT || src == SRC_RETRY;
    if (mode == MODE_AUTO) {
        // Automatik: nur der Zeitplan faehrt, und nie eine Referenzfahrt
        return (from_schedule && cmd != CMD_HOME) ? CTRL_OK : CTRL_REJECT_MODE;
    }
    // Handbetrieb: nur Befehle aus der Weboberflaeche
    return from_schedule ? CTRL_REJECT_MODE : CTRL_OK;
}

op_mode_t ctrl_mode_after_stop(op_mode_t mode)
{
    return mode == MODE_FAULT ? MODE_FAULT : MODE_MANUAL;
}

const char *ctrl_fault_code(fault_reason_t f)
{
    switch (f) {
    case FAULT_BREAKAWAY:     return "E1";
    case FAULT_TIMEOUT:       return "E2";
    case FAULT_ENDSTOPS_BOTH: return "E3";
    case FAULT_DRIVER:        return "E4";
    default:                  return NULL;
    }
}

ctrl_verdict_t ctrl_check_mode_change(op_mode_t current, op_mode_t wanted, door_pos_t pos, bool moving)
{
    if (wanted != MODE_AUTO && wanted != MODE_MANUAL) {
        return CTRL_REJECT_MODE;
    }
    if (current == MODE_FAULT) {
        return CTRL_REJECT_FAULT;
    }
    if (wanted == MODE_AUTO) {
        if (moving) {
            return CTRL_REJECT_MOVING;
        }
        if (pos == DOOR_UNKNOWN) {
            return CTRL_REJECT_POSITION;
        }
    }
    return CTRL_OK;
}

bool ctrl_retry_after_timeout(op_mode_t mode, cmd_source_t src, int retries_used)
{
    if (mode != MODE_AUTO) {
        return false;
    }
    if (src != SRC_SCHEDULE && src != SRC_SELFCORRECT && src != SRC_RETRY) {
        return false;
    }
    return retries_used < CTRL_RETRY_MAX;
}

door_pos_t sched_target(time_t now, time_t open_at, time_t close_at)
{
    if (close_at <= open_at) {
        return DOOR_CLOSED;
    }
    return (now >= open_at && now < close_at) ? DOOR_OPEN : DOOR_CLOSED;
}

door_pos_t sched_tracker_step(sched_tracker_t *t, door_pos_t target, door_pos_t ist)
{
    if (target == DOOR_UNKNOWN) {
        return DOOR_UNKNOWN;
    }

    bool fresh   = t->last_target == DOOR_UNKNOWN;
    bool changed = t->last_target != target;
    t->last_target = target;

    if ((fresh || changed) && ist != target) {
        return target;
    }
    return DOOR_UNKNOWN;
}
