#include "net.h"
#include <WiFi.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <time.h>
#include "esp_mac.h"
#include "esp_random.h"
#include <Preferences.h>
#include "settings.h"

namespace net {
namespace {
DNSServer s_dns;
bool s_ap = false;
bool s_dnsOn = false;
bool s_mdns = false;
uint32_t s_connectStart = 0;
uint32_t s_lastRetry = 0;
String s_apSsid, s_apPass, s_host;
bool s_scanRunning = false;

String macSuffix() {
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  char b[8];
  snprintf(b, sizeof(b), "%02X%02X", mac[4], mac[5]);
  return String(b);
}

String apPassword() {
  // Zufällig beim ersten Bedarf erzeugt und im NVS gespeichert (Werkseinstellungen erzeugen ein neues).
  // Nicht aus der MAC ableiten: Die wird offen gesendet, und der Quellcode ist öffentlich.
  // Gut abtippbar: nur Kleinbuchstaben/Ziffern ohne Verwechsler (31 Zeichen, 10 Stellen ≈ 50 Bit).
  Preferences p;
  String pw;
  if (p.begin("kumios", false)) {
    pw = p.getString("appw", "");
    if (pw.length() != 10) {
      const char* al = "abcdefghjkmnpqrstuvwxyz23456789";
      char out[11];
      for (int i = 0; i < 10; i++) out[i] = al[esp_random() % 31];
      out[10] = 0;
      pw = out;
      p.putString("appw", pw);
    }
    p.end();
  }
  if (pw.length() != 10) pw = "kumios-setup";  // NVS nicht verfügbar: Einrichtung trotzdem möglich
  return pw;
}

String sanitizeHost(const String& n) {
  String h;
  for (char c : n) {
    if (isalnum((unsigned char)c)) h += (char)tolower(c);
    else if ((c == '-' || c == ' ' || c == '_') && h.length() && h[h.length() - 1] != '-') h += '-';
  }
  while (h.endsWith("-")) h.remove(h.length() - 1);
  if (!h.length()) h = "kumios";
  return h;
}

void onEvent(arduino_event_id_t ev, arduino_event_info_t) {
  if (ev == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
    if (!s_mdns) {
      if (MDNS.begin(s_host.c_str())) {
        MDNS.addService("http", "tcp", 80);
        MDNS.addServiceTxt("http", "tcp", "os", "kumios");
        s_mdns = true;
      }
    }
  }
}
}  // namespace

void applyTimezone() {
  configTzTime(g_settings.tz.c_str(), "pool.ntp.org", "time.cloudflare.com", "time.google.com");
}

void begin() {
  s_host = sanitizeHost(g_settings.deviceName);
  s_apSsid = "KumiOS-" + macSuffix();
  s_apPass = apPassword();
  WiFi.persistent(false);
  WiFi.onEvent(onEvent);
  WiFi.setHostname(s_host.c_str());
  WiFi.setAutoReconnect(true);
  if (g_settings.wifiSsid.length()) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(g_settings.wifiSsid.c_str(), g_settings.wifiPass.c_str());
    s_connectStart = millis();
  } else {
    startAp();
  }
  applyTimezone();
}

void startAp() {
  if (s_ap) return;
  WiFi.mode(g_settings.wifiSsid.length() ? WIFI_AP_STA : WIFI_AP);
  WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1), IPAddress(255, 255, 255, 0));
  WiFi.softAP(s_apSsid.c_str(), s_apPass.c_str());
  s_dns.setErrorReplyCode(DNSReplyCode::NoError);
  s_dnsOn = s_dns.start(53, "*", IPAddress(192, 168, 4, 1));
  s_ap = true;
}

void stopApIfConnected() {
  if (!s_ap || WiFi.status() != WL_CONNECTED) return;
  if (s_dnsOn) s_dns.stop();
  s_dnsOn = false;
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  s_ap = false;
}

void connect(const String& ssid, const String& pass) {
  g_settings.wifiSsid = ssid;
  g_settings.wifiPass = pass;
  g_settings.save();
  if (s_ap) WiFi.mode(WIFI_AP_STA);
  else WiFi.mode(WIFI_STA);
  WiFi.disconnect(false);
  delay(50);
  WiFi.begin(ssid.c_str(), pass.c_str());
  s_connectStart = millis();
}

void loop() {
  if (s_dnsOn) s_dns.processNextRequest();
  uint32_t now = millis();
  // Einrichtungs-Hotspot abschalten, sobald verbunden und niemand mehr daran hängt
  static uint32_t s_apIdleSince = 0;
  if (s_ap && g_settings.setupDone && WiFi.status() == WL_CONNECTED && WiFi.softAPgetStationNum() == 0) {
    if (!s_apIdleSince) s_apIdleSince = now;
    if (now - s_apIdleSince > 60000) stopApIfConnected();
  } else {
    s_apIdleSince = 0;
  }
  if (g_settings.wifiSsid.length() && WiFi.status() != WL_CONNECTED) {
    // Nach 40 s ohne Verbindung den Einrichtungs-Hotspot zusätzlich öffnen
    if (!s_ap && now - s_connectStart > 40000) startAp();
    if (now - s_lastRetry > 30000 && now - s_connectStart > 15000) {
      s_lastRetry = now;
      WiFi.begin(g_settings.wifiSsid.c_str(), g_settings.wifiPass.c_str());
    }
  }
}

bool connected() { return WiFi.status() == WL_CONNECTED; }
bool apActive() { return s_ap; }
String ip() { return connected() ? WiFi.localIP().toString() : String(""); }
String apIp() { return "192.168.4.1"; }
String ssid() { return connected() ? WiFi.SSID() : g_settings.wifiSsid; }
int rssi() { return connected() ? WiFi.RSSI() : 0; }
String apSsid() { return s_apSsid; }
String apPass() { return s_apPass; }
String hostname() { return s_host; }

bool timeValid() {
  time_t t = time(nullptr);
  return t > 1700000000;
}

void startScan() {
  if (s_scanRunning) return;
  if (!s_ap && !connected()) WiFi.mode(WIFI_STA);
  WiFi.scanDelete();
  WiFi.scanNetworks(true, false);
  s_scanRunning = true;
}

String scanResultJson() {
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) return "";
  s_scanRunning = false;
  if (n < 0) return "[]";
  String out = "[";
  int count = 0;
  for (int i = 0; i < n && count < 30; i++) {
    String s = WiFi.SSID(i);
    if (!s.length()) continue;
    bool dup = false;
    for (int j = 0; j < i; j++)
      if (WiFi.SSID(j) == s) { dup = true; break; }
    if (dup) continue;
    s.replace("\\", "\\\\");
    s.replace("\"", "\\\"");
    if (count++) out += ",";
    out += "{\"ssid\":\"" + s + "\",\"rssi\":" + String(WiFi.RSSI(i)) +
           ",\"secure\":" + (WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "false" : "true") + "}";
  }
  out += "]";
  return out;
}

}  // namespace net
