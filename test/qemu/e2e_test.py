#!/usr/bin/env python3
"""End-to-End-Test der echten Firmware im ESP32-Emulator QEMU.

Laeuft gegen den Emulator-Testbau (simulierte Klappe, siehe main/qemu_sim.c),
der per test/qemu/run_qemu_tests.sh gestartet wird. Nur Python-Standardbibliothek.

  python3 test/qemu/e2e_test.py main          # Hauptablauf (frischer Flash)
  python3 test/qemu/e2e_test.py migration-v2  # Flash mit Einstellungen aus 1.4.1-1.6.0
  python3 test/qemu/e2e_test.py migration-v1  # Flash mit Einstellungen aus 1.3/1.4.0
"""
import json
import os
import re
import subprocess
import sys
import time
import urllib.error
import urllib.request

BASE = os.environ.get("RIGOBERT_URL", "http://localhost:18080")
CONTAINER = os.environ.get("RIGOBERT_QEMU_CONTAINER", "rigobert-qemu-test")

EV_BOOT, EV_CMD, EV_CMD_REJECTED, EV_MODE, EV_DIR, EV_ENABLE = 1, 3, 4, 5, 6, 7
EV_MOTOR_START, EV_MOTOR_STOP, EV_SW_OPEN, EV_SW_CLOSED = 8, 9, 10, 11
EV_FAULT, EV_FAULT_ACK, EV_RETRY = 12, 13, 14
EV_SELFCHECK = 18

failures = []


def check(cond, msg):
    if cond:
        print(f"  ok    {msg}")
    else:
        print(f"  FEHLER {msg}")
        failures.append(msg)


def request(method, path, body=None, ctype="application/json"):
    data = json.dumps(body).encode() if body is not None else None
    headers = {"Content-Type": ctype} if ctype and data is not None else {}
    req = urllib.request.Request(BASE + path, data=data, method=method, headers=headers)
    try:
        with urllib.request.urlopen(req, timeout=10) as r:
            return r.status, r.read().decode()
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode()


def get(path):
    code, text = request("GET", path)
    assert code == 200, f"GET {path} -> {code}"
    return json.loads(text)


def post(path, body, ctype="application/json"):
    return request("POST", path, body, ctype)


def status():
    return get("/status")


def log():
    return get("/log")["entries"]


def wait_until(pred, timeout, desc):
    end = time.time() + timeout
    last = None
    while time.time() < end:
        try:
            last = pred()
            if last:
                return True
        except Exception:
            pass
        time.sleep(0.3)
    print(f"        (Zeitlimit {timeout}s: {desc})")
    return False


def wait_boot(timeout=120):
    return wait_until(lambda: status()["version"], timeout, "Firmware antwortet")


def wait_idle(timeout=20):
    return wait_until(lambda: status()["state"] == "idle", timeout, "Klappe steht")


def sim(**kw):
    code, text = post("/_sim", kw)
    assert code == 200, f"/_sim -> {code}"
    return json.loads(text)


def reboot():
    """Stromausfall nachstellen: Emulator aus und wieder an, Flash bleibt erhalten."""
    subprocess.run(["docker", "restart", "-t", "10", CONTAINER], check=True, stdout=subprocess.DEVNULL)
    time.sleep(2)
    return wait_boot()


def serial_log():
    return subprocess.run(["docker", "logs", CONTAINER], capture_output=True, text=True).stdout


def move(cmd, expect_pos, timeout=20):
    code, _ = post("/command", {"cmd": cmd})
    if code != 204:
        return code
    time.sleep(0.5)
    wait_idle(timeout)
    return status()["position"] == expect_pos


def set_mode(mode):
    return post("/mode", {"mode": mode})[0]


def led_samples(ms=4000):
    """Tastet den Pegel der System-LED alle 10 ms ab (vom LED-Task der Firmware)."""
    return sim(led_ms=ms)["led"]


def rising_edges(samples):
    return sum(1 for a, b in zip(samples, samples[1:]) if a == "0" and b == "1")


def on_share(samples):
    return samples.count("1") / max(1, len(samples))


def full_on_runs(samples):
    """Laengen der An-Phasen (in 10-ms-Proben), ohne die am Rand angeschnittenen."""
    return [len(m.group()) for m in re.finditer("1+", samples) if m.start() > 0 and m.end() < len(samples)]


# ---------------------------------------------------------------------------

def test_main():
    print("Start / Werkseinstellungen")
    check(wait_boot(), "Firmware startet und antwortet")
    st = status()
    check(st["version"] == "2.2.1", f"Version 2.2.1 (ist {st['version']})")
    check(st["logPersistent"], "Protokoll liegt im Flash (Partition rlog gefunden)")
    cfg = get("/config")
    check(cfg["cruiseSps"] == 500 and cfg["rampMs"] == 50, "Standard: 500 Schritte/s, 50 ms Beschleunigung")
    check(cfg["maxRuntimeS"] == 60, "Standard: maximale Laufzeit 60 s")
    check(cfg["breakawayMs"] == 3000, "Standard: Losbrech-Zeit 3 s")
    check(cfg["keepMotorEnergized"] is False, "Standard: Motor-Standby (nicht dauerhaft bestromt)")
    check(cfg["invertDirection"] is False, "Standard: Drehrichtung nicht umgekehrt")
    check("maxStepsPerMove" not in cfg and "motorStandby" not in cfg, "alte Felder entfernt")
    check(st["mode"] == "auto" and st["position"] == "closed", f"Start in Automatik bei bekannter Position (Modus {st['mode']}, {st['position']})")
    check(st["target"] in ("open", "closed"), f"Uhrzeit per NTP gestellt, Soll-Stellung bekannt ({st['target']})")

    if st["target"] == "open":
        check(wait_until(lambda: status()["position"] == "open" and status()["state"] == "idle", 30, "Selbstkorrektur"),
              "Soll-Ist-Abgleich beim Start: tagsueber zu -> Klappe oeffnet von selbst")
        check(any(e["e"] == EV_SELFCHECK and e["w"] == 1 for e in log()), "Log: Soll-Ist-Abgleich hat eine Fahrt ausgeloest")
    else:
        time.sleep(5)
        check(status()["position"] == "closed" and status()["counters"]["steps"] == 0,
              "nachts zu = Soll: Klappe bleibt stehen")
        check(any(e["e"] == EV_SELFCHECK and e["w"] == 0 for e in log()), "Log: Soll-Ist-Abgleich 'steht richtig'")

    print("System-LED (GPIO 5): Automatik")
    samples = led_samples()
    check(len(samples) >= 350 and samples.count("0") == 0, f"Automatik: LED dauerhaft an ({samples.count('1')}/{len(samples)} an)")
    check(status()["led"] == {"gpio": 5, "pattern": "on", "on": True}, f"Schnittstelle meldet GPIO 5, Muster 'on' ({status()['led']})")

    print("Automatik: Fahrbefehle per Hand gesperrt, STOP -> Handbetrieb")
    code, text = post("/command", {"cmd": "open"})
    check(code == 409 and "Handbetrieb" in text, f"Oeffnen in Automatik abgelehnt ({code}: {text})")
    check(post("/command", {"cmd": "close"})[0] == 409, "Schliessen in Automatik abgelehnt")
    check(any(e["e"] == EV_CMD_REJECTED for e in log()[:3]), "Ablehnung protokolliert")
    check(post("/command", {"cmd": "stop"})[0] == 204, "STOP angenommen")
    check(status()["mode"] == "manual", "STOP im Stillstand schaltet auf Handbetrieb")
    check(any(e["e"] == EV_MODE and e["a"] == 0 and e["v"] == 5 for e in log()[:4]), "Log: Handbetrieb, Grund 'STOP'")

    print("System-LED: Handbetrieb")
    samples = led_samples()
    edges, share = rising_edges(samples), on_share(samples)
    check(2 <= edges <= 3 and 0.03 <= share <= 0.10, f"Handbetrieb: kurz aufblitzen, 100 ms an / 1500 ms aus ({edges} Impulse in 4 s, {share:.0%} an)")
    runs = full_on_runs(samples)
    check(runs and all(7 <= r <= 13 for r in runs), f"Handbetrieb: jedes Aufblitzen ~100 ms lang ({[r * 10 for r in runs]} ms)")
    check(status()["led"]["pattern"] == "flash", "Schnittstelle meldet Muster 'flash'")

    print("Handbetrieb, Fahrten, Zaehler")
    if status()["position"] != "closed":
        move("close", "closed")
    c0 = status()["counters"]
    check(post("/command", {"cmd": "open"})[0] == 204, "Oeffnen gestartet")
    samples = led_samples(3500)   # waehrend der Motor faehrt
    check(rising_edges(samples) >= 1 and 0.02 <= on_share(samples) <= 0.12,
          f"LED blitzt auch waehrend der Motorfahrt im Takt ({rising_edges(samples)} Impulse in 3,5 s, {on_share(samples):.0%} an)")
    wait_idle()
    check(status()["position"] == "open", "Oeffnen bis Endschalter")
    st = status()
    check(st["counters"]["opens"] == c0["opens"] + 1, "Zyklenzaehler Oeffnen +1")
    check(st["lastMoveSteps"] > 0, f"Schritte der Fahrt gezaehlt ({st['lastMoveSteps']})")
    check(st["counters"]["steps"] >= c0["steps"] + st["lastMoveSteps"], "Schrittzaehler steigt")
    check(2800 <= st["lastMoveMs"] <= 4500, f"Fahrzeit plausibel ({st['lastMoveMs']} ms, simuliert 1500 Schritte bei 500/s)")
    check(0 < st["lastBreakawayMs"] < 500, f"Losbrechzeit gemessen ({st['lastBreakawayMs']} ms bis der untere Endschalter frei war)")

    print("Diagnose-Log einer Fahrt")
    entries = log()
    move_log = []
    for e in entries:           # neuester zuerst: bis zum letzten Oeffnen-Befehl zurueck
        move_log.append(e)
        if e["e"] == EV_CMD and e["a"] == 1:
            break
    seq = [e["e"] for e in reversed(move_log)]
    want = [EV_CMD, EV_DIR, EV_ENABLE, EV_MOTOR_START, EV_SW_CLOSED, EV_SW_OPEN, EV_MOTOR_STOP, EV_ENABLE]
    it = iter(seq)
    check(all(w in it for w in want), f"Reihenfolge Befehl -> DIR -> EN an -> Start -> unten frei -> oben erreicht -> Stopp -> EN aus ({seq})")
    en_off = [e for e in move_log if e["e"] == EV_ENABLE and e["a"] == 0]
    check(len(en_off) >= 1, "Standby: Treiber nach der Fahrt stromlos (EN aus)")
    dirs = [e for e in move_log if e["e"] == EV_DIR]
    check(dirs and dirs[0]["a"] == 0 and dirs[0]["v"] == 1, "DIR-Pegel beim Oeffnen = LOW (neue Standard-Richtung)")
    stop = [e for e in move_log if e["e"] == EV_MOTOR_STOP][0]
    check(stop["a"] == 0 and stop["w"] > 0, f"Stopp-Grund 'Ziel erreicht', Dauer {stop['w']} ms protokolliert")
    check(all(e["t"] > 1672531200 for e in move_log), "Eintraege haben Datum/Uhrzeit")
    t_cmd = [e for e in move_log if e["e"] == EV_CMD][0]
    t_start = [e for e in move_log if e["e"] == EV_MOTOR_START][0]
    delay = (t_start["t"] * 1000 + t_start["ms"]) - (t_cmd["t"] * 1000 + t_cmd["ms"])
    check(0 <= delay < 1000, f"Millisekunden-Zeitstempel: Befehl -> Motorstart {delay} ms")

    print("Referenzfahrt, STOP")
    check(move("close", "closed") is True, "Schliessen bis Endschalter")
    check(move("home", "open") is True, "Referenzfahrt im Handbetrieb faehrt nach oben")
    check(post("/command", {"cmd": "close"})[0] == 204, "Schliessen gestartet")
    time.sleep(1.2)
    check(post("/command", {"cmd": "stop"})[0] == 204, "STOP angenommen")
    wait_idle()
    st = status()
    check(st["position"] == "unknown", "nach STOP zwischen den Endschaltern: Position unbekannt")
    check(log()[0]["e"] in (EV_ENABLE, EV_MOTOR_STOP), "STOP protokolliert")
    check(any(e["e"] == EV_MOTOR_STOP and e["a"] == 1 for e in log()[:6]), "Stopp-Grund 'STOP-Befehl'")
    code, text = post("/mode", {"mode": "auto"})
    check(code == 409, f"Automatik bei unbekannter Position gesperrt ({code}: {text})")
    check(move("close", "closed") is True, "wieder zu")
    check(post("/command", {"cmd": "home"})[0] == 204 and wait_idle(), "Referenzfahrt")
    check(set_mode("auto") == 204, "Automatik nach Referenzfahrt freigegeben")
    code, _ = post("/command", {"cmd": "home"})
    check(code == 409, "Referenzfahrt im Automatik-Modus gesperrt")
    wait_idle(30)
    set_mode("manual")
    wait_idle()

    print("Eingaben pruefen")
    check(post("/config", {"maxRuntimeS": 4})[0] == 400, "Laufzeit 4 s abgelehnt")
    check(post("/config", {"maxRuntimeS": 5})[0] == 204, "Laufzeit 5 s gespeichert")
    check(get("/config")["maxRuntimeS"] == 5, "Laufzeit uebernommen")
    check(post("/config", {"breakawayMs": 400})[0] == 400, "Losbrech-Zeit 0,4 s abgelehnt")
    code, text = post("/config", {"breakawayMs": 5000})
    check(code == 400 and "kleiner" in text, f"Losbrech-Zeit >= Laufzeit abgelehnt ({text})")
    check(post("/config", {"breakawayMs": 1500})[0] == 204 and get("/config")["breakawayMs"] == 1500, "Losbrech-Zeit 1,5 s gespeichert")
    check(post("/command", {"cmd": "explode"})[0] == 400, "unbekannter Befehl -> 400")
    check(post("/command", {"cmd": "open"}, ctype="text/plain")[0] == 415, "falscher Inhaltstyp -> 415")
    check(request("GET", "/command")[0] in (404, 405), "GET /command gibt es nicht")

    print("Stufe 1: Losbrech-Zeit -> Fehler E1")
    move("close", "closed")
    sim(jam=True)                                   # Klappe loest sich nicht vom unteren Endschalter
    t0 = time.time()
    post("/command", {"cmd": "open"})
    check(wait_until(lambda: status()["mode"] == "fault", 15, "Fehler-Modus"), "Fehler-Modus")
    took = time.time() - t0
    st = status()
    check(st["fault"] == "breakaway" and st["faultCode"] == "E1" and "Blockade an Startposition" in st["faultText"],
          f"Fehler E1 'Blockade an Startposition' ({st['faultCode']}: {st['faultText']})")
    check(took < 4.5, f"Abbruch nach der Losbrech-Zeit (1,5 s), nicht erst nach der Laufzeit (5 s): {took:.1f} s")
    check(st["state"] == "idle", "Motor steht")
    check(any(e["e"] == EV_MOTOR_STOP and e["a"] == 6 for e in log()[:8]), "Log: Stopp-Grund 'Losbrech-Zeit'")
    check(any(e["e"] == EV_FAULT and e["a"] == 4 for e in log()[:8]), "Log: Fehler E1")
    code, text = post("/command", {"cmd": "open"})
    check(code == 409, f"im Fehler-Modus ist jede Fahrt gesperrt ({code}: {text})")
    check(post("/command", {"cmd": "home"})[0] == 409, "auch die Referenzfahrt")
    check(set_mode("manual") == 409, "Moduswechsel nur per Quittieren")
    check(post("/command", {"cmd": "stop"})[0] == 204 and status()["mode"] == "fault", "STOP hebt den Fehler nicht auf")

    print("System-LED: Fehler")
    samples = led_samples()
    edges, share = rising_edges(samples), on_share(samples)
    check(3 <= edges <= 5 and 0.40 <= share <= 0.60, f"Fehler: langsam blinken, 500 ms an / 500 ms aus ({edges} Impulse in 4 s, {share:.0%} an)")
    runs = full_on_runs(samples)
    check(runs and all(45 <= r <= 55 for r in runs), f"Fehler: An-Phasen ~500 ms ({[r * 10 for r in runs]} ms)")

    print("Fehler ueberdauert Neustart")
    check(reboot(), "Neustart")
    st = status()
    check(st["mode"] == "fault" and st["fault"] == "breakaway", "nach Neustart weiterhin Fehler E1")
    check(post("/command", {"cmd": "ack"})[0] == 204, "Quittieren")
    check(status()["mode"] == "manual", "nach dem Quittieren: Handbetrieb")
    sim(jam=False)

    print("Stufe 2: maximale Laufzeit -> Fehler E2")
    move("close", "closed")
    sim(stall=700)                                  # faehrt los, klemmt aber unterwegs
    post("/command", {"cmd": "open"})
    check(wait_until(lambda: status()["mode"] == "fault", 15, "Fehler-Modus"), "Fehler-Modus")
    st = status()
    check(st["fault"] == "timeout" and st["faultCode"] == "E2", f"Fehler E2 'Zielposition nicht erreicht' ({st['faultCode']})")
    check(any(e["e"] == EV_SW_CLOSED and e["a"] == 0 for e in log()[:10]), "Startposition wurde verlassen (Endschalter unten frei)")
    check(any(e["e"] == EV_MOTOR_STOP and e["a"] == 2 for e in log()[:8]), "Log: Stopp-Grund 'maximale Laufzeit'")
    sim(stall=-1)
    post("/command", {"cmd": "ack"})
    check(status()["mode"] == "manual", "quittiert")

    print("Beide Endschalter gleichzeitig")
    sim(both=True)
    check(wait_until(lambda: status()["fault"] == "endstops", 5, "Fehler"), "sofort Fehler-Modus 'endstops'")
    post("/command", {"cmd": "ack"})
    time.sleep(1)
    check(status()["mode"] == "fault", "Quittieren hilft nicht, solange der Fehler anliegt")
    sim(both=False)
    time.sleep(0.5)
    post("/command", {"cmd": "ack"})
    check(status()["mode"] == "manual", "nach Behebung quittiert -> Handbetrieb")
    check(status()["faultCode"] is None, "kein Fehlercode mehr")

    print("Soll-Ist-Abgleich beim Einschalten der Automatik + Wiederholung")
    target = status()["target"]
    opposite = "open" if target == "closed" else "closed"
    move("open" if opposite == "open" else "close", opposite)
    sim(jam=True)
    t0 = time.time()
    check(set_mode("auto") == 204, "Automatik (Ist != Soll)")
    check(wait_until(lambda: any(e["e"] == EV_SELFCHECK and e["w"] == 1 for e in log()[:6]), 5, "Abgleich"),
          "Soll-Ist-Abgleich sofort ausgefuehrt: Fahrt ausgeloest")
    check(time.time() - t0 < 3, f"Abgleich ohne Wartezeit ({time.time() - t0:.1f} s)")
    check(wait_until(lambda: status()["retryPending"], 20, "Wiederholung"), "Zeitplan-Fahrt blockiert: Wiederholung geplant statt Fehler-Modus")
    st = status()
    check(st["mode"] == "auto" and st["retriesUsed"] == 1 and st.get("retryInS", 0) > 250,
          f"weiter Automatik, Versuch 1/{st['retryMax']}, naechster in {st.get('retryInS')} s")
    check(any(e["e"] == EV_RETRY for e in log()[:10]), "Log: Wiederholung geplant")
    check(set_mode("manual") == 204 and not status()["retryPending"], "Handbetrieb verwirft die Wiederholung")
    sim(jam=False)

    print("Unbekannte Position beim Einschalten")
    move("close" if target == "closed" else "open", target)
    check(set_mode("auto") == 204, "Automatik (Klappe steht in Soll-Stellung)")
    time.sleep(3)
    check(any(e["e"] == EV_SELFCHECK and e["w"] == 0 for e in log()[:6]), "Soll-Ist-Abgleich: steht richtig, keine Fahrt")
    sim(pos=700)
    check(reboot(), "Neustart mit Klappe zwischen den Endschaltern")
    st = status()
    check(st["mode"] == "manual" and st["fellBack"] and not st["canAuto"],
          f"kein automatisches Homing: Handbetrieb, Hinweis gesetzt (Modus {st['mode']})")
    check(st["counters"]["steps"] == 0 or st["state"] == "idle", "Klappe hat sich nicht bewegt")
    time.sleep(3)
    check(status()["position"] == "unknown" and status()["state"] == "idle", "Klappe bleibt stehen")
    check(set_mode("auto") == 409, "Automatik gesperrt")
    check(post("/command", {"cmd": "home"})[0] == 204 and wait_idle() and status()["position"] == "open", "Referenzfahrt nach oben")
    check(status()["canAuto"], "danach Automatik freigegeben")
    check(set_mode("auto") == 204, "Automatik wieder an")
    wait_until(lambda: status()["state"] == "idle" and status()["position"] == status()["target"], 30, "Selbstkorrektur")

    print("Modus und Zaehler ueberdauern Neustart")
    set_mode("manual")
    counters = status()["counters"]
    check(reboot(), "Neustart")
    st = status()
    check(st["mode"] == "manual", "Handbetrieb nach Neustart erhalten")
    check(st["counters"] == counters, f"Zaehler erhalten ({st['counters']})")
    check(get("/config")["maxRuntimeS"] == 5, "Einstellungen erhalten")
    set_mode("auto")
    check(reboot(), "Neustart")
    check(status()["mode"] == "auto", "Automatik-Modus nach Neustart erhalten")

    print("Protokoll im Flash")
    entries = log()
    boots = [e for e in entries if e["e"] == EV_BOOT]
    check(len(boots) >= 3, f"Eintraege aus mehreren Starts vorhanden ({len(boots)} Starts)")
    nums = [e["n"] for e in entries]
    check(all(a > b for a, b in zip(nums, nums[1:])), "Laufnummern lueckenlos absteigend")
    check(len(entries) <= 500, f"hoechstens 500 Eintraege ({len(entries)})")

    print("Watchdog")
    sim(hang=True)
    ok = wait_until(lambda: "Task watchdog got triggered" in serial_log(), 30, "Watchdog")
    out = serial_log()
    tail = out[out.find("Task watchdog got triggered"):][:3000] if ok else ""
    check(ok, "haengender Motor-Task wird vom Watchdog erkannt")
    check("door_task" in tail, "Watchdog nennt den haengenden Task (door_task)")
    check("Rebooting" in tail or "rst:0x" in tail, "danach automatischer Neustart")
    check(reboot() and status()["mode"] == "auto", "nach dem Einschalten laeuft die Klappe wieder (Modus erhalten)")


def test_migration(kind):
    print(f"Umrechnung alter Einstellungen ({kind})")
    check(wait_boot(), "Firmware startet")
    cfg = get("/config")
    st = status()
    check(abs(cfg["latitude"] - 52.52) < 1e-4 and abs(cfg["longitude"] - 13.405) < 1e-4, "Standort uebernommen")
    check(cfg["openOffsetMin"] == -10 and cfg["closeOffsetMin"] == 35, "Versaetze uebernommen")
    check(cfg["invertDirection"] is False, "Drehrichtung: bisher 'umkehren' -> jetzt Standard (physikalisch gleich)")
    check(cfg["keepMotorEnergized"] is True, "Motor war bisher bestromt -> bleibt bestromt")
    check(cfg["breakawayMs"] == 3000, "Losbrech-Zeit gab es vorher nicht -> Standard 3 s")
    if kind == "v2":
        check(cfg["cruiseSps"] == 450 and cfg["rampMs"] == 80, "eigene Geschwindigkeit 450/80 bleibt")
        check(cfg["maxRuntimeS"] == 27, f"12000 Schritte -> 27 s (ist {cfg['maxRuntimeS']})")
        check(cfg["softLanding"] is True, "sanftes Anhalten bleibt an")
    else:
        check(cfg["cruiseSps"] == 500 and cfg["rampMs"] == 50, "alte Standardgeschwindigkeit -> neue 500/50")
        check(cfg["maxRuntimeS"] == 60, "alte Standard-Schrittzahl -> 60 s")
    check(st["mode"] == "auto", "Zeitplan war aktiv -> Automatik")
    check(reboot(), "Neustart")
    check(get("/config") == cfg or all(get("/config")[k] == cfg[k] for k in ("invertDirection", "keepMotorEnergized", "maxRuntimeS", "latitude")),
          "nach Neustart unveraendert (nur einmal umgerechnet)")


if __name__ == "__main__":
    what = sys.argv[1] if len(sys.argv) > 1 else "main"
    if what == "main":
        test_main()
    elif what == "migration-v2":
        test_migration("v2")
    elif what == "migration-v1":
        test_migration("v1")
    else:
        sys.exit(f"unbekannter Test: {what}")
    print()
    if failures:
        print(f"{len(failures)} FEHLER:")
        for f in failures:
            print("  -", f)
        sys.exit(1)
    print(f"Alle Pruefungen bestanden ({what}).")
