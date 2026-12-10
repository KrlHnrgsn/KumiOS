#pragma once
// AirPlay-Empfänger (AirPlay 1 / RAOP): Der Kumiki erscheint auf iPhone, iPad und Mac als AirPlay-Lautsprecher.
// Ton aus jeder App (z. B. Spotify, Musik, Podcasts) kommt dann aus dem eingebauten Lautsprecher.
// Ablauf: RTSP (TCP 5000) zum Aushandeln, Audio als RTP über UDP, AES-128-verschlüsselt, Apple Lossless (ALAC).
#include <Arduino.h>

namespace airplay {
struct Info {
  bool connected = false;  // ein Sender ist verbunden
  bool playing = false;    // Ton läuft
  String sender;           // Name des Geräts (wenn bekannt)
  String title, artist;    // Titel und Interpret (wenn der Sender sie mitschickt)
  uint8_t volume = 100;    // Lautstärke des Senders 0..100
  uint32_t packets = 0, lost = 0, bad = 0, resent = 0;  // Statistik der laufenden Sitzung (Fehlersuche)
};

void begin();          // Aufgaben starten (einmal beim Start)
void stop();           // laufende Verbindung beenden (z. B. wenn das Radio startet)
bool enabled();
void setEnabled(bool on);  // AirPlay ein/aus (Einstellung, sofort wirksam)
Info info();
uint32_t changes();    // Zähler: erhöht sich bei jeder Änderung (für Anzeige/Ereignisse)
}  // namespace airplay
