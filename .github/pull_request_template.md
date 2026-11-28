## Was und warum

<!-- Kurz: was ändert sich, und welches Problem löst es? -->

Schließt #

## Checkliste

- [ ] `make -C test` läuft durch, bei Firmware-Änderungen auch die Emulator-Tests
- [ ] Neue Version: `FIRMWARE_VERSION` und `VERSION_CODE` in `main/main.c` und `docker/webui-preview/mock_server.py`, Eintrag in `VERSION_HISTORY` (`main/webpage/script.js`), Versionsprüfung in `test/qemu/e2e_test.py`
- [ ] Keine echten WLAN-Daten, Tokens oder Standorte in Code, Tests oder Screenshots
- [ ] Code, Kommentare und Commit-Messages auf Englisch (Conventional Commits)

## Screenshots

<!-- Bei sichtbaren Änderungen an der Weboberfläche: vorher und nachher. -->
