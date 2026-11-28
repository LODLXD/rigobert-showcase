"""Mock-Backend fuer die lokale Vorschau der Rigobert-Weboberflaeche.

Liefert dieselben Dateien wie die ESP32-Firmware (main/webpage/) aus und
simuliert /status, /command, /mode, /config und /log, damit sich die
Oberflaeche ohne Hardware durchklicken laesst. Zustandsautomat, Grenzwerte und
Log-Ereignisse entsprechen main/main.c und main/control_logic.c.

Testsituationen fuer die Vorschau (nur Mock):
  POST /_mock {"jam": true}      Klappe loest sich nicht von der Startposition (Fehler E1)
  POST /_mock {"stall": 700}     Klappe klemmt unterwegs bei Position 700 (Fehler E2), -1 = aus
  POST /_mock {"both": true}     beide Endschalter melden (Fehler E3)
  POST /_mock {"boot_unknown": true}  "Neustart" mit Klappe zwischen den Endschaltern
"""
import datetime
import json
import math
import os
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlparse
from zoneinfo import ZoneInfo

WEBPAGE_DIR = Path(__file__).resolve().parent / "webpage"
FIRMWARE_VERSION = "2.2.1"  # mit main.c FIRMWARE_VERSION synchron halten
VERSION_CODE = 221
SIM_TRAVEL = 1500           # Vollschritte zwischen den Endschaltern (wie qemu_sim.c)
RETRY_MAX = 3
RETRY_DELAY_S = 300

# Nur fuer die Vorschau: feste Zeitzone wie auf der echten Firmware
LOCAL_TZ = ZoneInfo("Europe/Berlin")

# Optionales API-Token wie in der Firmware. Zum Ausprobieren des Token-Dialogs:
#   MOCK_API_TOKEN=geheim docker compose up webui-preview
API_TOKEN = os.environ.get("MOCK_API_TOKEN", "")

# Log-Ereignisse (main/rlog.h)
EV_BOOT, EV_TIME_SYNC, EV_CMD, EV_CMD_REJECTED, EV_MODE = 1, 2, 3, 4, 5
EV_DIR, EV_ENABLE, EV_MOTOR_START, EV_MOTOR_STOP = 6, 7, 8, 9
EV_SW_OPEN, EV_SW_CLOSED, EV_FAULT, EV_FAULT_ACK, EV_RETRY, EV_SETTINGS = 10, 11, 12, 13, 14, 15
EV_SELFCHECK = 18
CMD_CODES = {"open": 1, "close": 2, "stop": 3, "home": 4, "ack": 5}
FAULT_CODES = {"timeout": 1, "endstops": 2, "breakaway": 4}
FAULT_INFO = {   # wie ctrl_fault_code / fault_text in der Firmware
    "breakaway": ("E1", "Blockade an Startposition: Endschalter wurde in der Losbrech-Zeit nicht frei"),
    "timeout": ("E2", "Zielposition nicht in der maximalen Laufzeit erreicht"),
    "endstops": ("E3", "Beide Endschalter gleichzeitig betaetigt"),
}
POS_CODES = {"unknown": 0, "open": 1, "closed": 2}
MODE_CODES = {"manual": 0, "auto": 1, "fault": 2}

lock = threading.RLock()
boot_time = time.time()
cancel_event = threading.Event()

state = {
    "state": "idle",        # idle | opening | closing
    "pos": 0,               # simulierte Position: 0 = zu, SIM_TRAVEL = offen
    "mode": "auto",         # auto | manual | fault
    "fault": None,          # timeout | endstops | None
    "fellBack": False,
    "retryPending": False,
    "retriesUsed": 0,
    "retryAt": 0.0,
    "counters": {"steps": 0, "opens": 0, "closes": 0},
    "lastMoveMs": 0,
    "lastMoveSteps": 0,
    "lastBreakawayMs": 0,
    "travelSteps": 0,
}
sim = {"jam": False, "both": False, "stall": -1}
pending = {"cmd": None}

schedule = {
    "latitude": 48.7758,
    "longitude": 9.1829,
    "openOffsetMin": 0,
    "closeOffsetMin": 20,
    "cruiseSps": 500,
    "rampMs": 50,
    "maxRuntimeS": 60,
    "breakawayMs": 3000,
    "invertDirection": False,
    "keepMotorEnergized": False,
    "softLanding": False,
}

LIMITS = {
    "latitude": (-90, 90, "Breitengrad ausserhalb [-90,90]"),
    "longitude": (-180, 180, "Laengengrad ausserhalb [-180,180]"),
    "openOffsetMin": (-720, 720, "Oeffnen-Versatz ausserhalb [-720,720] Min."),
    "closeOffsetMin": (-720, 720, "Schliessen-Versatz ausserhalb [-720,720] Min."),
    "cruiseSps": (20, 1500, "Reisegeschwindigkeit ausserhalb [20,1500] Schritte/s"),
    "rampMs": (0, 2000, "Beschleunigung ausserhalb [0,2000] ms"),
    "maxRuntimeS": (5, 600, "Maximale Laufzeit ausserhalb [5,600] s"),
    "breakawayMs": (500, 30000, "Losbrech-Zeit ausserhalb [0.5,30] s"),
}
BOOLS = ("invertDirection", "keepMotorEnergized", "softLanding")

REJECT_TEXTS = {
    "fault": "Fehler aktiv - bitte zuerst quittieren",
    "auto": "Automatik aktiv: Fahrbefehle per Hand sind gesperrt - erst auf Handbetrieb umschalten",
    "mode": "Im aktuellen Betriebsmodus nicht moeglich",
    "position": "Position unbekannt - zuerst Referenzfahrt (oder bis zu einem Endschalter fahren)",
    "moving": "Klappe faehrt gerade",
}

# ---------------------------------------------------------------------------
# Protokoll
# ---------------------------------------------------------------------------

log_entries = []   # neuester zuerst
log_seq = [0]


def add_log(ev, a=0, v=0, w=0):
    now = time.time()
    with lock:
        log_seq[0] += 1
        log_entries.insert(0, {"n": log_seq[0], "t": int(now), "ms": int((now % 1) * 1000),
                               "up": int((now - boot_time) * 1000), "e": ev, "a": a, "v": v, "w": w})
        del log_entries[500:]


# ---------------------------------------------------------------------------
# Sonnenstand (wie main/sun.c)
# ---------------------------------------------------------------------------

def sun_event_utc_hours(day_of_year: int, lat: float, lon: float, sunrise: bool):
    lng_hour = lon / 15.0
    t = day_of_year + ((6 - lng_hour) / 24.0) if sunrise else day_of_year + ((18 - lng_hour) / 24.0)
    M = (0.9856 * t) - 3.289
    L = (M + (1.916 * math.sin(math.radians(M))) + (0.020 * math.sin(math.radians(2 * M))) + 282.634) % 360
    RA = math.degrees(math.atan(0.91764 * math.tan(math.radians(L)))) % 360
    RA = (RA + (math.floor(L / 90) * 90 - math.floor(RA / 90) * 90)) / 15.0
    sinDec = 0.39782 * math.sin(math.radians(L))
    cosDec = math.cos(math.asin(sinDec))
    cosH = (math.cos(math.radians(90.833)) - (sinDec * math.sin(math.radians(lat)))) / (cosDec * math.cos(math.radians(lat)))
    if cosH > 1 or cosH < -1:
        return None
    H = ((360 - math.degrees(math.acos(cosH))) if sunrise else math.degrees(math.acos(cosH))) / 15.0
    return (H + RA - (0.06571 * t) - 6.622 - lng_hour) % 24


def todays_events(cfg):
    now_local = datetime.datetime.now(LOCAL_TZ)
    doy = now_local.timetuple().tm_yday
    rise = sun_event_utc_hours(doy, cfg["latitude"], cfg["longitude"], True)
    sset = sun_event_utc_hours(doy, cfg["latitude"], cfg["longitude"], False)
    if rise is None or sset is None:
        return None, None
    midnight = datetime.datetime(now_local.year, now_local.month, now_local.day, tzinfo=datetime.timezone.utc)
    open_at = (midnight + datetime.timedelta(hours=rise, minutes=cfg["openOffsetMin"])).astimezone(LOCAL_TZ)
    close_at = (midnight + datetime.timedelta(hours=sset, minutes=cfg["closeOffsetMin"])).astimezone(LOCAL_TZ)
    return open_at, close_at


def target_now(cfg):
    open_at, close_at = todays_events(cfg)
    if open_at is None:
        return None
    now = datetime.datetime.now(LOCAL_TZ)
    if close_at <= open_at:
        return "closed"
    return "open" if open_at <= now < close_at else "closed"


# ---------------------------------------------------------------------------
# Klappe
# ---------------------------------------------------------------------------

def switches():
    with lock:
        if sim["both"]:
            return True, True
        return state["pos"] >= SIM_TRAVEL, state["pos"] <= 0


def position():
    sw_open, sw_closed = switches()
    if sw_open and sw_closed:
        return "unknown"
    return "open" if sw_open else "closed" if sw_closed else "unknown"


def change_mode(mode, fault=None, reason=2):
    with lock:
        old = (state["mode"], state["fault"])
        if mode == "auto" and old[0] != "auto":
            state["autoGeneration"] = state.get("autoGeneration", 0) + 1
        state["mode"], state["fault"], state["fellBack"] = mode, fault, False
        if mode != "auto":
            state["retryPending"], state["retriesUsed"] = False, 0
    if old != (mode, fault):
        if fault:
            add_log(EV_FAULT, FAULT_CODES[fault])
        add_log(EV_MODE, MODE_CODES[mode], reason)


def check_command(cmd, source=0):
    """Wie ctrl_check_command: Automatik -> nur der Zeitplan faehrt, Handbetrieb -> nur per Hand."""
    if cmd in ("stop", "ack"):
        return None
    if state["mode"] == "fault":
        return "fault"
    from_schedule = source in (1, 2, 3)
    if state["mode"] == "auto":
        return None if from_schedule and cmd != "home" else "auto"
    return "mode" if from_schedule else None


def run_movement(opening, source):
    with lock:
        cfg = dict(schedule)
        sw_open, sw_closed = switches()
        if (opening and sw_open) or (not opening and sw_closed):
            add_log(EV_MOTOR_STOP, 5)
            return
        state["state"] = "opening" if opening else "closing"
    cancel_event.clear()
    add_log(EV_DIR, (0 if opening else 1) ^ int(cfg["invertDirection"]), 1 if opening else 0)
    add_log(EV_ENABLE, 1)
    add_log(EV_MOTOR_START, 1 if opening else 0, cfg["cruiseSps"], cfg["rampMs"])
    start_pos = state["pos"]
    on_start_switch = start_pos in (0, SIM_TRAVEL)
    t0 = time.time()
    left_start = False
    released = not on_start_switch
    end = 0
    while True:
        if cancel_event.is_set():
            end = 1
            break
        elapsed = time.time() - t0
        moved = 0 if sim["jam"] else int(elapsed * cfg["cruiseSps"])
        with lock:
            pos = start_pos + moved if opening else start_pos - moved
            stall = sim["stall"]
            if stall >= 0 and ((opening and start_pos < stall < pos) or (not opening and start_pos > stall > pos)):
                pos = stall
            state["pos"] = max(0, min(SIM_TRAVEL, pos))
            sw_open, sw_closed = switches()
        if not left_start and moved > 0:
            left_start = True
            add_log(EV_SW_CLOSED if opening else EV_SW_OPEN, 0)
        if sw_open and sw_closed:
            end = 3
            break
        if (opening and sw_open) or (not opening and sw_closed):
            add_log(EV_SW_OPEN if opening else EV_SW_CLOSED, 1)
            end = 0
            break
        if not released:
            if not (sw_closed if opening else sw_open):
                released = True
                with lock:
                    state["lastBreakawayMs"] = int(elapsed * 1000)
            elif elapsed * 1000 > cfg["breakawayMs"]:
                end = 6      # Stufe 1: Losbrech-Zeit
                break
        if elapsed > cfg["maxRuntimeS"]:
            end = 2          # Stufe 2: maximale Laufzeit
            break
        time.sleep(0.02)

    dur_ms = int((time.time() - t0) * 1000)
    steps = abs(state["pos"] - start_pos)
    add_log(EV_MOTOR_STOP, end, steps, dur_ms)
    with lock:
        state["state"] = "idle"
        state["counters"]["steps"] += steps
        state["lastMoveMs"], state["lastMoveSteps"] = dur_ms, steps
        if end == 0:
            state["counters"]["opens" if opening else "closes"] += 1
            if start_pos in (0, SIM_TRAVEL):
                state["travelSteps"] = steps
            state["retryPending"], state["retriesUsed"] = False, 0
    if not cfg["keepMotorEnergized"]:
        add_log(EV_ENABLE, 0)

    if end in (2, 6):
        fault = "breakaway" if end == 6 else "timeout"
        with lock:
            retry = state["mode"] == "auto" and source in (1, 2, 3) and state["retriesUsed"] < RETRY_MAX
            if retry:
                state["retriesUsed"] += 1
                state["retryPending"] = True
                state["retryAt"] = time.time() + RETRY_DELAY_S
        if retry:
            add_log(EV_RETRY, state["retriesUsed"], RETRY_DELAY_S, FAULT_CODES[fault])
        else:
            change_mode("fault", fault, 3)
    elif end == 3:
        change_mode("fault", "endstops", 3)

    follow, pending["cmd"] = pending["cmd"], None
    if follow and end != 1:
        start_command(*follow)


def start_command(cmd, source=0):
    if state["state"] != "idle":
        if cmd == "stop":
            pending["cmd"] = None
            cancel_event.set()
        else:
            pending["cmd"] = (cmd, source)
        return
    if cmd in ("open", "close", "home"):
        reason = check_command(cmd, source)
        if reason:
            add_log(EV_CMD_REJECTED, CMD_CODES[cmd], {"fault": 1, "mode": 2, "auto": 2}[reason])
            return
        if source == 0:
            with lock:
                state["retryPending"], state["retriesUsed"] = False, 0
        threading.Thread(target=run_movement, args=(cmd != "close", source), daemon=True).start()


def scheduler():
    """Zeitplan + Selbstkorrektur + Wiederholung (wie scheduler_task in main.c)."""
    last_target = None
    seen_mode = None
    while True:
        time.sleep(0.5)
        with lock:
            mode, st, retry, retry_at = state["mode"], state["state"], state["retryPending"], state["retryAt"]
        if mode != "auto":
            continue
        target = target_now(schedule)
        if target is None:
            continue
        if retry:
            if st == "idle" and time.time() >= retry_at:
                with lock:
                    state["retryPending"] = False
                add_log(EV_CMD, CMD_CODES["open" if target == "open" else "close"], 3)
                start_command("open" if target == "open" else "close", 3)
            continue
        gen = state.get("autoGeneration", 0)
        if seen_mode != gen:
            seen_mode = gen
            last_target = None
        if st != "idle":
            continue
        ist = position()
        must_move = (last_target is None or last_target != target) and ist != target
        if last_target is None:   # Soll-Ist-Abgleich nach Automatik-Eintritt
            add_log(EV_SELFCHECK, POS_CODES[ist], POS_CODES[target], 1 if must_move else 0)
        if must_move:
            src = 2 if last_target is None else 1
            add_log(EV_CMD, CMD_CODES["open" if target == "open" else "close"], src)
            start_command("open" if target == "open" else "close", src)
        last_target = target


def switch_watch():
    """Beide Endschalter aktiv -> Stoerung (wie door_task in main.c)."""
    while True:
        time.sleep(0.1)
        sw_open, sw_closed = switches()
        if sw_open and sw_closed and state["mode"] != "fault":
            change_mode("fault", "endstops", 3)


def status_payload():
    with lock:
        s = json.loads(json.dumps(state))
        cfg = dict(schedule)
    sw_open, sw_closed = switches()
    pos = position()
    open_at, close_at = todays_events(cfg)
    moving = s["state"] != "idle"
    payload = {
        "state": s["state"], "position": pos, "open": sw_open, "closed": sw_closed,
        "mode": s["mode"], "fault": s["fault"], "fellBack": s["fellBack"],
        "faultCode": FAULT_INFO[s["fault"]][0] if s["fault"] else None,
        "faultText": FAULT_INFO[s["fault"]][1] if s["fault"] else None,
        "autoWaitingForTime": False,
        "lastBreakawayMs": s["lastBreakawayMs"],
        "led": {"gpio": 5, "pattern": {"auto": "on", "manual": "flash", "fault": "blink"}[s["mode"]], "on": True},
        "canAuto": s["mode"] != "fault" and not moving and pos != "unknown",
        "retryPending": s["retryPending"], "retriesUsed": s["retriesUsed"], "retryMax": RETRY_MAX,
        "version": FIRMWARE_VERSION,
        "nextOpen": open_at.strftime("%H:%M") if open_at else None,
        "nextClose": close_at.strftime("%H:%M") if close_at else None,
        "target": target_now(cfg),
        "counters": s["counters"], "lastMoveMs": s["lastMoveMs"], "lastMoveSteps": s["lastMoveSteps"],
        "travelSteps": s["travelSteps"], "uptimeS": int(time.time() - boot_time), "logPersistent": True,
    }
    if s["retryPending"]:
        payload["retryInS"] = max(0, int(s["retryAt"] - time.time()))
    return payload


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass  # Konsole ruhig halten

    def _send_json(self, payload, code=200):
        body = json.dumps(payload).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _send_text(self, code, text):
        body = text.encode()
        self.send_response(code)
        self.send_header("Content-Type", "text/plain")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _no_content(self):
        self.send_response(204)
        self.end_headers()

    def _serve_file(self, filename, content_type):
        path = WEBPAGE_DIR / filename
        if not path.is_file():
            self.send_error(404)
            return
        body = path.read_bytes()
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        path = urlparse(self.path).path
        if path == "/":
            self._serve_file("index.html", "text/html")
        elif path == "/style.css":
            self._serve_file("style.css", "text/css")
        elif path == "/script.js":
            self._serve_file("script.js", "application/javascript")
        elif path == "/status":
            self._send_json(status_payload())
        elif path == "/config":
            with lock:
                cfg = dict(schedule)
            open_at, close_at = todays_events(cfg)
            self._send_json({**cfg, "travelSteps": state["travelSteps"],
                             "nextOpen": open_at.strftime("%H:%M") if open_at else None,
                             "nextClose": close_at.strftime("%H:%M") if close_at else None,
                             "target": target_now(cfg)})
        elif path == "/log":
            with lock:
                entries = list(log_entries)
            self._send_json({"persistent": True, "uptimeMs": int((time.time() - boot_time) * 1000), "entries": entries})
        else:
            self.send_error(404)

    def _read_json_request(self):
        """Wie die Firmware: Token pruefen, Content-Type muss JSON sein, dann parsen."""
        if API_TOKEN and self.headers.get("X-Auth-Token", "") != API_TOKEN:
            self._send_text(401, "Ungueltiges oder fehlendes Token")
            return None
        if not self.headers.get("Content-Type", "").lower().startswith("application/json"):
            self._send_text(415, "Content-Type muss application/json sein")
            return None
        length = int(self.headers.get("Content-Length", 0))
        if length <= 0 or length >= 512:
            self._send_text(400, "Ungueltige Groesse")
            return None
        try:
            payload = json.loads(self.rfile.read(length))
        except json.JSONDecodeError:
            self._send_text(400, "Ungueltiges JSON")
            return None
        if not isinstance(payload, dict):
            self._send_text(400, "Ungueltiges JSON")
            return None
        return payload

    def do_POST(self):
        path = urlparse(self.path).path
        if path == "/_mock":
            length = int(self.headers.get("Content-Length", 0))
            payload = json.loads(self.rfile.read(length) or b"{}")
            with lock:
                sim["jam"] = bool(payload.get("jam", sim["jam"]))
                sim["both"] = bool(payload.get("both", sim["both"]))
                sim["stall"] = int(payload.get("stall", sim["stall"]))
                if payload.get("boot_unknown"):
                    state.update(pos=SIM_TRAVEL // 2, mode="manual", fellBack=True, fault=None, retryPending=False)
                    add_log(EV_BOOT, 1, VERSION_CODE)
                    add_log(EV_MODE, 0, 1)
            self._send_json({"jam": sim["jam"], "both": sim["both"], "stall": sim["stall"], "pos": state["pos"]})
            return
        if path not in ("/config", "/command", "/mode"):
            self.send_error(404)
            return

        payload = self._read_json_request()
        if payload is None:
            return

        if path == "/command":
            cmd = payload.get("cmd")
            if cmd not in CMD_CODES:
                self._send_text(400, "Unbekannter Befehl (open, close, stop, home oder ack)")
                return
            add_log(EV_CMD, CMD_CODES[cmd], 0)
            if cmd == "stop":
                # wie die Firmware: STOP hat Vorrang und schaltet auf Handbetrieb (Fehler bleibt)
                pending["cmd"] = None
                if state["state"] != "idle":
                    cancel_event.set()
                if state["mode"] == "auto":
                    change_mode("manual", None, 5)
                self._no_content()
                return
            if cmd == "ack":
                if state["mode"] == "fault":
                    add_log(EV_FAULT_ACK, FAULT_CODES.get(state["fault"], 0))
                    change_mode("manual", None, 4)
                self._no_content()
                return
            reason = check_command(cmd, 0)
            if reason:
                add_log(EV_CMD_REJECTED, CMD_CODES[cmd], {"fault": 1, "mode": 2, "auto": 2}[reason])
                self._send_text(409, REJECT_TEXTS[reason])
                return
            start_command(cmd, 0)
            self._no_content()
            return

        if path == "/mode":
            wanted = payload.get("mode")
            if wanted not in ("auto", "manual"):
                self._send_text(400, "mode muss auto oder manual sein")
                return
            if state["mode"] == "fault":
                self._send_text(409, REJECT_TEXTS["fault"])
                return
            if wanted == "auto" and state["state"] != "idle":
                self._send_text(409, REJECT_TEXTS["moving"])
                return
            if wanted == "auto" and position() == "unknown":
                self._send_text(409, REJECT_TEXTS["position"])
                return
            change_mode(wanted, None, 2)
            self._no_content()
            return

        # /config: erst alles pruefen, dann uebernehmen - wie die Firmware
        for key, (lo, hi, message) in LIMITS.items():
            if key in payload:
                value = payload[key]
                if isinstance(value, bool) or not isinstance(value, (int, float)) or not (lo <= value <= hi):
                    self._send_text(400, message)
                    return
        runtime = payload.get("maxRuntimeS", schedule["maxRuntimeS"])
        breakaway = payload.get("breakawayMs", schedule["breakawayMs"])
        if breakaway >= runtime * 1000:
            self._send_text(400, "Losbrech-Zeit muss kleiner als die maximale Laufzeit sein")
            return
        with lock:
            for key in BOOLS:
                if isinstance(payload.get(key), bool):
                    schedule[key] = payload[key]
            for key in LIMITS:
                if key in payload:
                    schedule[key] = payload[key] if key in ("latitude", "longitude") else int(payload[key])
        add_log(EV_SETTINGS)
        self._no_content()


def start_background():
    add_log(EV_BOOT, 1, VERSION_CODE)
    add_log(EV_SW_OPEN, 0)
    add_log(EV_SW_CLOSED, 1)
    add_log(EV_MODE, 1, 0)
    add_log(EV_ENABLE, 0)
    add_log(EV_TIME_SYNC)
    threading.Thread(target=scheduler, daemon=True).start()
    threading.Thread(target=switch_watch, daemon=True).start()


if __name__ == "__main__":
    start_background()
    server = ThreadingHTTPServer(("0.0.0.0", 8080), Handler)
    print("Rigobert UI-Vorschau: http://localhost:8080")
    server.serve_forever()
