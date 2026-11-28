# Update-Anleitungen

Rigobert übernimmt bei jedem Update die gespeicherten Einstellungen, den Betriebsmodus und die Zähler. Grundsätzlich gilt: neuen Stand holen, bauen, **komplett flashen** (nicht nur `app-flash`), im Browser Strg+F5 drücken und prüfen, dass unten links die neue Version steht.

## Auf 2.2.1

Ändert nur den Standard-Standort für frisch geflashte Geräte (Stuttgart, Stadtmitte). Bestehende Einstellungen bleiben unverändert.

## Von 2.1 auf 2.2

Nur die LED-Steuerung ändert sich:

1. Bauen und flashen wie gewohnt. Die LED-Einträge in `menuconfig` gibt es nicht mehr; das Menü heißt jetzt „Huehnerklappe (WLAN, Token)“. WLAN-Daten und Einstellungen bleiben erhalten.
2. **LED an D5 prüfen:** Automatik → dauerhaft an, Handbetrieb (z. B. STOP drücken) → kurzes Aufblitzen etwa alle 1,6 s. Unter „Diagnose“ → „System-LED“ steht zum Vergleich, was die Firmware gerade ausgibt.
3. Empfehlung: einen Vorwiderstand (220 bis 330 Ω) nachrüsten, siehe README, Abschnitt [Hardware](../README.md#hardware).

## Von 2.0 auf 2.1

Ohne Umstellung der Partitionstabelle. Neu im Verhalten:

- Im **Automatik**-Modus sind Auf/Zu gesperrt (nur STOP). Zum Fahren auf **Handbetrieb** umschalten.
- **STOP** schaltet immer auf Handbetrieb.
- Beim Einschalten der Automatik fährt die Klappe **sofort** in die Soll-Stellung, wenn sie falsch steht. Vorher prüfen, dass niemand an der Klappe hantiert.
- Neue Einstellung **Losbrech-Zeit** (Standard 3 s). Nach der ersten Fahrt unter „Diagnose“ die „Letzte Losbrechzeit“ ansehen und die Losbrech-Zeit bei Bedarf anpassen (siehe README, [Schutzkonzept](../README.md#schutzkonzept-und-fehlercodes)).

## Von 1.x auf 2.0

Für Geräte mit einer Firmware bis 1.6.0:

1. **Bauen** wie immer. Beim ersten Bauen erscheint die Meldung *„Rigobert 2.0: sdkconfig auf die neue Partitionstabelle umgestellt“*. Das ist gewollt: Die vorhandene `sdkconfig` wird automatisch angepasst, **WLAN-Name, Passwort und Token bleiben erhalten**, eine Sicherung liegt als `sdkconfig.vor-2.0` daneben (steht in `.gitignore`, nicht committen). Nichts löschen, nichts in `menuconfig` ändern.
2. **Komplett flashen** (`idf.py -p <PORT> flash monitor`). Nur „App flashen“ reicht nicht, sonst fehlt die neue Partitionstabelle und das Protokoll läuft nur im RAM (die Weboberfläche weist dann darauf hin).
3. **Im Monitor prüfen:** *„Einstellungen aus Firmware 1.4.1-1.6.0 gefunden, werden umgerechnet“*, danach *„IP erhalten“*.
4. **Im Browser** prüfen: Standort, Versatz und eigene Motorwerte sind noch da. **Einmal Öffnen und Schließen testen.** Fährt die Klappe falsch herum: sofort STOP und „Drehrichtung umkehren“ umschalten.
5. Steht die Klappe zwischen den Endschaltern, startet sie im Handbetrieb: „Referenzfahrt starten“, danach Automatik einschalten.

**Was beim Update automatisch umgerechnet wird**, damit sich die Klappe physikalisch genauso verhält wie vorher:

| Bisher (bis 1.6.0) | Ab 2.0.0 |
|--------------------|----------|
| „Drehrichtung umkehren“ an | aus, die Logik des DIR-Pins ist im Code getauscht |
| „Drehrichtung umkehren“ aus | an (gleiche Fahrtrichtung wie vorher) |
| „Motor nach Fahrt abschalten (Standby)“ aus | „Motor nach der Fahrt bestromt lassen“ an |
| „Motor nach Fahrt abschalten (Standby)“ an | „Motor nach der Fahrt bestromt lassen“ aus |
| Sicherheits-Schrittzahl (Standard 20000) | maximale Laufzeit in Sekunden (Standard 60 s, eigene Werte werden umgerechnet) |
| Zeitplan aktiv / inaktiv | Betriebsmodus Automatik / Handbetrieb |
| Geschwindigkeit 400 Schritte/s, 400 ms (ab Werk) | neue Werkseinstellung 500 Schritte/s, 50 ms; eigene Werte bleiben |

**Standby prüfen:** Wer den Motor bisher bestromt hatte, behält das. Wer den neuen Standard (stromlos nach der Fahrt) will, schaltet „Motor nach der Fahrt bestromt lassen“ aus, aber nur, wenn die Klappe ohne Strom **nicht** herunterrutscht.

Die Umrechnung ist durch Logik-Tests (`test/test_settings.c`) und Emulator-Tests (`test/qemu/`) abgedeckt.
