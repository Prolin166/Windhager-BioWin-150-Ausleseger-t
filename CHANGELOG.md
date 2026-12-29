# Changelog

## Unveröffentlicht
- Brennerstarts mit `state_class: total_increasing`, damit Home Assistant eine Langzeitstatistik führt
- README: Kesselmodell BioWIN Exklusiv BWE 150 (15 kW, Baujahr 2006), GPIO 13, Relais beim Start, UDP-Broadcast und OTA-Zeit ergänzt

## 1.0.0 – 2026-11-30
Erste feste Version für eine Windhager BioWIN mit MES BUL C1/UML C1.
Basis: g3gg0/MESWiFi, Commit `af7887d`.

### Build
- Board `esp32dev`, Plattform `espressif32@6.9.0`, Flash-Modus DIO, FastLED 3.6.0 und DallasTemperature 3.11.0 fest versioniert
- Git-Revisionsnummer aus `build_flags` entfernt (lief unter Windows nicht), dafür feste Version in `include/Version.h`
- `#include "Time.h"` in `src/Time.ino` entfernt

### LON
- Empfang über einen großen RMT-Kanal (Kanal 0, Blöcke 0–5) statt Umschaltung A/B
- Senden auf RMT-Kanal 6 mit 2 Blöcken
- Aktive NV-Abfragen an UML C1 (10) und Feuerungsautomat (60), 16 Werte, alle 2,5 s einer
- Sendesperre: Nur NV-Leseanfragen gelangen auf den Bus; UDP-Eingang leitet nichts mehr weiter
- Rettung von 1 Bit versetzten Antworten über den CRC-Zwischenstand (`0x72DD` FA, `0x05D8` UML), auch für 1-Byte-Antworten
- Längenberechnung korrigiert, fehlendes `break` im Parser ergänzt, negative Temperaturen bleiben erhalten

### Werte
- Eigene, am FB 5210/InfoWIN bestätigte Zuordnung (siehe README)
- Neu: Kesselleistung, Brennerstarts, Brennraumtemperatur (Thermocontrol, Ist/gefiltert), Abgas, Kessel Soll/Ist,
  Vorlauf Soll/Ist, Mischer, Heizkreispumpe, Warmwasser Ist/Soll/Ladung, Anforderungen an den Kessel, Puffer unten
- Broadcasts nach Absender unterschieden
- Entfernt: Originalzuordnung des Feuerungsautomaten, Displayanzeige, Brenndauer, Fördermenge, Fehlerzeitpunkte, Steuereinheit-Temperatur u. a.

### Weboberfläche / Bedienung
- Neue Seite `/scan` (Statistik, Werteliste, CRC-Analyse) mit Scan-Modus (`?mode=1`) und `?clear=1`
- Captive-Portal 10 Minuten statt 30 Sekunden
- Gespeicherte Passwörter werden auf der Einstellungsseite nicht mehr angezeigt, ein leeres Feld lässt sie unverändert
- Versionsanzeige in Weboberfläche, seriellem Log und Home-Assistant-Geräteinfo
