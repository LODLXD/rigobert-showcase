# Sicherheit

## Unterstützte Versionen

Sicherheitskorrekturen gibt es für den aktuellen Stand des `main`-Branches. Ältere Firmware-Versionen werden nicht gepflegt; bitte vor einer Meldung auf die neueste Version aktualisieren.

## Sicherheitslücke melden

Bitte melde Sicherheitslücken **nicht** über ein öffentliches Issue, sondern vertraulich über GitHub: Reiter **Security**, dann **Report a vulnerability**. Die Meldung sehen nur die Maintainer.

Hilfreich sind:
- die betroffene Firmware-Version (steht in der Weboberfläche unten links) oder der Commit,
- Schritte, mit denen sich das Problem nachvollziehen lässt,
- was ein Angreifer damit erreichen könnte.

Wir melden uns, sobald wir die Meldung gesehen haben, und geben Bescheid, wenn eine Korrektur veröffentlicht ist.

## Bekannte Grenzen

Rigobert ist für den Betrieb im eigenen Heimnetz gedacht (siehe README, Abschnitt „Grenzen und Ideen“):

- Die Weboberfläche läuft über HTTP, nicht HTTPS.
- Ohne eingerichtetes Token kann jedes Gerät im selben WLAN die Klappe bedienen. Ein Token geht im Klartext durchs WLAN.
- Die WLAN-Zugangsdaten werden beim Bauen in die Firmware kompiliert. Wer die Hardware in der Hand hat, kann sie auslesen.

Diese Punkte sind dokumentierte Grenzen und keine Sicherheitslücken. Alles, was darüber hinausgeht, zum Beispiel das Steuern der Klappe trotz Token, Absturz durch manipulierte Anfragen oder Zugriff von außerhalb des Heimnetzes, ist eine willkommene Meldung.
