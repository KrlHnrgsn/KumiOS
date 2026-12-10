# Installationsanleitung

> Gilt für **KumiOS 1.1.0**. Diese Anleitung wird mit jeder neuen Version angepasst – welche Version du hast,
> steht auf dem Gerät unter *Einstellungen → Über KumiOS* und in der Weboberfläche unter *System*.
> Was sich geändert hat, steht im [CHANGELOG](../CHANGELOG.md).

Inhalt

1. [Was du brauchst](#1-was-du-brauchst)
2. [Weg A: Installer im Browser (alle Betriebssysteme)](#2-weg-a-installer-im-browser-alle-betriebssysteme)
3. [Weg B: Kommandozeile auf macOS und Linux](#3-weg-b-kommandozeile-auf-macos-und-linux)
4. [Weg C: Selbst bauen](#4-weg-c-selbst-bauen)
5. [Nach der Installation: Ersteinrichtung](#5-nach-der-installation-ersteinrichtung)
6. [Aktualisieren](#6-aktualisieren)
7. [Sichern, zurückspielen, zurück zum Original](#7-sichern-zurückspielen-zurück-zum-original)
8. [Fehlerbehebung](#8-fehlerbehebung)

---

## 1. Was du brauchst

| | |
|---|---|
| **Gerät** | Kumiki bzw. Hosyond/LCDwiki **ES3C35P** (ESP32-S3 N16R8, 3,5″-Display 320 × 480 mit ST77922). Baugleiche Platinen mit identischer Belegung funktionieren ebenfalls. |
| **Kabel** | USB-C-**Datenkabel**. Reine Ladekabel übertragen keine Daten – das ist die häufigste Fehlerquelle. |
| **Computer** | Für Weg A: Windows, macOS, Linux oder ChromeOS mit **Google Chrome** oder **Microsoft Edge** (Desktop-Version). Für Weg B: macOS oder Linux mit Python 3.9 oder neuer. |
| **WLAN** | 2,4-GHz-Netz (der ESP32-S3 unterstützt kein 5 GHz). Ohne WLAN läuft KumiOS auch – nur Internet-Widgets, Uhrzeit-Synchronisation und die Weboberfläche fehlen dann. |

Treiber sind nicht nötig: Der ESP32-S3 meldet sich über sein eingebautes USB als „USB JTAG/serial debug unit“.

> **Wichtig:** KumiOS ersetzt die vorhandene Firmware. Wenn du jemals zum Original-Kumiki zurückwillst,
> lege bei der ersten Installation eine **Sicherung** an (beide Wege bieten das an).

---

## 2. Weg A: Installer im Browser (alle Betriebssysteme)

Der Installer ist **eine einzige HTML-Datei**, die Firmware, Flash-Werkzeug und alle Widgets enthält. Er braucht keine
Installation und keine Internetverbindung.

### Installer herunterladen

- Auf GitHub im Ordner [`firmware/dist/`](../firmware/dist/) die Datei **`KumiOS-Installer.html`** öffnen und rechts oben
  auf **„Download raw file“** klicken.
- Oder das ganze Repository als ZIP laden (*Code → Download ZIP*) und die Datei dort öffnen.

> Öffne genau `firmware/dist/KumiOS-Installer.html` – **nicht** `tools/installer_vorlage.html.in`. Die Vorlage ist nur
> die Bauvorlage ohne Firmware und sagt dir das auch, wenn du sie versehentlich öffnest.

### Installieren

1. **Datei öffnen** – per Doppelklick, falls Chrome/Edge dein Standardbrowser ist, sonst die Datei in ein Chrome- oder
   Edge-Fenster ziehen. Safari und Firefox können nicht auf USB-Geräte zugreifen; der Installer weist darauf hin.
2. **Gerät verbinden** – Kumiki per USB-C anschließen, auf **„Gerät auswählen“** klicken und im Fenster den Eintrag
   (meist „USB JTAG/serial debug unit“) wählen. Erscheint nichts: **„Alle Anschlüsse zeigen“**, anderes Kabel oder
   [Download-Modus](#download-modus-erzwingen).
3. **Art der Installation wählen**
   - **Neu installieren** – löscht das Gerät vollständig. Für die erste Installation und bei Problemen.
   - **Aktualisieren** – erneuert nur die Software; WLAN, Einstellungen und Widgets bleiben.
   - **Vorher Sicherung herunterladen** – liest den kompletten Speicher (16 MB, etwa 3 Minuten) und speichert ihn in
     deinem Downloads-Ordner. Bei der ersten Installation dringend empfohlen.
4. **Widgets auswählen** – alle Beispiel-Widgets sind enthalten; „Alle“/„Keine“ oder einzeln anhaken. Eigene Widgets
   als ZIP in das Feld ziehen.
5. **WLAN (optional)** – Netzwerkname und Passwort eintragen. Leer lassen, wenn du das WLAN lieber am Gerät per
   QR-Code einrichtest.
6. **„KumiOS installieren“** – der Fortschritt wird Schritt für Schritt angezeigt: Verbinden, Sicherung, Löschen,
   Schreiben, Neustart, Einrichten von Widgets und WLAN.
7. **USB-Kabel kurz abziehen und wieder einstecken**, sobald der Installer fertig ist (siehe [Display bleibt schwarz](#display-bleibt-schwarz)).

Sollte das Einrichten der Widgets nach dem Neustart nicht klappen, bietet der Installer **„Erneut verbinden, um Widgets
zu installieren“** an – dann das Gerät noch einmal auswählen.

---

## 3. Weg B: Kommandozeile auf macOS und Linux

Repository herunterladen (`git clone` oder *Code → Download ZIP*) und im Terminal in den Ordner wechseln.

```bash
./kumi flash
```

Beim ersten Aufruf richtet `kumi` sich selbst ein: Es legt eine Python-Umgebung in `.venv` an und installiert
`esptool`, `pyserial`, `pillow` und `lupa` (etwa eine Minute). Danach sucht es das Gerät automatisch.

Bei der **Erstinstallation** fragt es:

- ob die aktuelle Firmware **gesichert** werden soll (landet in `backups/`, dauert 2–4 Minuten),
- ob das Gerät **vorher komplett gelöscht** werden soll (empfohlen).

Danach das **USB-Kabel kurz abziehen und wieder einstecken**.

Auf dem Mac geht es auch ohne Terminal: im Finder **`KumiOS installieren.command`** doppelklicken. Fragt macOS beim
ersten Mal nach, ob die Datei geöffnet werden darf: Rechtsklick → *Öffnen*.

### Nützliche Optionen

| Befehl | Wirkung |
|---|---|
| `./kumi flash --clean` | vorher alles löschen (WLAN, Einstellungen, Widgets) |
| `./kumi flash --no-backup` | nicht nach einer Sicherung fragen |
| `./kumi flash --widgets arbeitszeit,wetter` | Widgets gleich mit installieren (`all` = alle, `ask` = Auswahlliste) |
| `./kumi flash --wifi "MeinWLAN" --wifi-pass "…"` | WLAN gleich mit einrichten |
| `./kumi flash --port /dev/ttyACM0` | bestimmten Anschluss verwenden |
| `./kumi flash --build` | vorher aus dem Quellcode bauen (siehe Weg C) |
| `./kumi doctor` | prüft Python, Werkzeuge und angeschlossene Geräte |

Unter **Linux** braucht dein Benutzer Zugriff auf serielle Geräte, meist über die Gruppe `dialout`
(`sudo usermod -aG dialout $USER`, danach ab- und wieder anmelden).

---

## 4. Weg C: Selbst bauen

Für Änderungen an der Firmware oder der Weboberfläche.

```bash
./kumi build            # installiert PlatformIO beim ersten Mal in .venv und baut die Firmware
./kumi flash            # spielt die frisch gebaute Firmware per USB auf
./kumi ota              # … oder über WLAN (Gerät muss bereits KumiOS haben)
```

`./kumi build` erzeugt in `firmware/dist/`:

| Datei | Zweck |
|---|---|
| `kumios-full.bin` | komplettes Abbild ab Adresse `0x0` (Bootloader, Partitionstabelle, App) für USB |
| `kumios-update.bin` | nur die App, für Updates über WLAN |
| `parts/` | Bootloader, Partitionstabelle und `boot_app0` einzeln (für Updates, die die Daten behalten) |
| `KumiOS-Installer.html` | der portable Installer mit allen Widgets aus `widgets/examples/` |

Der erste Build lädt die ESP32-Toolchain (pioarduino, Arduino-ESP32 4.0 / ESP-IDF) und dauert einige Minuten; danach
geht es in Sekunden. Details zum Aufbau stehen in [ENTWICKLUNG.md](ENTWICKLUNG.md).

Ohne `kumi` geht es auch direkt mit esptool:

```bash
# Neuinstallation (löscht alles):
esptool --chip esp32s3 --baud 921600 write-flash 0x0 firmware/dist/kumios-full.bin
# Update (Einstellungen und Widgets bleiben):
esptool --chip esp32s3 --baud 921600 write-flash \
  0x0 firmware/dist/parts/bootloader.bin 0x8000 firmware/dist/parts/partitions.bin \
  0xe000 firmware/dist/parts/boot_app0.bin 0x10000 firmware/dist/kumios-update.bin
```

---

## 5. Nach der Installation: Ersteinrichtung

1. **Neu einstecken.** Nach dem ersten Flashen das USB-Kabel kurz abziehen und wieder einstecken.
2. **WLAN verbinden.** Wurde kein WLAN mitgegeben, zeigt das Display „Hallo!“ und einen **QR-Code**.
   - Handykamera auf den QR-Code richten → das Handy verbindet sich mit dem Einrichtungs-WLAN `KumiOS-XXXX`.
     Netzwerkname und Passwort stehen auch als Text darunter. Das Passwort ist zufällig und gilt nur für dieses Gerät.
   - Die Einrichtungsseite öffnet sich von selbst (sonst im Browser `http://192.168.4.1` aufrufen).
   - Dein WLAN auswählen, Passwort eingeben, speichern.
   - Ohne WLAN: am Display auf **„Später einrichten“** tippen. Nachholen lässt sich das jederzeit unter *Einstellungen → WLAN*.
3. **Geräteseite öffnen.** Das Display zeigt danach seine Adresse, normalerweise **`http://kumios.local`** (oder die
   IP-Adresse, die auch unter *Einstellungen → WLAN* steht). Dort richtest du alles Weitere bequem im Browser ein.
4. **Passwort setzen (empfohlen).** Die Geräteseite ist im Heimnetz zunächst ohne Passwort erreichbar. Unter
   *Einstellungen → Passwort für die Geräteseite* ein Passwort vergeben (Benutzername: `kumi`).
5. **Widgets.** Unter *Widgets* lassen sich Beispiel-Widgets mit einem Klick nachinstallieren, eigene ZIPs hochladen
   und Einstellungen eintragen. Widgets mit Internetzugriff, Mikrofon oder Lautsprecher müssen einmal **freigegeben**
   werden (auf dem Display antippen oder im Browser *Zugriffe erlauben*).

Wie das Gerät bedient wird, steht in der [Bedienungsanleitung](BEDIENUNG.md).

---

## 6. Aktualisieren

Ein Update behält WLAN, Einstellungen, Widgets und Widget-Daten (z. B. gespeicherte Arbeitszeiten).

| Weg | So geht's |
|---|---|
| **Weboberfläche** | *System → Firmware-Update über WLAN* → `firmware/dist/kumios-update.bin` auswählen → *Update installieren*. Das Gerät startet danach neu. |
| **Installer** | neue `KumiOS-Installer.html` öffnen → **Aktualisieren** wählen. Damit lassen sich auch neue Widget-Versionen einspielen. |
| **Kommandozeile** | `./kumi ota` (über WLAN, `--host <IP>` falls `kumios.local` nicht gefunden wird) oder `./kumi flash` (über USB). |

Beispiel-Widgets einzeln aktualisieren: in der Weboberfläche unter *Widgets* neu installieren oder
`./kumi widget install widgets/examples/<name>`. Die Einstellungen und gespeicherten Daten des Widgets bleiben erhalten.

> Nach einem Update **per USB** das Kabel einmal kurz abziehen und wieder einstecken. Nach einem Update über WLAN ist das nicht nötig.

**Von 1.0 auf 1.1:** Die Podcast-Liste im Radio braucht Firmware **und** Widget in der neuen Version. Nach dem
Firmware-Update daher das Radio-Widget (2.0.0) neu installieren und – falls gewünscht – das neue Widget **Spotify**
hinzufügen: im Installer unter **Aktualisieren** beide anhaken, oder in der Weboberfläche unter *Widgets → Beispiele*,
oder per `./kumi widget install widgets/examples/radio` bzw. `widgets/examples/spotify`. Sender, Lautstärke und
Einstellungen des Radios bleiben erhalten.

---

## 7. Sichern, zurückspielen, zurück zum Original

| Aufgabe | Installer | Kommandozeile |
|---|---|---|
| Komplette Sicherung (16 MB) | *Vorher Sicherung herunterladen* | `./kumi backup [datei.bin]` → landet in `backups/` |
| Sicherung zurückspielen | – | `./kumi restore backups/<sicherung>.bin` |
| Zurück zum Original-Kumiki | – | `./kumi restore` mit der Sicherung von der Erstinstallation, oder den offiziellen Kumiki-Installer verwenden |

Eine Sicherung enthält den gesamten Flash-Speicher einschließlich WLAN-Zugangsdaten – gib sie nicht weiter.
KumiOS selbst enthält keine Kumiki-Firmware; ohne eigene Sicherung kommst du nur über den offiziellen Weg des Herstellers zurück.

**Werkseinstellungen:** *Einstellungen → System → Auf Werkseinstellungen zurücksetzen* am Gerät oder *System →
Werkseinstellungen* im Browser. Löscht WLAN, Einstellungen und alle Widgets; KumiOS selbst bleibt installiert.

---

## 8. Fehlerbehebung

### Display bleibt schwarz

Der Reset des Display-Controllers hängt an der Stromversorgung. Nach einem Firmwarewechsel per USB daher das
**Kabel abziehen, etwa 10 Sekunden warten, wieder einstecken**. Seit 1.0.0 setzt KumiOS das Panel beim Start zusätzlich
per Software zurück und prüft es im Betrieb alle 3 Sekunden, sodass das im Alltag nicht mehr vorkommen sollte.

### Kein Gerät gefunden

1. Anderes USB-C-Kabel (Datenkabel) und einen anderen USB-Anschluss probieren, keinen USB-Hub.
2. Im Installer **„Alle Anschlüsse zeigen“** verwenden.
3. Andere Programme schließen, die den Anschluss belegen (serieller Monitor, Arduino IDE, eine zweite Installer-Seite).

### Download-Modus erzwingen

**BOOT** gedrückt halten, **RESET** kurz drücken, **BOOT** loslassen. Das Gerät wartet dann auf die Installation;
anschließend erneut „Gerät auswählen“ bzw. `./kumi flash`. Nach dem Flashen einmal neu einstecken.

### Chrome zeigt kein Auswahlfenster

Der Zugriff auf serielle Anschlüsse ist gesperrt. In Chrome `chrome://settings/content/serialPorts` öffnen und
**„Websites dürfen nach Zugriff fragen“** wählen, dann den Installer neu laden. In Firmen-Umgebungen können Richtlinien
den Zugriff verbieten.

### Installer reagiert nicht / Knöpfe ohne Funktion

- Prüfe, dass du `firmware/dist/KumiOS-Installer.html` geöffnet hast und nicht die Vorlage aus `tools/`.
- Die Datei vollständig herunterladen (auf GitHub *Download raw file*, nicht die Vorschauseite speichern).
- Chrome oder Edge aktualisieren. Der Installer zeigt oben eine Meldung, wenn sein Skript nicht starten konnte.

### `kumios.local` wird nicht gefunden

Manche Netzwerke und ältere Android-Geräte unterstützen mDNS nicht. Die IP-Adresse steht auf dem Gerät unter
*Einstellungen → WLAN*. Für die Kommandozeile: `--host <IP>` oder `export KUMIOS_HOST=<IP>`.

### WLAN verbindet sich nicht

- Nur **2,4 GHz** wird unterstützt; Netze, die 2,4 und 5 GHz unter einem Namen anbieten, funktionieren in der Regel.
- Passwort prüfen. Kommt 40 Sekunden lang keine Verbindung zustande, öffnet KumiOS zusätzlich wieder das Einrichtungs-WLAN `KumiOS-XXXX`. Neue Zugangsdaten gibst du am Gerät unter *Einstellungen → WLAN* ein (dort erscheint der QR-Code erneut).

### Gerät startet ständig neu oder hängt

**BOOT** beim Einstecken gedrückt halten → **abgesicherter Modus** (es starten keine Widgets). Dann das verdächtige Widget
in der Weboberfläche deaktivieren oder löschen. Nach drei Abstürzen in Folge wechselt KumiOS selbst in diesen Modus.
Hilft das nicht: neu installieren mit **Neu installieren** bzw. `./kumi flash --clean`.

### Widget zeigt „Freigabe nötig“

Widgets mit Internetzugriff, Mikrofon oder Lautsprecher müssen einmal freigegeben werden: auf dem Display antippen oder
im Browser *Widgets → Einstellungen → Zugriffe erlauben*.

### Widgets „Radio“ oder „Timer“ fehlen

Sie erscheinen nur, wenn ein Lautsprecher erkannt wurde. Unter *Einstellungen → Ton → Lautsprecher* lässt sich die
Erkennung wiederholen oder der Lautsprecher fest auf „Vorhanden“ stellen.
