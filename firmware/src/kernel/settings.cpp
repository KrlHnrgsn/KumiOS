#include "settings.h"
#include <Preferences.h>
#include <LittleFS.h>

Settings g_settings;

void Settings::load() {
  Preferences p;
  if (!p.begin("kumios", false)) return;  // read-write: legt den Namensraum beim ersten Start an
  deviceName = p.getString("name", deviceName);
  wifiSsid = p.getString("ssid", "");
  wifiPass = p.getString("pass", "");
  tz = p.getString("tz", tz);
  tzName = p.getString("tzn", tzName);
  accent = p.getString("accent", accent);
  theme = p.getString("theme", theme);
  webPassword = p.getString("webpw", "");
  brightness = p.getUChar("bright", brightness);
  volume = p.getUChar("vol", volume);
  sounds = p.getBool("sounds", sounds);
  airplay = p.getBool("airplay", airplay);
  nightMode = p.getBool("night", nightMode);
  nightFrom = p.getUChar("nfrom", nightFrom);
  nightTo = p.getUChar("nto", nightTo);
  returnMinutes = p.getUChar("ret", returnMinutes);
  clock24 = p.getBool("c24", clock24);
  showSeconds = p.getBool("secs", showSeconds);
  order = p.getString("order", "");
  faceStyle = p.getString("fstyle", faceStyle);
  faceAuto = p.getUChar("fauto", faceAuto);
  faceSet = p.getUShort("fset", faceSet);
  faceMood = p.getString("fmood", faceMood);
  faceWidgets = p.getString("fwid", "");
  faceClock = p.getBool("fclock", faceClock);
  reduceMotion = p.getBool("rmotion", reduceMotion);
  speaker = p.getUChar("spk", speaker);
  setupDone = p.getUChar("setup", 0);
  p.end();
}

void Settings::save() {
  Preferences p;
  if (!p.begin("kumios", false)) return;
  p.putString("name", deviceName);
  p.putString("ssid", wifiSsid);
  p.putString("pass", wifiPass);
  p.putString("tz", tz);
  p.putString("tzn", tzName);
  p.putString("accent", accent);
  p.putString("theme", theme);
  p.putString("webpw", webPassword);
  p.putUChar("bright", brightness);
  p.putUChar("vol", volume);
  p.putBool("sounds", sounds);
  p.putBool("airplay", airplay);
  p.putBool("night", nightMode);
  p.putUChar("nfrom", nightFrom);
  p.putUChar("nto", nightTo);
  p.putUChar("ret", returnMinutes);
  p.putBool("c24", clock24);
  p.putBool("secs", showSeconds);
  p.putString("order", order);
  p.putString("fstyle", faceStyle);
  p.putUChar("fauto", faceAuto);
  p.putUShort("fset", faceSet);
  p.putString("fmood", faceMood);
  p.putString("fwid", faceWidgets);
  p.putBool("fclock", faceClock);
  p.putBool("rmotion", reduceMotion);
  p.putUChar("spk", speaker);
  p.putUChar("setup", setupDone);
  p.end();
}

void Settings::factoryReset() {
  Preferences p;
  if (p.begin("kumios", false)) {
    p.clear();
    p.end();
  }
  LittleFS.format();
}
