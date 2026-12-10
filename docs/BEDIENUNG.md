# Bedienungsanleitung

> Gilt für KumiOS 1.2.0. Installation: [INSTALLATION.md](INSTALLATION.md).

KumiOS besteht aus drei Teilen, die zusammenspielen:

- dem **Gesicht** – der Startseite mit Augen, Uhrzeit und bis zu zwei Widget-Kacheln,
- den **Widget-Seiten** rechts und links vom Gesicht,
- der **Weboberfläche** im Browser (`http://kumios.local`), in der sich alles bequem einstellen lässt.

---

## Gesten

| Geste | Wirkung |
|---|---|
| Wischen links/rechts | zwischen Gesicht und Widget-Seiten wechseln; nach dem letzten Widget geht es wieder zum Gesicht |
| Gesicht antippen | das Gesicht freut sich |
| Finger auf dem Gesicht halten und bewegen | die Augen folgen dem Finger |
| Vom oberen Rand nach unten wischen (oder Gesicht 1 s halten) | **Kontrollzentrum** öffnen |
| Widget-Seite 1 s gedrückt halten | **Aktionen** für dieses Widget: ausblenden, unter den Augen zeigen, Einstellungen, löschen |
| Kachel unter den Augen antippen | öffnet das zugehörige Widget |
| Hoch/runter wischen in einem Widget | blättern (lange Texte, Kacheln, Kalendermonate) |
| In den Einstellungen nach rechts wischen | eine Ebene zurück |

Nach einigen Minuten ohne Berührung kehrt das Display zum Gesicht zurück (einstellbar, auch „nie“).

## Das Gesicht

- **Sechs Stile:** Klassisch, Knopfaugen, Pixel, Minimal, Roboter und Katze.
- **Sieben Stimmungen:** neugierig, froh, fokussiert, schläfrig, erstaunt, skeptisch und verspielt. Die Grundstimmung ist
  „automatisch“; Widgets können kurz eine Stimmung auslösen (der Timer schaut z. B. erstaunt, wenn er klingelt).
- **Automatischer Stilwechsel:** aus, alle 10 Minuten, stündlich oder täglich – mit frei wählbaren Stilen.
- **Unter den Augen:** Uhrzeit und Datum sowie bis zu zwei Widget-Kacheln. Jedes aktive Widget kann dort erscheinen;
  Widgets wie Arbeitszeit, Wetter, Radio oder Timer zeichnen eigene, kompakte Kacheln. Ist die Uhr ausgeblendet,
  werden die Kacheln höher und zeigen mehr.
- **Nachtmodus:** im eingestellten Zeitfenster (Standard 22–7 Uhr) wird gedimmt und das Gesicht wird schläfrig.

Eingestellt wird das unter *Einstellungen → Gesicht* am Gerät oder unter *Einstellungen → Gesicht* im Browser
(mit Vorschau-Galerie).

## Kontrollzentrum

Vom oberen Rand nach unten wischen. Dort liegen Schieberegler für **Helligkeit** und **Lautstärke** sowie Schalter für
**Hell/Dunkel**, **Nachtmodus** und **Töne** und die Wege zu **Widgets** und **Einstellungen**.
Nach oben wischen oder auf den abgedunkelten Bereich tippen schließt es.

## Einstellungen am Gerät

| Bereich | Inhalt |
|---|---|
| **WLAN** | Netzwerk, Signalstärke, IP-Adresse und Adresse der Geräteseite; WLAN neu einrichten (zeigt den Einrichtungs-QR-Code) |
| **Anzeige** | Helligkeit, Design (Hell, Dunkel, Automatisch), Akzent- und Augenfarbe, **Bewegung reduzieren**, Nachtmodus, „Zurück zum Gesicht nach …“ |
| **Ton** | Lautstärke, Systemtöne, Testton, Lautsprecher-Status mit „Erneut prüfen“ und fester Auswahl (automatisch, vorhanden, keiner) |
| **Datum & Uhrzeit** | Zeitzone, 24-Stunden-Format, Sekunden anzeigen |
| **Gesicht** | Stil, automatischer Wechsel, beteiligte Stile, Stimmung, Uhrzeit & Datum und Widgets unter den Augen |
| **Widgets** | alle installierten Widgets; pro Widget: Aktiv, Anzeigen, Unter den Augen zeigen, Zugriffe (Mikrofon, Lautsprecher, Internet) erlauben, Version, Typ, Speicher, Neu starten, Entfernen |
| **Über KumiOS** | Version, Gerätename, Laufzeit, Arbeitsspeicher, PSRAM, Touch- und Audio-Status |
| **System** | Neu starten, Auf Werkseinstellungen zurücksetzen |

**Bewegung reduzieren** schaltet alle Animationen ab: kein Blinzeln und Umherschauen, Seiten, Menüs und Hinweise
erscheinen sofort. Widgets können das abfragen und sich ebenfalls ruhig verhalten.

**Lautsprecher:** Beim Start spielt KumiOS einen kurzen, leisen Ton und hört mit dem eingebauten Mikrofon mit. Wird
ein Lautsprecher erkannt, erscheinen Widgets, die einen brauchen (Radio, Timer). Die Erkennung lässt sich wiederholen
oder fest einstellen.

## AirPlay: Ton vom iPhone, iPad oder Mac

Der Kumiki ist im selben WLAN als **AirPlay-Lautsprecher** sichtbar – unter seinem Gerätenamen (Standard *KumiOS*).
Voraussetzung: Ein Lautsprecher ist angeschlossen.

- **iPhone/iPad:** Kontrollzentrum → AirPlay-Symbol bei der Wiedergabe → *KumiOS*. Oder direkt in der App
  (z. B. Spotify: Geräte-Symbol → *AirPlay oder Bluetooth* → *KumiOS*).
- **Mac:** Kontrollzentrum → *Ton* → *KumiOS*, oder in Spotify/Musik das AirPlay-Symbol.
- Lautstärke stellst du am sendenden Gerät ein; die Systemlautstärke des Kumiki gilt zusätzlich.
- Startest du am Kumiki Radio oder einen Podcast, endet AirPlay – und umgekehrt. Wecker und Timer klingeln trotzdem.
- Ton hat eine Verzögerung von etwa einer Sekunde (wie bei allen AirPlay-Lautsprechern); bei Videos gleicht das
  iPhone/der Mac das Bild automatisch an.
- Ausschalten: Weboberfläche → *Einstellungen → Anzeige & Ton → AirPlay-Lautsprecher*.

## Weboberfläche

Im selben WLAN `http://kumios.local` öffnen (oder die IP-Adresse aus *Einstellungen → WLAN*).

| Bereich | Inhalt |
|---|---|
| **Übersicht** | Live-Bild des Displays, Stimmungen auslösen, Schnelleinstellungen, Karte *Wiedergabe* (Pause, Stopp, Lautstärke), solange Radio, ein Podcast oder AirPlay läuft |
| **Widgets** | Beispiele mit einem Klick installieren, ZIP hochladen (auch aus der Kumiki-Widget-Werkstatt), aktivieren, Reihenfolge ändern, Einstellungen eintragen, Zugriffe freigeben, Protokoll lesen, löschen |
| **Widget-Studio** | eigene Widgets im Browser schreiben: Lua-Editor mit Vorlagen, *Auf Gerät installieren* (⌘S / Strg+S), Live-Protokoll, ZIP-Export, Funktionsreferenz |
| **Einstellungen** | Gesicht, Gerät & Zeit (Name, Zeitzone), Anzeige & Ton (auch *AirPlay-Lautsprecher* ein/aus), WLAN, Sicherheit (Passwort) |
| **System** | Firmware-Update über WLAN, Neustart, Werkseinstellungen, Entwickler-Protokoll |

**Passwort:** Unter *Einstellungen → Sicherheit* lässt sich die Geräteseite schützen (Benutzername `kumi`).
Empfohlen, sobald andere Personen Zugang zu deinem WLAN haben.

**Widget-Einstellungen:** Je nach Widget gibt es Textfelder, Zahlen, Auswahllisten, Schalter, Datumsauswahl,
Geheimnisse (z. B. API-Schlüssel – werden nie im Klartext angezeigt) und Listen mit *＋ Hinzufügen*.
Beim Radio gibt es zusätzlich eine **Suche** nach Sendern und Podcasts mit Hörprobe.

## Widgets verwalten

- **Ausblenden:** Widget bleibt installiert, erscheint aber nicht mehr als Seite (Schalter *Aktiv*).
- **Löschen:** entfernt das Widget samt Einstellungen und gespeicherten Daten.
- **Reihenfolge:** in der Weboberfläche mit den Pfeilen neben jedem Widget.
- **Freigaben:** Widgets, die ins Internet wollen oder Mikrofon/Lautsprecher nutzen, laufen erst nach deiner Freigabe.
  Welche Hosts ein Widget erreichen darf, steht in seiner Beschreibung.
- **Hängt ein Widget**, wird es nach 8 Fehlern in Folge angehalten; Antippen startet es neu.

Was die mitgelieferten Widgets können: [WIDGET-KATALOG.md](WIDGET-KATALOG.md).

## Abgesicherter Modus

**BOOT-Taste beim Einstecken gedrückt halten** – KumiOS startet ohne Widgets. Nach drei Abstürzen in Folge passiert
das automatisch. So lässt sich ein fehlerhaftes Widget in Ruhe deaktivieren oder löschen.
