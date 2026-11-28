```
         ,,
        <' \ ____
        "(  ( -_-<
          \  _- /
           )/ )/
          -'--'-
```

# Rigobert

[![CI](https://github.com/LODLXD/rigobert-showcase/actions/workflows/ci.yml/badge.svg)](https://github.com/LODLXD/rigobert-showcase/actions/workflows/ci.yml)
[![Lizenz: MIT](https://img.shields.io/badge/Lizenz-MIT-c8692f)](LICENSE)
![ESP32](https://img.shields.io/badge/ESP32-ESP--IDF_v6.0.2-c8692f)
![Sprache: C](https://img.shields.io/badge/C-C11-c8692f)
![Tests: Logik, Emulator, Oberfläche](https://img.shields.io/badge/Tests-Logik_·_QEMU_·_Chrome-c8692f)

> **In short (English):** Rigobert is ESP32 firmware for a motorised chicken coop door. It opens at sunrise and closes after sunset, is controlled through a small web UI on the home network, watches every move with a two-stage fault detection and keeps a diagnostic log in flash. No cloud, no account; tested with host unit tests, the real firmware in QEMU and a headless browser.

**Rigobert** ist eine Firmware für eine motorisierte Hühnerklappe mit ESP32: Sie öffnet zum Sonnenaufgang, schließt nach Sonnenuntergang und lässt sich über eine Weboberfläche im Heimnetz bedienen. Sie läuft komplett lokal, ohne Cloud und ohne Konto, und überwacht jede Fahrt so, dass ein klemmendes Huhn oder eine angefrorene Klappe nicht zum Problem wird.

<p align="center">
  <img src="docs/screenshots/weboberflaeche.png" alt="Weboberfläche von Rigobert: Klappe geschlossen im Automatik-Modus, Auf/Zu gesperrt, nur STOP bedienbar, heutige Öffnungs- und Schließzeit" width="380">
</p>
<p align="center"><sub>Screenshot aus der lokalen Vorschau mit simulierter Klappe. Aktuelle Version: 2.2.1.</sub></p>

## Inhalt

- [So funktioniert's](#so-funktionierts)
- [Funktionen](#funktionen)
- [Betriebsmodi](#betriebsmodi)
- [Schutzkonzept und Fehlercodes](#schutzkonzept-und-fehlercodes)
- [Hardware](#hardware)
- [Architektur](#architektur)
- [Sicherheit und Datenschutz](#sicherheit-und-datenschutz)
- [Einrichten](#einrichten)
- [Fehlersuche](#fehlersuche)
- [Entwicklung](#entwicklung)
- [Releases und Versionen](#releases-und-versionen)
- [Projektstruktur](#projektstruktur)
- [API](#api)
- [Grenzen und Ideen](#grenzen-und-ideen)
- [Entstehung](#entstehung)
- [Lizenz](#lizenz)

## So funktioniert's

```mermaid
flowchart LR
    A[Uhrzeit per NTP] --> B[Sonnenauf- und -untergang<br/>für den Standort berechnen]
    B --> C{Steht die Klappe<br/>richtig?}
    C -- nein --> D[Motor fährt bis<br/>zum Endschalter]
    C -- ja --> E[Warten bis<br/>zur nächsten Zeit]
    D --> F{Endschalter<br/>rechtzeitig erreicht?}
    F -- ja --> E
    F -- nein --> G[Stopp, Fehlercode,<br/>bis zu 3 Wiederholungen]
```

1. **Einmal einrichten:** WLAN eintragen, bauen, flashen. Standort und Versatz (z. B. „20 Minuten nach Sonnenuntergang schließen“) stellst du in der Weboberfläche ein.
2. **Automatik läuft:** Rigobert rechnet jeden Tag die Sonnenzeiten aus und fährt die Klappe bis zum oberen bzw. unteren Endschalter.
3. **Wenn etwas klemmt:** Der Motor stoppt, die Weboberfläche und die System-LED zeigen einen Fehler, das Protokoll zeigt, was passiert ist. Nach dem Beheben quittierst du den Fehler.

## Funktionen

**Steuerung**
- **Betriebsmodi** Automatik, Handbetrieb und Fehler, umschaltbar in der Weboberfläche und sichtbar an der System-LED (siehe [Betriebsmodi](#betriebsmodi))
- **Zeitplan** nach Sonnenauf- und -untergang, Standort per Stadt-Auswahl, Versatz in Minuten
- **Soll-Ist-Abgleich:** Sobald Automatik aktiv wird, prüft die Klappe sofort, ob sie laut Zeitplan richtig steht, und fährt sonst selbst dorthin
- **Referenzfahrt** statt automatischem Homing: Steht die Klappe beim Einschalten zwischen den Endschaltern, bewegt sie sich **nicht** von selbst

**Sicherheit im Betrieb**
- **Zweistufiger Schutz** mit Fehlercodes E1 bis E4 und einstellbaren Zeiten (siehe [Schutzkonzept](#schutzkonzept-und-fehlercodes))
- **Watchdog:** Hängt sich das Programm auf, startet der ESP32 automatisch neu
- **Alles überlebt Neustart und Stromausfall:** Einstellungen, Betriebsmodus, Fehler, Zähler und Protokoll

**Diagnose**
- **Diagnose-Protokoll** der letzten 500 Ereignisse mit Datum, Uhrzeit und Millisekunden, dauerhaft im Flash, als Tabelle und CSV-Export in der Weboberfläche
- **Zähler** für Öffnungen, Schließungen und gefahrene Schritte, dazu letzte Fahr- und Losbrechzeit
- Endschalter werden per Software entprellt (5 ms), jede Flanke wird mit dem Zeitpunkt der ersten Pegeländerung protokolliert

**Motor**
- **Leiser Lauf:** Schritte aus einem Hardware-Timer mit Anlauframpe, Geschwindigkeit in der Weboberfläche einstellbar
- **Standby:** Treiber nach jeder Fahrt stromlos (abschaltbar, falls die Klappe sonst herunterrutscht)
- **Sanftes Anhalten (optional):** Die Klappe lernt die Strecke zwischen den Endschaltern und bremst kurz vor dem Ende ab

### Diagnose-Protokoll im Detail

Unter **„Diagnose & Protokoll“** stehen die Zähler und die letzten 500 Ereignisse, neuestes oben. Protokolliert werden:

- wann welcher **Befehl** empfangen wurde und von wem (Weboberfläche, Zeitplan, Selbstkorrektur, Wiederholung), auch abgelehnte Befehle mit Grund
- wann der **DIR-Pin** und der **EN-Pin** geschaltet wurden
- **Motorstart** und **Motorstopp** (Grund, Schritte, Dauer)
- jede **Flanke der Endschalter**
- Moduswechsel (mit Grund, z. B. „STOP gedrückt“), Fehler mit Code, Quittieren, Wiederholungen, Soll-Ist-Abgleich, Neustarts (mit Grund, z. B. Watchdog), Netzwerk und Uhrzeit

Solange die Uhr nach dem Einschalten noch nicht per NTP gestellt ist, zeigt ein Eintrag die Zeit seit dem Start. Während einer Fahrt sammelt die Firmware die Einträge im RAM und schreibt sie direkt danach in den Flash, weil ein Flash-Zugriff mitten in der Fahrt den Motor kurz stocken ließe. Bei einem Absturz mitten in einer Fahrt fehlen deshalb deren Einträge; der Grund des Neustarts steht im nächsten Eintrag „Neustart“.

## Betriebsmodi

| Modus | Was passiert | System-LED (GPIO 5) |
|-------|--------------|---------------------|
| **Automatik** | Die Klappe fährt nur nach Zeitplan. **Auf/Zu per Hand ist gesperrt**, nur STOP ist bedienbar. Beim Aktivieren gleicht sie sofort Ist- und Soll-Stellung ab. Nur wählbar, wenn die Position bekannt ist. | dauerhaft an |
| **Handbetrieb** | Zeitplan ist aus. Die Klappe fährt nur auf Befehl aus der Weboberfläche. Hier gibt es **„Referenzfahrt starten“** (fährt kontrolliert nach oben bis zum Endschalter). | blitzt kurz auf (100 ms an, 1,5 s aus) |
| **Fehler** | Jede Motorbewegung ist gesperrt, bis in der Weboberfläche **„Fehler quittieren“** gedrückt wird. Danach gilt der Handbetrieb. | blinkt langsam (0,5 s an, 0,5 s aus) |

Weitere Regeln:

- **STOP schaltet immer auf Handbetrieb**, egal ob die Klappe fährt oder steht. Ein anstehender Fehler bleibt bestehen und muss quittiert werden.
- **Soll-Ist-Abgleich:** Sobald Automatik aktiv wird (per Umschalter oder beim Einschalten), vergleicht die Klappe ihre Stellung mit dem Zeitplan und fährt bei Bedarf sofort in die richtige Stellung. Ohne Uhrzeit (kein Internet, kein NTP) wartet der Abgleich; die Oberfläche zeigt das an.
- **Einschalten mit unbekannter Position** (kein Endschalter aktiv, z. B. Stromausfall während einer Fahrt): Start im Handbetrieb, **kein** automatisches Homing. Die Weboberfläche bietet „Referenzfahrt starten“ an.
- **Der zuletzt aktive Modus wird gespeichert.** Ein Fehler bleibt auch nach dem Aus- und Einschalten bestehen.
- **Zeitplan-Fahrt abgebrochen (E1/E2):** Die Klappe versucht es bis zu dreimal im Abstand von 5 Minuten erneut (z. B. wenn kurz ein Huhn in der Tür stand), erst dann greift der Fehler-Modus. Bei einer Fahrt im Handbetrieb gilt sofort der Fehler-Modus.

## Schutzkonzept und Fehlercodes

Jede Fahrt wird zweistufig überwacht. Greift eine Stufe, stoppt der Motor sofort:

| Stufe | Einstellung (Zahnrad → Motor) | Greift, wenn … |
|-------|------------------------------|----------------|
| 1, Losbrech-Überwachung | **Losbrech-Zeit**, Standard 3 s | die Klappe an einem Endschalter startet und dieser nicht in der Losbrech-Zeit frei wird (festgefroren, verklemmt, Motor dreht durch) |
| 2, Laufzeit-Überwachung | **Maximale Laufzeit**, Standard 60 s | die Klappe losgefahren ist, den Ziel-Endschalter aber nicht in der Zeit erreicht (klemmt unterwegs) |

Die Losbrech-Zeit muss kleiner als die maximale Laufzeit sein. Richtwerte stehen unter „Diagnose“: Losbrech-Zeit etwa 3 bis 5 × die gemessene **Letzte Losbrechzeit**, maximale Laufzeit etwa 1,5 × die **Letzte Fahrt**.

| Code | Anzeige | Bedeutung |
|------|---------|-----------|
| **E1** | Blockade an Startposition | Stufe 1: Der Endschalter an der Startposition wurde nicht frei |
| **E2** | Zielposition nicht in der vorgegebenen Zeit erreicht | Stufe 2: Ziel-Endschalter nicht in der maximalen Laufzeit erreicht |
| **E3** | Beide Endschalter gleichzeitig betätigt | Verkabelung bzw. Endschalter prüfen. Quittieren hilft erst, wenn behoben |
| **E4** | Motortreiber | Der Schritt-Timer ließ sich nicht starten |

Code und Text stehen im roten Fehler-Banner der Weboberfläche, in der Statuszeile, im Diagnose-Protokoll, im seriellen Monitor und in `GET /status` (`faultCode`, `faultText`).

## Hardware

| Funktion | GPIO | Hinweis |
|----------|------|---------|
| Endschalter „geschlossen“ (unten) | 22 | aktiv-low, interner Pullup |
| Endschalter „offen“ (oben) | 23 | aktiv-low, interner Pullup |
| Schrittmotor STEP | 4 | |
| Schrittmotor DIR | 2 | Öffnen = LOW, Schließen = HIGH |
| Treiber-ENABLE (A4988 EN) | 21 | nur für Standby nötig |
| System-LED (Pin „D5“) | 5 | gegen GND |

- **Drehrichtung:** Fährt die Klappe falsch herum, in der Weboberfläche „Drehrichtung umkehren“ einschalten.
- **EN-Pin und Standby:** Standard ist, dass der Motor nach jeder Fahrt stromlos geschaltet wird. Das wirkt nur, wenn der EN-Pin des A4988 an GPIO 21 hängt; liegt er an GND, bleibt der Motor immer bestromt (harmlos). **Rutscht die Klappe ohne Strom herunter**, „Motor nach der Fahrt bestromt lassen“ einschalten.
- **System-LED:** genau eine LED an GPIO 5. Gesteuert wird sie von einem eigenen FreeRTOS-Task mit festem 20-ms-Takt, der nie auf andere Programmteile wartet. Das Muster läuft deshalb auch während Motorfahrt, WLAN-Aufbau und Flash-Zugriffen im Takt weiter.
- **Vorwiderstand:** Ohne Widerstand läuft GPIO 5 mit der schwächsten Treiberstärke (`SYSTEM_LED_DRIVE` in `main/main.c`). Empfohlen sind 220 bis 330 Ω in Reihe zur LED.

Pins lassen sich am Anfang von `main/main.c` anpassen, Werkseinstellungen stehen in `main/settings.h`.

### Motor leiser stellen

Ein Schrittmotor am A4988 im Vollschritt rattert bei niedrigen Schrittfrequenzen, weil dort die Resonanzstelle des Motors liegt. Die Firmware erzeugt die Schritte deshalb per Hardware-Timer (Motor-Task und Timer auf Kern 1, WLAN auf Kern 0) und fährt mit einer Anlauframpe schnell durch den Resonanzbereich. Standard sind **500 Schritte/s** und **50 ms** Beschleunigung. Rattert der Motor noch, die Reisegeschwindigkeit erhöhen; stottert er, senken oder länger beschleunigen.

Reicht das nicht, in dieser Reihenfolge:

1. **Strom am A4988 senken** (Poti): I = Vref / (8 × R_sense). Bei etwa 70 % des Motornennstroms beginnen. Hilft zugleich als Klemmschutz.
2. **Mikroschritte:** MS1 bis MS3 an 3,3 V (1/16-Schritt) und in `main/main.c` `#define MICROSTEPS 16` setzen.
3. **TMC2209 oder TMC2208 statt A4988** (STEP/DIR/EN-kompatibel): fast lautlos.
4. Motor mit Gummipuffern entkoppeln statt starr am Holz.

## Architektur

```mermaid
flowchart LR
    Browser["Browser im Heimnetz"] -- "HTTP, JSON<br/>optional X-Auth-Token" --> Web
    subgraph ESP32["ESP32 (ESP-IDF, FreeRTOS)"]
        Web["Webserver + eingebettete<br/>Weboberfläche"] --> Queue[Befehls-Warteschlange]
        Plan["Zeitplan-Task<br/>(Sonnenstand)"] --> Queue
        Queue --> Motor["Motor-Task<br/>+ Hardware-Timer"]
        Motor --> Log["Diagnose-Protokoll<br/>(eigene Flash-Partition)"]
        LED[LED-Task]
        NVS[("NVS: Einstellungen,<br/>Modus, Zähler")]
    end
    Motor --> Driver["A4988 / TMC22xx<br/>+ Schrittmotor"]
    Switches[Endschalter oben/unten] --> Motor
```

| Teil | Technik |
|------|---------|
| Firmware | C11, ESP-IDF v6.0.2, FreeRTOS, Ziel `esp32` |
| Weboberfläche | HTML, CSS und JavaScript ohne Framework, ins Binary eingebettet |
| Speicher | NVS für Einstellungen, eigene Flash-Partition für das Protokoll |
| Netz | WLAN (2,4 GHz), mDNS `huehnerklappe.local`, NTP |
| Tests | C-Logiktests auf dem Host, Firmware in QEMU, Weboberfläche in headless Chrome |

Die Logik (Betriebsmodi, Befehlsregeln, Sonnenstand, Einstellungen, Rampe, Entprellung, LED-Muster, Protokoll-Speicher) liegt in eigenen Dateien ohne ESP-IDF-Abhängigkeit und wird deshalb direkt auf dem Rechner getestet.

## Sicherheit und Datenschutz

- **Alles bleibt im Heimnetz.** Keine Cloud, kein Konto, keine Telemetrie. Ins Internet geht nur die NTP-Zeitabfrage.
- **WLAN-Zugangsdaten stehen nicht im Code.** Sie werden lokal per `idf.py menuconfig` in die `sdkconfig` eingetragen, die per `.gitignore` ausgeschlossen ist.
- **Steuerung nur per POST mit JSON.** Eine fremde Webseite kann die Klappe nicht im Hintergrund auslösen.
- **Optionales Zugangs-Token** für alle steuernden Anfragen. Die Weboberfläche liefert es nicht selbst aus, sondern fragt beim ersten Bedienen danach.
- Grenzen (kein HTTPS, Token im Klartext im WLAN) stehen unter [Grenzen und Ideen](#grenzen-und-ideen). Sicherheitslücken bitte vertraulich melden, siehe [SECURITY.md](SECURITY.md).

## Einrichten

### Voraussetzungen

- ESP32-Board, Schrittmotor mit A4988 (oder TMC2208/TMC2209), zwei Endschalter, eine LED
- **ESP-IDF v6.0.2** (siehe `dependencies.lock`) **oder** Docker
- 2,4-GHz-WLAN

### 1. WLAN-Zugangsdaten setzen

> **Wichtig:** Ohne diesen Schritt bootet die Klappe zwar, verbindet sich aber nie mit dem Heimnetz. Im seriellen Monitor erscheint dann eine gut sichtbare Warnung.

```
idf.py menuconfig
```

1. Menüpunkt **„Huehnerklappe (WLAN, Token)“** öffnen
2. **„WLAN-SSID (Heimnetz)“** und **„WLAN-Passwort (Heimnetz)“** eintragen
3. Optional ein **API-Token** setzen (nur Buchstaben und Ziffern, höchstens 100 Zeichen; leer = aus)
4. Mit **S** speichern, mit **Q** verlassen

Den Punkt *„NUR FUER TESTS: Emulator-Build“* im selben Menü **nicht** einschalten.

Ab Werk eingestellt: Standort Stuttgart (Stadtmitte), Öffnen zum Sonnenaufgang, Schließen 20 Minuten nach Sonnenuntergang, Automatik. Den eigenen Ort wählst du später in der Weboberfläche (Zahnrad).

### 2. Bauen

**Mit vorhandener ESP-IDF-Installation (v6.0.2):**

```
idf.py set-target esp32      # nur beim allerersten Mal
idf.py build
```

**Mit Docker** (kein lokales ESP-IDF nötig, exakt auf v6.0.2 gepinnt):

```
docker compose run --rm build
```

Das Binary liegt danach unter `build/huehnerklappe.bin`. Der erste Docker-Build lädt einmalig das Image (mehrere GB).

Wer VS Code mit der ESP-IDF-Extension nutzt, kopiert `.vscode/settings.example.json` nach `.vscode/settings.json` und trägt dort ESP-IDF-Pfad und Port ein. Die Datei ist per `.gitignore` ausgeschlossen.

### 3. Flashen

```
idf.py -p <PORT> flash monitor
```

`<PORT>` ist z. B. `COM3` unter Windows oder `/dev/tty.usbserial-…` unter macOS. **Immer komplett flashen, nicht nur `app-flash`**, weil eine eigene Partitionstabelle dazugehört.

### 4. Nach dem Flashen

- Die System-LED leuchtet sofort, kurz danach zeigt sie den Betriebsmodus.
- Im seriellen Monitor auf *„WLAN verbunden“* und *„IP erhalten: …“* achten.
- Weboberfläche unter `http://huehnerklappe.local/` oder der IP aus dem Router öffnen.
- Steht die Klappe zwischen den Endschaltern: im Handbetrieb **„Referenzfahrt starten“**, danach auf **Automatik** stellen.

**Update von einer älteren Version?** Siehe [docs/update.md](docs/update.md). Einstellungen, Modus und Zähler bleiben erhalten.

## Fehlersuche

### Flashen klappt nicht

- **Richtiger Port?** In VS Code „ESP-IDF: Select Port to Use“, mit `idf.py` über `-p <PORT>`.
- **„Failed to connect … Wrong boot mode“:** BOOT-Taste gedrückt halten, sobald „Connecting…“ erscheint, und loslassen, wenn das Flashen beginnt.
- Hält ein serieller Monitor oder ein anderes Programm den Port? Schließen.
- Manche USB-Kabel laden nur und übertragen keine Daten. Ein Datenkabel nehmen.

### Klappe im Browser nicht erreichbar

Seriellen Monitor öffnen (`idf.py monitor`), ESP32 mit der EN-Taste neu starten und die ersten Zeilen ansehen:

| Im Monitor steht | Bedeutung und Abhilfe |
|------------------|-----------------------|
| Kasten *„WLAN-SSID ist noch NICHT gesetzt“* | Kein WLAN einkompiliert (`sdkconfig` neu erzeugt?). WLAN in `menuconfig` eintragen, neu bauen, flashen. |
| *„WLAN nach 15s noch nicht verbunden“* | SSID oder Passwort falsch, oder Router außer Reichweite (2,4 GHz nötig). |
| *„IP erhalten: 192.168.x.y“* | Die Klappe läuft. Klappt `huehnerklappe.local` nicht, die IP direkt verwenden und im Router fest reservieren. |
| Ständiger Neustart, *„Guru Meditation“*, *„abort()“* | Firmware-Absturz. Monitor-Ausgabe sichern und als Issue melden. |
| *„Task watchdog got triggered“* | Ein Programmteil hing, der Watchdog hat neu gestartet. Kommt das öfter vor: Monitor-Ausgabe und Diagnose-Protokoll (CSV) sichern und melden. |
| *„FEHLER E1: …“* / *„E2“* | Die Zeitüberwachung hat eine Fahrt abgebrochen, siehe [Fehlercodes](#schutzkonzept-und-fehlercodes). |

### Klappe fährt nicht

- **Automatik aktiv?** Dann sind Auf/Zu gesperrt. Auf **Handbetrieb** umschalten (oder STOP drücken).
- **Rotes Fehler-Banner?** Code und Ursache stehen im Text. Beheben, dann „Fehler quittieren“.
- **E1 bei jeder Fahrt, obwohl die Klappe fährt?** Die Losbrech-Zeit ist zu kurz für die Mechanik. Unter „Diagnose“ die „Letzte Losbrechzeit“ ansehen und die Losbrech-Zeit erhöhen.
- **„Position unbekannt“?** Im Handbetrieb „Referenzfahrt starten“.
- **Klappe fährt falsch herum?** Sofort STOP, dann Zahnrad → „Drehrichtung umkehren“.
- **Knöpfe reagieren nicht?** Strg+F5. Ist ein Token eingerichtet, fragt die Oberfläche beim ersten Bedienen danach. Lehnt die Klappe einen Befehl ab, steht die Begründung unter dem Klappenbild.

### System-LED zeigt den Modus nicht

- Unter „Diagnose“ → „System-LED“ nachsehen, welches Muster die Firmware gerade ausgibt, und mit der LED vergleichen.
- Bleibt die LED dunkel: Verkabelung an D5/GND prüfen; ohne Vorwiderstand ggf. `SYSTEM_LED_DRIVE` auf `GPIO_DRIVE_CAP_1` setzen.

## Entwicklung

### Weboberfläche ohne Hardware

Ein Mock-Backend simuliert Klappe, Modi, Zeitplan und Protokoll:

```
docker compose up -d webui-preview
```

Danach `http://localhost:8090` öffnen, stoppen mit `docker compose down`. Testsituationen:

```
curl -X POST localhost:8090/_mock -d '{"jam":true}'          # Klappe löst sich nicht (E1)
curl -X POST localhost:8090/_mock -d '{"stall":700}'         # klemmt unterwegs (E2), -1 = aus
curl -X POST localhost:8090/_mock -d '{"both":true}'         # beide Endschalter (E3)
curl -X POST localhost:8090/_mock -d '{"boot_unknown":true}' # Start mit unbekannter Position
```

Den Token-Dialog probierst du mit `MOCK_API_TOKEN=geheim docker compose up webui-preview` aus.

### Tests

**Logik-Tests** (Sonnenstand, Betriebsmodi, Befehlsregeln, Einstellungen und deren Umrechnung, Motor-Rampe, Entprellung, LED-Muster, Protokoll-Speicher inkl. Stromausfall beim Schreiben). Nur ein C-Compiler und `make` nötig:

```
make -C test
```

**Emulator-Tests:** Die echte Firmware läuft im ESP32-Emulator QEMU mit einer simulierten Klappe und wird über die HTTP-Schnittstelle geprüft: Modi, Sperre in Automatik, STOP, Soll-Ist-Abgleich, Fehler E1 bis E3, Quittieren, Referenzfahrt, Stromausfall mit unbekannter Position, LED-Muster, Watchdog, Protokoll und die Umrechnung alter Einstellungen. Braucht Docker und python3:

```
bash test/qemu/run_qemu_tests.sh
```

**Oberflächen-Test:** klickt die Abläufe in einem echten Chrome gegen die Vorschau durch (braucht python3, node und Chrome):

```
bash test/ui/run_ui_test.sh
```

Die CI (`.github/workflows/ci.yml`) baut bei jedem Push und Pull Request die Firmware mit ESP-IDF v6.0.2, frisch und als Update mit einer alten `sdkconfig`, und führt alle drei Testarten aus.

### Screenshot aktualisieren

```
bash scripts/readme-screenshots.sh
```

Das Skript startet den Mock-Server und speichert `docs/screenshots/weboberflaeche.png` aus headless Chrome. Es läuft nur gegen die lokale Vorschau, der Screenshot zeigt also nie echte Daten.

## Releases und Versionen

Versionen folgen [Semantic Versioning](https://semver.org/lang/de/). Die Version steht in `FIRMWARE_VERSION` in `main/main.c` (und gleichlautend im Mock-Server), der Versionsverlauf in `VERSION_HISTORY` in `main/webpage/script.js`; die Weboberfläche zeigt ihn unten an.

**Tag und GitHub Release entstehen automatisch**, sobald auf `main` eine neue Version steht und die CI grün ist (`.github/workflows/release.yml`). Von Hand wird nichts getaggt.

## Projektstruktur

```
main/main.c              Firmware: Motorsteuerung, Betriebsmodi, Zeitplan-Task, Webserver, WLAN
main/control_logic.c     Betriebsmodi, Befehlsregeln, Soll-Stellung (reine Logik)
main/settings.c          Einstellungen: Grenzwerte, Prüfung, Umrechnung alter Formate (reine Logik)
main/settings_store.c    Einstellungen, Modus und Zähler in NVS
main/rlog_core.c         Ringspeicher des Protokolls (reine Logik)
main/rlog.c              Protokoll: Flash-Partition, RAM-Kopie, Schreib-Task
main/debounce.c          Entprellung der Endschalter (reine Logik)
main/motion_profile.c    Geschwindigkeitsprofil und Rampe (reine Logik)
main/sun.c               Sonnenauf- und -untergang (reine Logik)
main/status_led.c        LED-Task mit festem Takt
main/led_pattern.c       Blinkmuster je Modus (reine Logik)
main/qemu_sim.c          nur für den Emulator-Testbau: simulierte Klappe
main/webpage/            Weboberfläche (HTML, CSS, JS), wird ins Binary eingebettet
main/Kconfig.projbuild   WLAN und Token (idf.py menuconfig)
partitions.csv           Partitionstabelle (App und Protokoll-Bereich)
tools/                   automatische sdkconfig-Umstellung beim Build
test/                    Logik-Tests; test/qemu/ Emulator-Tests; test/ui/ Oberflächen-Test
docker/webui-preview/    lokale Vorschau mit Mock-Backend
scripts/                 Screenshot für die README
docs/                    Screenshot und Update-Anleitungen
```

## API

| Anfrage | Zweck |
|---------|-------|
| `GET /status` | Zustand, Position, Modus, Fehler (mit Code), Zähler, LED, heutige Zeiten |
| `GET /config` | aktuelle Einstellungen |
| `GET /log` | Diagnose-Protokoll (letzte 500 Einträge, neuester zuerst) |
| `POST /command` mit `{"cmd":"open"}` / `"close"` / `"stop"` / `"home"` / `"ack"` | Klappe bewegen (nur im Handbetrieb), STOP, Referenzfahrt, Fehler quittieren |
| `POST /mode` mit `{"mode":"auto"}` / `"manual"` | Betriebsmodus wechseln |
| `POST /config` mit JSON (nur die zu ändernden Felder) | Einstellungen speichern |

POST-Anfragen brauchen `Content-Type: application/json` und, falls ein Token eingerichtet ist, `X-Auth-Token: <token>`:

```
curl -X POST http://huehnerklappe.local/command \
     -H 'Content-Type: application/json' -H 'X-Auth-Token: <token>' \
     -d '{"cmd":"close"}'
```

Antworten: 204 = ausgeführt, 400 = ungültige Anfrage, 401 = Token fehlt oder falsch, 409 = im aktuellen Zustand nicht erlaubt (der Text nennt den Grund), 415 = falscher Inhaltstyp, 503 = Befehlswarteschlange voll.

`GET /status` enthält u. a. `mode` (`auto` / `manual` / `fault`), `fault`, `faultCode` (`E1` bis `E4`), `faultText`, `lastBreakawayMs`, `lastMoveMs` und `led` (`gpio`, `pattern`: `on` / `flash` / `blink`). Einträge in `/log`: `t` = Unix-Zeit (0 = Uhr noch nicht gestellt), `ms` = Millisekunden, `up` = Millisekunden seit dem Start, `e` = Ereignis, `a`/`v`/`w` = Werte. Die Bedeutung der Zahlen steht in `main/rlog.h`.

## Grenzen und Ideen

- **Kein HTTPS.** Gedacht für das eigene Heimnetz. Ohne Token kann jedes Gerät im selben WLAN die Klappe bedienen; das Token geht im Klartext durchs WLAN.
- **Keine batteriegepufferte Uhr.** Nach einem Stromausfall braucht der Zeitplan WLAN und NTP. Bis dahin fährt die Klappe nicht von allein.
- **Keine Benachrichtigung aufs Handy.** Ein Fehler ist nur in der Weboberfläche, an der System-LED und im Protokoll sichtbar.
- **Kein Update per WLAN (OTA).** Updates gehen per USB. Die Partitionstabelle lässt Platz für eine spätere Umstellung.
- **Tests ersetzen nicht den eigenen Aufbau.** Logik, Firmware und Oberfläche werden ohne echte Hardware geprüft. Wie gut Motor, Mechanik und Endschalter zusammenspielen, zeigt erst die eigene Klappe; die Einstellungen für Losbrech-Zeit und Laufzeit sind dafür da.
- Keine Kamera-Integration (bewusst nicht im Umfang).

## Entstehung

Rigobert ist ein Projekt von Aaron und Noah ([bola cat industry](https://github.com/bola-cat-industry)) für den eigenen Hühnerstall.

Entwickelt mit KI-Unterstützung (Claude). Idee, Architektur, Anforderungen, Tests und Betrieb liegen bei uns; jede Änderung ist geprüft und versioniert.

## Lizenz

[MIT](LICENSE). Copyright © 2026 Aaron Penalver Höfler und Noah (LODLXD).
