# MES-WiFi 1.0.0 – Windhager BioWIN / MES am LON-Bus

Angepasste Firmware für einen ESP32 an einer **Windhager-MES-Regelung**. Er liest die Betriebswerte
des Pelletkessels **BioWIN** und der MES-Module über den LON-Bus und meldet sie per
**MQTT-Discovery an Home Assistant**.

| | |
|---|---|
| Version | **1.0.0** vom 30.11.2026 (`include/Version.h`) |
| Anlage | Windhager BioWIN Exklusiv BWE 150 (15 kW, Baujahr 2006), Regelung MES mit LON-Bus, Heizkreismodul UML C1, Puffer-/Kesselmodul BUL C1 |
| Basis | [g3gg0/MESWiFi](https://github.com/g3gg0/MESWiFi), Commit `af7887d` |
| Änderungen | siehe [CHANGELOG.md](CHANGELOG.md) und Abschnitt „Änderungen gegenüber g3gg0/MESWiFi“ |

---

## Funktion

Feuerungsautomat, MES-Module und Bedienteile tauschen ihre Werte über einen LON-Bus aus
(LonTalk, ca. 78 kbit/s, differentielle Manchester-Codierung auf EIA-485-Pegeln). Der ESP32

1. **liest den Bus mit** und wertet Broadcasts der Module aus (Außentemperatur, Puffer unten, Anforderungen an den Kessel, Warmwasser-Soll, Fehlercode),
2. **fragt Netzwerkvariablen ab**, die nicht von selbst gesendet werden: reihum alle 2,5 s ein Wert, 16 Werte, also ein vollständiger Durchlauf in ca. 40 s,
3. **veröffentlicht alles per MQTT**. Die Sensoren legen sich in Home Assistant automatisch als Gerät **„MES-WiFi“** an.

### Was er auf den Bus sendet
Ausschließlich **NV-Leseanfragen** (Network Variable Fetch). `lon_write()` prüft jedes Telegramm
gegen dieses Muster und verwirft alles andere (Zähler `lon_tx_blocked`, Meldung im seriellen Log).
Damit sind auch die im Original vorhandene Sollwertvorgabe und der UDP-Eingang wirkungslos.
Die Firmware verstellt keine Parameter an Kessel oder Regelung.

Zusätzlich schickt der ESP32 die empfangenen Telegramme und eine Statistik als UDP-Broadcast (Port 3333) ins eigene Netzwerk,
wie im Original. Auf den LON-Bus hat das keinen Einfluss.

### Anlage

> **Hinweis:** Entwickelt und getestet nur an einem **Windhager BioWIN Exklusiv BWE 150**
> (15 kW, Baujahr 2006, Regelung MES mit LON-Bus, Heizkreismodul UML C1).
> Bei anderen Modellen, Baujahren, Leistungen oder Softwareständen können Adressen und Wertnummern abweichen.
> Dann zuerst nur mitlesen und die Werte über `/scan` prüfen.

| Komponente | Details |
|---|---|
| Kessel | **Windhager BioWIN Exklusiv BWE 150**, 15 kW, Baujahr 2006, Saugsystem, Bedienteil InfoWIN, Software Feuerungsautomat 3.5 / Anzeigemodul 2.5 |
| MES-Module | BUL C1 (Puffer/Kessel), UML C1 (ein Heizkreis mit Mischer, Warmwasser) |
| Raumgerät | Bedienmodul FB 5210 |
| LON-Adressen | 10 = UML C1, 45 = BUL C1, 60 = Feuerungsautomat, 90 = vermutlich InfoWIN, 127 = ESP32 |

---

## Werte

Alle Werte wurden am FB 5210 bzw. am InfoWIN gegengeprüft (29./30.11.2026).
MQTT-Topics: `feeds/float/<client>/<ID>` bzw. `feeds/integer/<client>/<ID>`, Client-Name ab Werk `MES-WiFi`.

### Broadcasts (mitgelesen)

| Absender | Selektor | ID | Name in HA | Umrechnung | Einheit |
|---|---|---|---|---|---|
| UML C1 | 0x000 | `temp-aussen` | Temperatur Aussen | int16 / 100 | °C |
| UML C1 | 0x010 | `temp-vorlauf-soll-hk` | Kessel-Anforderung Heizkreis (= Vorlauf-Soll + Überhöhung) | int16 / 100 | °C |
| UML C1 | 0x012 | `temp-vorlauf-soll-ww` | Kessel-Anforderung Warmwasser | int16 / 100 | °C |
| UML C1 | 0x072 | `temp-soll-ww` | Temperatur Warmwasser soll | int16 / 100 | °C |
| alle | 0x101 | `fehlercode` | Fehlercode (Zuordnung aus dem Original, bisher immer 0) | uint16 | – |
| BUL C1 (45) | 0x110 | `temp-puffer-unten` | Temperatur Puffer unten (BUL-Fühler) | int16 / 100 | °C |

Hinweis: Das FB 5210 zeigt den BUL-Speicherfühler unter „Kessel“ an. Die echte Kesseltemperatur liefert nur der Feuerungsautomat.

### Abfragen (aktiv)

| Gerät | NV | ID | Name in HA | Umrechnung | Einheit |
|---|---|---|---|---|---|
| UML C1 (10) | 0x1B | `temp-speicher` | Temperatur Warmwasser | int16 / 100 | °C |
| UML C1 (10) | 0x1E | `ww-ladeventil` | Warmwasser-Ladung | uint8 / 2 | % |
| UML C1 (10) | 0x24 | `fbh-pumpe` | Heizkreispumpe | uint8 / 2 | % |
| UML C1 (10) | 0x23 | `temp-vorlauf-ist` | Temperatur Vorlauf | int16 / 100 | °C |
| UML C1 (10) | 0x22 | `temp-vorlauf-soll` | Temperatur Vorlauf soll | int16 / 100 | °C |
| UML C1 (10) | 0x25 | `hk-mischer` | Mischer Heizkreis (Stellsignal), −100 = zu … +100 = auf | int16 / 200 | % |
| UML C1 (10) | 0x2C | `temp-raum` | Temperatur Raum (Bedienmodul) | int16 / 100 | °C |
| FA (60) | 0x23 | `temp-kessel-soll` | Temperatur Kessel soll (0 = Brenner nicht angefordert) | int16 / 100 | °C |
| FA (60) | 0x1B | `betriebsstunden` | Betriebsstunden | uint16 | h |
| FA (60) | 0x12 | `pellets-gesamt` | Pelletverbrauch gesamt | uint16 × 10 | kg |
| FA (60) | 0x24 | `temp-kessel` | Temperatur Kessel | int16 / 100 | °C |
| FA (60) | 0x27 | `temp-abgas` | Temperatur Abgas | uint16 / 10 − 273,15 | °C |
| FA (60) | 0x15 | `leistung` | Kesselleistung (200 = 100 %, hier 15 kW) | uint8 / 2 | % |
| FA (60) | 0x1C | `brennerstarts` | Brennerstarts | uint16 | – |
| FA (60) | 0x20 | `fa-0x20` | Brennraumtemperatur (Thermocontrol) | uint16 / 10 − 273,15 | °C |
| FA (60) | 0x22 | `fa-0x22` | Brennraumtemperatur gefiltert (Thermocontrol) | uint16 / 10 − 273,15 | °C |

Zur Brennraumtemperatur: Laut BioWIN-Anleitung sitzt im Brennraum nur ein Fühler, der Thermocontrol-Fühler
hinter der Umlenkplatte (Störmeldungen AL 078 / AL 128). Messwerte: Ruhe ≈ Heizraumtemperatur, 37 % ≈ 307 °C,
74 % ≈ 466 °C, 100 % ≈ 537 °C. 0x22 verläuft fast gleich wie 0x20, aber leicht verzögert (vermutlich geglättet).
Am InfoWIN wird der Wert nicht angezeigt.

### Diagnose

| ID | Name in HA |
|---|---|
| `rx-count` | Botschaftszähler Rx |
| `rx-crc` | Botschaftszähler Rx CRC-Fehler |
| `rssi` | WiFi RSSI |
| `error` | Error message |
| `ota` | Enable OTA (Taster) |

Firmware-Version und Modell stehen in der Geräteinfo von Home Assistant.

---

## Hardware

### Teile

| Bauteil | Details |
|---|---|
| Mikrocontroller | ESP32-WROOM-32 DevKitC (PlatformIO-Board `esp32dev`), am besten Variante 32U mit externer Antenne |
| Pegelwandler | MAX485-Modul, 5-V-Typ. Hier: DollaTek „5V MAX485 / RS485 Modul“, Stiftleiste RO · RE · DE · DI und VCC · B · A · GND, dazu Schraubklemme A/B |
| Widerstände | 4 × 4,7 kΩ: drei für den Spannungsteiler an RO, einer als Pull-down an DE |
| Kondensator | 100 µF Elko zwischen 5 V und GND, nah am Modul |
| Netzteil | 5-V-USB-Netzteil für den ESP32 |

Module vom Typ „TTL485 V2.0“ meiden: Damit lag die CRC-Fehlerquote bei rund 10 %.

### Warum ein RS-485-Modul?
LON ist ein Protokoll. Die MES-Module übertragen es auf EIA-485-Pegeln, aber **Manchester-codiert, nicht als UART**.
Der MAX485 ist deshalb nur Pegelwandler; die Dekodierung erledigt die Firmware mit der RMT-Einheit des ESP32.
Gemessen an dieser Anlage: LON+ und LON− jeweils ca. 2,3 V gegen GND, also im Gleichtaktbereich des MAX485 (−7 … +12 V).

### Modul vorbereiten
1. **Abschlusswiderstand des Moduls auslöten:** R7 mit Aufdruck „121“ (120 Ω) neben der Schraubklemme.
   Vorher misst man zwischen A und B ca. 120 Ω, danach einige kΩ (hier ca. 30 kΩ). Die übrigen Widerstände bleiben.
2. **Den Busabschluss der Anlage nicht entfernen.** Der 220-Ω-Widerstand zwischen Klemme 12 und 13 am UML C1 bleibt.
   Eingebaut misst man deshalb zwischen A und B ca. 120 Ω.
3. **Vor dem Anklemmen messen:** Bei eingeschaltetem Kessel Klemme 12 und 13 jeweils gegen Klemme 11 messen.
   Beide Werte müssen deutlich unter 12 V liegen.

### Verdrahtung

Angeschlossen wird an der Klemmleiste des **UML C1**, nicht am Bedienteil FB 5210 (dort läuft ein anderer Bus).
Nur stromlos anklemmen. A/B an Schraubklemme und Stiftleiste sind intern verbunden, nur eins davon benutzen.

**Bus → Modul**

| UML C1 | Modul |
|---|---|
| Klemme 11 (GND) | GND |
| Klemme 12 (LON+) | A |
| Klemme 13 (LON−) | B |

**Modul → ESP32**

| Modul | ESP32 | Hinweis |
|---|---|---|
| VCC | 5V | Spannung am Modul vor dem Anschließen messen |
| GND | GND | |
| RO | GPIO35 über Spannungsteiler | 5-V-Ausgang, nie direkt anschließen |
| RE | GND | Empfänger dauerhaft an |
| DI | GPIO25 | Sendedaten |
| DE | GPIO26, dazu 4,7 kΩ von GPIO26 nach GND | Sendefreigabe; der Pull-down hält den Treiber beim Booten und Reset aus |

**Spannungsteiler an RO** (5 V → ca. 3,3 V):

```
RO ──[4,7 kΩ]──┬── GPIO35
               └──[4,7 kΩ]──[4,7 kΩ]── GND
```

**Gesamtschaltung**

```
                      ┌──────────────┐
UML C1 Kl. 12 (LON+) ─┤ A         RO ├──[4,7k]──┬─ GPIO35
UML C1 Kl. 13 (LON−) ─┤ B            │          └─[4,7k]─[4,7k]─ GND
UML C1 Kl. 11 (GND)  ─┤ GND       RE ├─ GND
                      │           DE ├─ GPIO26 ──[4,7k]── GND
           ESP32 5V  ─┤ VCC       DI ├─ GPIO25
                      └──────────────┘
           100 µF zwischen 5V und GND, nah am Modul
```

### Belegte GPIOs der Firmware

| GPIO | Funktion | Quelle |
|---|---|---|
| 35 | LON Empfang (RO) | `include/LON.h` (`LON_RX`) |
| 25 | LON Senden (DI) | `include/LON.h` (`LON_TX`) |
| 26 | LON Sendefreigabe (DE) | `include/LON.h` (`LON_TX_EN`) |
| 27 | Status-LED (WS2812/NeoPixel) | `src/LED.ino` |
| 14 / 12 | Relais 1 / 2 (Original-Funktion, hier unbenutzt; schalten beim Start kurz für 2 bzw. 5 s ein) | `src/Relays.ino` |
| 33 / 32 | OneWire extern (Original-Funktion, hier unbenutzt) | `src/OneWire.ino` |
| 13 | OneWire intern, Temperaturfühler (Original-Funktion, hier unbenutzt) | `src/OneWire.ino` |

Auf GPIO 12, 13, 14, 27, 32 und 33 nichts anderes anschließen. GPIO35 ist auf dem DevKitC der 6. Pin von oben
auf der Seite mit EN, GPIO34 ist der 5. Pin.

### Hinweise
- RE und DE **nicht** brücken: RE bleibt fest auf GND, DE wird von GPIO26 geschaltet.
- 230-V-Leitungen im Kessel getrennt von Bus- und Fühlerleitungen führen.
- Zur Wartung des Kessels den ESP32 abklemmen.

### Inbetriebnahme in zwei Stufen
1. **Nur mitlesen:** DE und DI fest auf GND, damit kann der ESP32 physisch nicht senden. Auf `/scan` die CRC-Fehler prüfen,
   Ziel unter 5 %. Kontrollieren, ob das FB 5210 weiter Außentemperatur und Vorlauf-Soll zeigt und die Heizkurve normal regelt.
   In dieser Stufe kommen nur die Broadcasts an.
2. **Abfragen aktivieren:** DI an GPIO25, DE an GPIO26 mit Pull-down. Jetzt kommen alle Werte. Zur Kontrolle müssen die
   Betriebsstunden zum InfoWIN passen.

Ergebnis an dieser Anlage: CRC-Fehler ca. 0,5 %, die verbleibenden Fehler sind kurze Bruchstücke.

---

## Änderungen gegenüber g3gg0/MESWiFi

Das Original wurde für eine andere Windhager-Anlage geschrieben. Viele Wertnummern passten hier nicht
(z. B. Betriebsstunden 4112 statt ~41.400).

### Build und Plattform
- `board = esp32dev` statt `esp-wrover-kit`, `board_build.flash_mode = dio` statt `qio`
- `platform = espressif32@6.9.0` fest, Bibliotheken fest versioniert: FastLED 3.6.0 (statt ^3.5.0), DallasTemperature 3.11.0
- `build_flags` ohne `!bash -c … git rev-list …`, das unter Windows nicht läuft. Stattdessen feste Version in `include/Version.h`;
  angezeigt in Weboberfläche, seriellem Log (`[i] Firmware: …`) und Home-Assistant-Geräteinfo (Firmware, Modell)
- `#include "Time.h"` in `src/Time.ino` entfernt, damit unter Windows keine eigene `Time.h` die System-`time.h` überdeckt

### LON-Empfang
- **Ein großer RMT-Empfangskanal** (Kanal 0, Speicherblöcke 0–5 = 768 Flanken) statt Umschaltung zwischen zwei kleinen Kanälen A/B,
  damit lange Telegramme nicht abreißen (`src/LON_RMT_Rx.ino`)
- **Rettung versetzter Antworten:** Antworten kommen teils mit verpasstem Kopf und um 1 Bit versetzt an. Die Firmware erkennt sie
  am CRC-Zwischenstand nach dem verlorenen Kopf (`0x72DD` = Feuerungsautomat, `0x05D8` = UML C1) und wertet sie trotzdem aus,
  auch Antworten mit nur 1 Datenbyte (`lon_recover_fa()` in `src/LON.ino`)
- Längenberechnung korrigiert (`(uint8_t)(bitCount / 8)`), fehlendes `break` im Parser ergänzt
- Negative Temperaturen bei `SNVT_temp_p` werden nicht mehr verworfen, nur noch die Kennungen 0x7FFF/0x8000 („kein Wert“)

### LON-Senden
- Sendekanal auf RMT-Kanal 6 mit 2 Speicherblöcken (6–7), damit er sich nicht mit dem Empfang überschneidet (`src/LON_RMT_Tx.ino`)
- **Sendesperre:** `lon_write()` lässt nur NV-Leseanfragen auf den Bus
- Abfrageintervall 2,5 s statt 0,5 s (1 s ergab ca. 13 % CRC-Fehler)
- UDP-Eingang (Port 3334) leitet keine Telegramme mehr auf den Bus weiter

### Wertezuordnung
- Eigene Tabellen für UML C1 (10), BUL C1 (45) und Feuerungsautomat (60), per Scan ermittelt und am Display bestätigt
- Broadcasts zusätzlich **nach Absender** unterschieden (`nv_selsrc_items`), z. B. 0x110 vom BUL C1 = Puffer unten
- Neue Datentypen: `MES_pellet_10kg` (Pelletverbrauch × 10 kg), `MES_raw100` (Rohwert / 100, als Vorlage für noch unbekannte Werte);
  `SNVT_temp` als Kelvin/10 für Abgas und Brennraum
- Temperaturen mit `state_class: measurement` (Langzeitstatistik in HA), Betriebsstunden und Pelletverbrauch mit `total_increasing`; Brennerstarts und Fehlercode ohne `state_class`
- Entfernt, weil an dieser Anlage falsch oder ohne Funktion: Originalzuordnung des Feuerungsautomaten, Displayanzeige,
  Brenndauer, Fördermenge integriert, letzter Fehlerzeitpunkt, Zeit seit letztem Fehler, Steuereinheit-Temperatur u. a.

### Weboberfläche
- Neue Seite **`/scan`**: Telegramm- und CRC-Statistik, Liste aller empfangenen Werte nach Gerät/Nummer mit Rohdaten,
  Analyse der CRC-Fehler und Zahl der geretteten Antworten
- Scan-Modus (`/scan?mode=1`): fragt beim Feuerungsautomaten (60) die Nummern 0x00–0x3F der Reihe nach ab,
  abwechselnd mit der normalen Werteliste. Standardmäßig aus
- Konfigurations-WLAN (Captive-Portal) bleibt 10 Minuten offen statt 30 Sekunden

---

## Bauen und Flashen

1. Projekt in VS Code mit PlatformIO öffnen
2. Umgebung **`MES-WiFi`** (USB) bauen und hochladen. Meldet der Upload „Wrong boot mode“, beim Verbinden die BOOT-Taste gedrückt halten
3. Alternativ per Netzwerk mit **`MES-WiFi_ota`**: vorher in HA „Enable OTA“ drücken (gilt 10 Minuten, ebenso direkt nach jedem Start) und die IP in `platformio.ini` (`upload_port`) anpassen

### Einrichtung
1. Ohne gespeichertes WLAN öffnet der ESP32 das WLAN **`esp32-config`**. Die Konfigseite liegt unter 192.168.4.1 und ist 10 Minuten erreichbar
2. WLAN, Hostname und MQTT-Broker eintragen. **MQTT-Port auf 1883 ändern**, ab Werk steht 11883 drin. Für MQTT am besten einen eigenen HA-Benutzer ohne Adminrechte anlegen
3. IP-Adresse des ESP32 im Router fest reservieren
4. Das Feld **Update-URL leer lassen** und nie auf „Release“ klicken. Sonst lädt der ESP32 die Original-Firmware von g3gg0 und überschreibt diese Version

## Weboberfläche

| Pfad | Funktion |
|---|---|
| `/` | Status, Version, Einstellungen (WLAN, MQTT). Passwörter werden nicht angezeigt, ein leeres Feld lässt sie unverändert |
| `/scan` | Telegramm-/CRC-Statistik und alle empfangenen Werte |
| `/scan?mode=1` / `/scan?mode=0` | Scan-Modus ein / aus |
| `/scan?clear=1` | Werteliste auf `/scan` leeren |
| `/ota` | OTA-Upload freischalten (wie „Enable OTA“ in HA), danach Upload mit `MES-WiFi_ota` |
| `/reset` | Neustart |

## Hinweis

Privates Projekt, nicht von Windhager unterstützt. Die Firmware sendet nur Leseanfragen auf den Bus.
Nachbau und Nutzung auf eigenes Risiko.
