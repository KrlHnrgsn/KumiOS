// Lua-5.4-Laufzeit für Widgets: Sandbox, Speicher-/Zeitlimit und Geräte-API.
#include "runtime.h"
#include <ArduinoJson.h>
#include <time.h>
#include <math.h>
#include "esp_heap_caps.h"
#include "mbedtls/base64.h"
#include "psa/crypto.h"
#include "esp_random.h"
#include "../config.h"
#include "../ui/ui.h"
#include "../board/audio.h"
#include "../board/stream.h"
#include "../kernel/net.h"
#include "../kernel/settings.h"
#include "http.h"
#include "qrcode.h"
#include "manager.h"

// Die Toolchain definiert LLONG_MAX im C++-Modus nicht – Lua braucht es für 64-Bit-Integer
#include <climits>
#ifndef LLONG_MAX
#define LLONG_MAX __LONG_LONG_MAX__
#define LLONG_MIN (-LLONG_MAX - 1LL)
#endif

extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}

namespace runtime {
namespace {
uint32_t s_nextToken = 1;
uint32_t s_eventStart = 0;
uint32_t s_budget = LUA_EVENT_BUDGET_MS;

Widget* W(lua_State* L) { return *(Widget**)lua_getextraspace(L); }

void* lalloc(void* ud, void* ptr, size_t osize, size_t nsize) {
  Widget* w = (Widget*)ud;
  size_t old = ptr ? osize : 0;
  if (nsize == 0) {
    if (ptr) {
      heap_caps_free(ptr);
      w->mem -= old;
    }
    return nullptr;
  }
  if (w->mem - old + nsize > LUA_MEM_LIMIT) return nullptr;
  void* p = heap_caps_realloc(ptr, nsize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p) p = heap_caps_realloc(ptr, nsize, MALLOC_CAP_8BIT);
  if (!p) return nullptr;
  w->mem = w->mem - old + nsize;
  return p;
}

void hook(lua_State* L, lua_Debug*) {
  if (millis() - s_eventStart > s_budget)
    luaL_error(L, "Rechenzeit überschritten (Endlosschleife?)");
}

int msgh(lua_State* L) {
  const char* m = lua_tostring(L, 1);
  if (!m) m = luaL_tolstring(L, 1, nullptr);
  luaL_traceback(L, L, m, 1);
  return 1;
}

// ---------------- Hilfsfunktionen ----------------
String argStr(lua_State* L, int i) {
  size_t n;
  const char* s = luaL_tolstring(L, i, &n);
  String r(s, n);
  lua_pop(L, 1);
  return r;
}

String utf8Clip(const String& s, size_t maxBytes) {
  if (s.length() <= maxBytes) return s;
  size_t n = maxBytes;
  while (n > 0 && ((uint8_t)s[n] & 0xC0) == 0x80) n--;
  return s.substring(0, n);
}

int fail(lua_State* L, const char* err) {
  lua_pushnil(L);
  lua_pushstring(L, err);
  return 2;
}

color_t toColor(lua_State* L, int idx, color_t def) {
  if (lua_isnoneornil(L, idx)) return def;
  if (lua_type(L, idx) == LUA_TNUMBER) {
    uint32_t v = (uint32_t)lua_tointeger(L, idx);
    return rgb((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
  }
  const char* s = lua_tostring(L, idx);
  if (!s) return def;
  const ui::Theme* t = ui::drawCtx().th ? ui::drawCtx().th : &ui::theme();
  if (*s == '#') return hexColor(s, def);
  struct { const char* n; color_t c; } named[] = {
      {"bg", t->bg},       {"background", t->bg}, {"surface", t->surface}, {"surface2", t->surface2},
      {"border", t->border}, {"text", t->text},   {"muted", t->muted},     {"faint", t->faint},
      {"accent", t->accent}, {"onaccent", t->onAccent}, {"good", t->good}, {"green", t->good},
      {"warn", t->warn},   {"yellow", t->warn},   {"bad", t->bad},         {"red", t->bad},
      {"blue", t->blue},   {"teal", t->teal},     {"gray", t->gray},       {"white", 0xFFFF},
      {"black", 0x0000}};
  for (auto& n : named)
    if (strcasecmp(n.n, s) == 0) return n.c;
  return def;
}

// ---------------- JSON <-> Lua ----------------
void pushJson(lua_State* L, JsonVariantConst v, int depth) {
  if (depth > 40) {
    lua_pushnil(L);
    return;
  }
  if (v.isNull()) lua_pushnil(L);
  else if (v.is<bool>()) lua_pushboolean(L, v.as<bool>());
  else if (v.is<long long>()) lua_pushinteger(L, v.as<long long>());
  else if (v.is<double>()) lua_pushnumber(L, v.as<double>());
  else if (v.is<const char*>()) lua_pushstring(L, v.as<const char*>());
  else if (v.is<JsonArrayConst>()) {
    JsonArrayConst a = v.as<JsonArrayConst>();
    lua_createtable(L, a.size(), 0);
    int i = 1;
    for (JsonVariantConst e : a) {
      pushJson(L, e, depth + 1);
      lua_rawseti(L, -2, i++);
    }
  } else if (v.is<JsonObjectConst>()) {
    JsonObjectConst o = v.as<JsonObjectConst>();
    lua_createtable(L, 0, o.size());
    for (JsonPairConst p : o) {
      pushJson(L, p.value(), depth + 1);
      lua_setfield(L, -2, p.key().c_str());
    }
  } else lua_pushnil(L);
}

void encodeStr(String& out, const char* s, size_t n) {
  out += '"';
  for (size_t i = 0; i < n; i++) {
    unsigned char c = s[i];
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char b[8];
          snprintf(b, sizeof(b), "\\u%04x", c);
          out += b;
        } else out += (char)c;
    }
  }
  out += '"';
}

bool encodeLua(lua_State* L, int idx, String& out, int depth) {
  if (depth > 32) return false;
  idx = lua_absindex(L, idx);
  switch (lua_type(L, idx)) {
    case LUA_TNIL: out += "null"; return true;
    case LUA_TBOOLEAN: out += lua_toboolean(L, idx) ? "true" : "false"; return true;
    case LUA_TNUMBER:
      if (lua_isinteger(L, idx)) out += String((long long)lua_tointeger(L, idx));
      else {
        double d = lua_tonumber(L, idx);
        if (!isfinite(d)) out += "null";
        else {
          char b[32];
          snprintf(b, sizeof(b), "%.14g", d);
          out += b;
        }
      }
      return true;
    case LUA_TSTRING: {
      size_t n;
      const char* s = lua_tolstring(L, idx, &n);
      encodeStr(out, s, n);
      return true;
    }
    case LUA_TTABLE: {
      lua_Integer len = (lua_Integer)lua_rawlen(L, idx);
      // Array, wenn nur Schlüssel 1..n
      bool isArr = true;
      lua_Integer count = 0;
      lua_pushnil(L);
      while (lua_next(L, idx)) {
        count++;
        if (!lua_isinteger(L, -2) || lua_tointeger(L, -2) < 1 || lua_tointeger(L, -2) > len) isArr = false;
        lua_pop(L, 1);
      }
      if (count == 0) {
        out += len == 0 ? "[]" : "{}";
        return true;
      }
      if (isArr && count == len) {
        out += '[';
        for (lua_Integer i = 1; i <= len; i++) {
          if (i > 1) out += ',';
          lua_rawgeti(L, idx, i);
          bool ok = encodeLua(L, -1, out, depth + 1);
          lua_pop(L, 1);
          if (!ok) return false;
        }
        out += ']';
      } else {
        out += '{';
        bool first = true;
        lua_pushnil(L);
        while (lua_next(L, idx)) {
          if (!first) out += ',';
          first = false;
          lua_pushvalue(L, -2);
          size_t kn;
          const char* k = luaL_tolstring(L, -1, &kn);
          encodeStr(out, k, kn);
          lua_pop(L, 2);
          out += ':';
          if (!encodeLua(L, -1, out, depth + 1)) {
            lua_pop(L, 2);
            return false;
          }
          lua_pop(L, 1);
        }
        out += '}';
      }
      return true;
    }
    default: out += "null"; return true;
  }
}

// ---------------- kumiki.* ----------------
int k_show(lua_State* L) {
  Widget* w = W(L);
  w->show = utf8Clip(argStr(L, 1), 96);
  w->view = WView::Show;
  w->dirty = true;
  ui::requestRedraw();
  return 0;
}

int k_text(lua_State* L) {
  Widget* w = W(L);
  w->text = utf8Clip(argStr(L, 1), MAX_TEXT_BYTES);
  w->textSize = (int)luaL_optinteger(L, 2, 2);
  if (w->textSize < 1) w->textSize = 1;
  if (w->textSize > 3) w->textSize = 3;
  w->textPage = (int)luaL_optinteger(L, 3, 1);
  w->view = WView::Text;
  int pages = ui::paginate(*w);
  if (w->textPage > pages) w->textPage = pages;
  if (w->textPage < 1) w->textPage = 1;
  w->dirty = true;
  ui::requestRedraw();
  lua_pushinteger(L, pages);
  return 1;
}

int k_plot(lua_State* L) {
  Widget* w = W(L);
  w->plot.clear();
  if (lua_istable(L, 1)) {
    lua_Integer n = (lua_Integer)lua_rawlen(L, 1);
    if (n > 32) n = 32;
    for (lua_Integer i = 1; i <= n; i++) {
      lua_rawgeti(L, 1, i);
      if (lua_isnumber(L, -1)) w->plot.push_back((float)lua_tonumber(L, -1));
      lua_pop(L, 1);
    }
  }
  if (w->view == WView::Text) ui::paginate(*w);
  w->dirty = true;
  ui::requestRedraw();
  return 0;
}

int k_card(lua_State* L) {
  Widget* w = W(L);
  w->card.clear();
  int n = lua_gettop(L);
  if (n == 1 && lua_istable(L, 1)) {
    lua_Integer len = (lua_Integer)lua_rawlen(L, 1);
    for (lua_Integer i = 1; i <= len && i <= 6; i++) {
      lua_rawgeti(L, 1, i);
      w->card.push_back(utf8Clip(argStr(L, -1), 72));
      lua_pop(L, 1);
    }
  } else {
    for (int i = 1; i <= n && i <= 6; i++) w->card.push_back(utf8Clip(argStr(L, i), 72));
  }
  w->view = WView::Card;
  w->dirty = true;
  ui::requestRedraw();
  return 0;
}

int k_grid(lua_State* L) {
  Widget* w = W(L);
  w->gridTitle = utf8Clip(argStr(L, 1), 48);
  w->grid.clear();
  if (lua_istable(L, 2)) {
    lua_Integer n = (lua_Integer)lua_rawlen(L, 2);
    for (lua_Integer i = 1; i <= n && i <= 12; i++) {
      lua_rawgeti(L, 2, i);
      if (lua_istable(L, -1)) {
        WTile t;
        String* f[5] = {&t.color, &t.title, &t.status, &t.context, &t.ident};
        for (int k = 0; k < 5; k++) {
          lua_rawgeti(L, -1, k + 1);
          if (!lua_isnil(L, -1)) *f[k] = utf8Clip(argStr(L, -1), 48);
          lua_pop(L, 1);
        }
        w->grid.push_back(t);
      }
      lua_pop(L, 1);
    }
  }
  w->view = WView::Grid;
  w->dirty = true;
  ui::requestRedraw();
  return 0;
}

const WSetting* findSetting(Widget* w, const String& key) {
  for (auto& s : w->settings)
    if (s.key == key) return &s;
  return nullptr;
}

int k_get(lua_State* L) {
  Widget* w = W(L);
  String key = luaL_checkstring(L, 1);
  const WSetting* s = findSetting(w, key);
  auto it = w->values.find(key);
  bool has = it != w->values.end();
  String v = has ? it->second : (s && s->hasDef ? s->def : String());
  if (!s) {
    if (has) lua_pushstring(L, v.c_str());
    else lua_pushnil(L);
    return 1;
  }
  if (s->type == "secret") {
    if (has && v.length()) lua_pushstring(L, ("{{secret." + key + "}}").c_str());
    else lua_pushnil(L);
  } else if (s->type == "number") {
    if (!has && !s->hasDef) lua_pushnil(L);
    else {
      double d = v.toDouble();
      if (d == floor(d) && fabs(d) < 1e15) lua_pushinteger(L, (lua_Integer)d);
      else lua_pushnumber(L, d);
    }
  } else if (s->type == "boolean") {
    if (!has && !s->hasDef) lua_pushnil(L);
    else lua_pushboolean(L, v == "true" || v == "1");
  } else if (s->type == "list") {
    // Tabelle von Einträgen, jeder Eintrag eine Tabelle der Spalten: {{"Name", "Adresse"}, ...}
    std::vector<std::vector<String>> rows;
    if (has || s->hasDef) listRows(v, rows);
    lua_createtable(L, rows.size(), 0);
    for (size_t i = 0; i < rows.size(); i++) {
      lua_createtable(L, s->columns.size(), 0);
      for (size_t c = 0; c < s->columns.size(); c++) {
        lua_pushstring(L, c < rows[i].size() ? rows[i][c].c_str() : "");
        lua_rawseti(L, -2, c + 1);
      }
      lua_rawseti(L, -2, i + 1);
    }
  } else if (s->type == "select") {
    if (!has && !s->hasDef) {
      if (!s->options.empty()) lua_pushstring(L, s->options[0].c_str());
      else lua_pushnil(L);
    } else lua_pushstring(L, v.c_str());
  } else {
    if (!has && !s->hasDef) lua_pushnil(L);
    else lua_pushstring(L, v.c_str());
  }
  return 1;
}

int k_request(lua_State* L) {
  Widget* w = W(L);
  String method = luaL_checkstring(L, 1);
  method.toUpperCase();
  String url = luaL_checkstring(L, 2);
  size_t blen = 0;
  const char* b = lua_isnoneornil(L, 3) ? "" : luaL_checklstring(L, 3, &blen);
  if (method != "GET" && method != "POST" && method != "PUT" && method != "PATCH" && method != "DELETE")
    return fail(L, "Methode nicht erlaubt");
  if (!url.startsWith("https://")) return fail(L, "nur HTTPS erlaubt");
  String rest = url.substring(8);
  int slash = rest.indexOf('/');
  String host = slash < 0 ? rest : rest.substring(0, slash);
  int q = host.indexOf('?');
  if (q >= 0) host = host.substring(0, q);
  if (host.indexOf('@') >= 0) return fail(L, "ungültige URL");
  int colon = host.indexOf(':');
  if (colon >= 0) {
    if (host.substring(colon + 1) != "443") return fail(L, "nur Port 443");
    host = host.substring(0, colon);
  }
  host.toLowerCase();
  bool allowed = false;
  for (auto& h : w->hosts)
    if (h == host) allowed = true;
  if (!allowed) return fail(L, ("Host nicht freigegeben: " + host).c_str());
  if (!w->granted) return fail(L, "Zugriff nicht freigegeben");
  if (!net::connected()) return fail(L, "kein WLAN");
  if (!net::timeValid()) return fail(L, "Uhrzeit noch nicht synchron");
  if (blen > MAX_HTTP_BYTES) return fail(L, "Body größer als 32 KiB");
  if (w->pendingHttp >= 2) return fail(L, "beschäftigt");
  std::vector<std::pair<String, String>> headers;
  if (lua_istable(L, 4)) {
    lua_pushnil(L);
    while (lua_next(L, 4)) {
      if (lua_type(L, -2) == LUA_TSTRING) {
        String name = lua_tostring(L, -2);
        String val = argStr(L, -1);
        // {{secret.key}} -> gespeicherter Wert (nur in Headern)
        int p;
        while ((p = val.indexOf("{{secret.")) >= 0) {
          int e = val.indexOf("}}", p);
          if (e < 0) break;
          String k = val.substring(p + 9, e);
          const WSetting* s = findSetting(w, k);
          String sv = (s && s->type == "secret" && w->values.count(k)) ? w->values[k] : String("");
          val = val.substring(0, p) + sv + val.substring(e + 2);
        }
        if (name.indexOf('\n') < 0 && val.indexOf('\n') < 0) headers.push_back({name, val});
      }
      lua_pop(L, 1);
    }
  }
  String err;
  if (!httpq::enqueue(w->token, method, url, std::string(b, blen), headers, err)) return fail(L, err.c_str());
  w->pendingHttp++;
  lua_pushboolean(L, 1);
  return 1;
}

int k_json(lua_State* L) {
  size_t n;
  const char* s = luaL_checklstring(L, 1, &n);
  JsonDocument doc;
  DeserializationError e = deserializeJson(doc, s, n, DeserializationOption::NestingLimit(40));
  if (e) return fail(L, e.c_str());
  pushJson(L, doc.as<JsonVariantConst>(), 0);
  return 1;
}

int k_encode(lua_State* L) {
  String out;
  if (!encodeLua(L, 1, out, 0)) return fail(L, "zu tief verschachtelt");
  if (out.length() > MAX_HTTP_BYTES) return fail(L, "zu groß");
  lua_pushlstring(L, out.c_str(), out.length());
  return 1;
}

int k_urlencode(lua_State* L) {
  size_t n;
  const char* s = luaL_checklstring(L, 1, &n);
  luaL_Buffer b;
  luaL_buffinit(L, &b);
  for (size_t i = 0; i < n; i++) {
    unsigned char c = s[i];
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') luaL_addchar(&b, c);
    else {
      char h[4];
      snprintf(h, sizeof(h), "%%%02X", c);
      luaL_addstring(&b, h);
    }
  }
  luaL_pushresult(&b);
  return 1;
}

int k_base64(lua_State* L) {
  size_t n;
  const char* s = luaL_checklstring(L, 1, &n);
  if (n > 24576) return fail(L, "zu groß");
  size_t olen = 0;
  mbedtls_base64_encode(nullptr, 0, &olen, (const unsigned char*)s, n);
  unsigned char* out = (unsigned char*)heap_caps_malloc(olen + 1, MALLOC_CAP_SPIRAM);
  if (!out) return fail(L, "kein Speicher");
  mbedtls_base64_encode(out, olen + 1, &olen, (const unsigned char*)s, n);
  lua_pushlstring(L, (const char*)out, olen);
  heap_caps_free(out);
  return 1;
}

int k_unbase64(lua_State* L) {
  size_t n;
  const char* s = luaL_checklstring(L, 1, &n);
  if (n > 32768) return fail(L, "zu groß");
  size_t olen = 0;
  mbedtls_base64_decode(nullptr, 0, &olen, (const unsigned char*)s, n);
  unsigned char* out = (unsigned char*)heap_caps_malloc(olen + 1, MALLOC_CAP_SPIRAM);
  if (!out) return fail(L, "kein Speicher");
  if (mbedtls_base64_decode(out, olen + 1, &olen, (const unsigned char*)s, n) != 0) {
    heap_caps_free(out);
    return fail(L, "ungültiges Base64");
  }
  lua_pushlstring(L, (const char*)out, olen);
  heap_caps_free(out);
  return 1;
}

int k_millis(lua_State* L) {
  lua_pushinteger(L, (lua_Integer)millis());
  return 1;
}

int k_theme(lua_State* L) {
  Widget* w = W(L);
  lua_pushstring(L, ui::widgetTheme(*w).light ? "light" : "dark");
  return 1;
}

int k_mood(lua_State* L) {
  if (lua_gettop(L) == 0) {
    lua_pushstring(L, ui::mood().c_str());
    return 1;
  }
  String name = luaL_checkstring(L, 1);
  int secs = (int)luaL_optinteger(L, 2, 10);
  if (secs < 1) secs = 1;
  if (secs > 300) secs = 300;
  ui::setMood(name, secs);
  lua_pushboolean(L, 1);
  return 1;
}

int k_version(lua_State* L) {
  lua_pushstring(L, KUMIOS_VERSION);
  return 1;
}

int k_record(lua_State* L) {
  Widget* w = W(L);
  if (!w->wantMic || !w->granted) return fail(L, "Mikrofon nicht freigegeben");
  int ms = (int)luaL_optinteger(L, 1, 500);
  if (ms < 50 || ms > 1000) return fail(L, "50–1000 ms");
  if (!audio::ok()) return fail(L, "kein Audio");
  if (!audio::record(w->token, ms)) return fail(L, "Audio beschäftigt");
  lua_pushboolean(L, 1);
  return 1;
}

int k_play(lua_State* L) {
  Widget* w = W(L);
  if (!w->wantSpeaker || !w->granted) return fail(L, "Lautsprecher nicht freigegeben");
  size_t n;
  const char* s = luaL_checklstring(L, 1, &n);
  if (n > 32000 || n < 2) return fail(L, "2–32000 Bytes PCM");
  if (!audio::ok()) return fail(L, "kein Audio");
  if (!audio::play(w->token, (const int16_t*)s, n / 2)) return fail(L, "Audio beschäftigt");
  lua_pushboolean(L, 1);
  return 1;
}

int k_tone(lua_State* L) {
  Widget* w = W(L);
  if (!w->wantSpeaker || !w->granted) return fail(L, "Lautsprecher nicht freigegeben");
  double hz = luaL_checknumber(L, 1);
  int ms = (int)luaL_optinteger(L, 2, 200);
  if (hz < 60 || hz > 4000 || ms < 20 || ms > 1000) return fail(L, "60–4000 Hz, 20–1000 ms");
  if (!audio::ok()) return fail(L, "kein Audio");
  if (!audio::tone(w->token, (float)hz, ms)) return fail(L, "Audio beschäftigt");
  lua_pushboolean(L, 1);
  return 1;
}

// ---- KumiOS-Erweiterungen ----
int k_notify(lua_State* L) {
  Widget* w = W(L);
  String t = utf8Clip(argStr(L, 1), 96);
  uint32_t ic = iconByName(w->iconName.c_str());
  ui::toast(t, ic);
  return 0;
}

int k_save(lua_State* L) {
  Widget* w = W(L);
  String key = luaL_checkstring(L, 1);
  if (key.length() > 32) return luaL_error(L, "Schlüssel zu lang");
  String val;
  switch (lua_type(L, 2)) {
    case LUA_TNIL: case LUA_TNONE: w->data.erase(key); w->dataDirty = true; return 0;
    case LUA_TBOOLEAN: val = lua_toboolean(L, 2) ? "b:1" : "b:0"; break;
    case LUA_TNUMBER: val = "n:" + argStr(L, 2); break;
    case LUA_TSTRING: val = "s:" + String(lua_tostring(L, 2)); break;
    case LUA_TTABLE: {
      String j;
      if (!encodeLua(L, 2, j, 0)) return luaL_error(L, "Tabelle zu tief");
      val = "j:" + j;
      break;
    }
    default: return luaL_error(L, "Typ nicht speicherbar");
  }
  size_t total = 0;
  for (auto& kv : w->data) total += kv.first.length() + kv.second.length();
  if (total + val.length() > 8192) return luaL_error(L, "Widget-Speicher voll (8 KiB)");
  w->data[key] = val;
  w->dataDirty = true;
  return 0;
}

int k_load(lua_State* L) {
  Widget* w = W(L);
  String key = luaL_checkstring(L, 1);
  auto it = w->data.find(key);
  if (it == w->data.end() || it->second.length() < 2) {
    lua_pushvalue(L, 2);  // Standardwert
    return 1;
  }
  const String& v = it->second;
  String body = v.substring(2);
  switch (v[0]) {
    case 'b': lua_pushboolean(L, body == "1"); break;
    case 'n': {
      double d = body.toDouble();
      if (d == floor(d) && fabs(d) < 1e15) lua_pushinteger(L, (lua_Integer)d);
      else lua_pushnumber(L, d);
      break;
    }
    case 'j': {
      JsonDocument doc;
      if (deserializeJson(doc, body)) lua_pushnil(L);
      else pushJson(L, doc.as<JsonVariantConst>(), 0);
      break;
    }
    default: lua_pushstring(L, body.c_str());
  }
  return 1;
}

int k_led(lua_State* L) {
  int r = (int)luaL_optinteger(L, 1, 0), g = (int)luaL_optinteger(L, 2, 0), b = (int)luaL_optinteger(L, 3, 0);
  rgbLedWrite(PIN_RGB_LED, constrain(r, 0, 255), constrain(g, 0, 255), constrain(b, 0, 255));
  return 0;
}

int k_time(lua_State* L) {
  time_t now = time(nullptr);
  struct tm t;
  localtime_r(&now, &t);
  lua_createtable(L, 0, 9);
  lua_pushinteger(L, t.tm_year + 1900); lua_setfield(L, -2, "year");
  lua_pushinteger(L, t.tm_mon + 1); lua_setfield(L, -2, "month");
  lua_pushinteger(L, t.tm_mday); lua_setfield(L, -2, "day");
  lua_pushinteger(L, t.tm_hour); lua_setfield(L, -2, "hour");
  lua_pushinteger(L, t.tm_min); lua_setfield(L, -2, "min");
  lua_pushinteger(L, t.tm_sec); lua_setfield(L, -2, "sec");
  lua_pushinteger(L, t.tm_wday == 0 ? 7 : t.tm_wday); lua_setfield(L, -2, "wday");  // 1 = Montag
  lua_pushinteger(L, t.tm_yday + 1); lua_setfield(L, -2, "yday");
  lua_pushboolean(L, net::timeValid()); lua_setfield(L, -2, "valid");
  lua_pushinteger(L, (lua_Integer)now); lua_setfield(L, -2, "epoch");
  return 1;
}

int k_redraw(lua_State* L) {
  Widget* w = W(L);
  w->dirty = true;
  ui::requestRedraw();
  return 0;
}

int k_log(lua_State* L) {
  Widget* w = W(L);
  int n = lua_gettop(L);
  String line;
  for (int i = 1; i <= n; i++) {
    if (i > 1) line += "\t";
    line += argStr(L, i);
  }
  w->addLog(line);
  return 0;
}

// ---------------- ui.* (Zeichnen in on_draw) ----------------
ui::DrawCtx& dc(lua_State* L) {
  ui::DrawCtx& c = ui::drawCtx();
  if (!c.active || !c.cv) luaL_error(L, "ui.* ist nur in on_draw() erlaubt");
  return c;
}

const KFont& fontFor(lua_State* L, int idx) {
  if (lua_type(L, idx) == LUA_TSTRING) {
    const char* s = lua_tostring(L, idx);
    if (!strcmp(s, "xs") || !strcmp(s, "caption")) return font_cap;
    if (!strcmp(s, "s") || !strcmp(s, "body")) return font_body;
    if (!strcmp(s, "sb") || !strcmp(s, "bold")) return font_bodyb;
    if (!strcmp(s, "m") || !strcmp(s, "title")) return font_title;
    if (!strcmp(s, "l") || !strcmp(s, "h1")) return font_h1;
    if (!strcmp(s, "xl") || !strcmp(s, "big")) return font_big;
    if (!strcmp(s, "num")) return font_num;
    if (!strcmp(s, "huge")) return font_huge;
  }
  int n = (int)luaL_optinteger(L, idx, 2);
  switch (n) {
    case 0: return font_cap;
    case 1: return font_body;
    case 2: return font_title;
    case 3: return font_h1;
    case 4: return font_big;
    case 5: return font_num;
    case 6: return font_huge;
  }
  return font_title;
}

Align alignFor(lua_State* L, int idx) {
  const char* s = luaL_optstring(L, idx, "left");
  if (!strcmp(s, "center")) return CENTER;
  if (!strcmp(s, "right")) return RIGHT;
  return LEFT;
}

// ui.qr(text, cx, cy, size) – QR-Code, immer schwarz auf weiß (so scannt ihn jede Kamera).
// Das Muster wird nur bei neuem Text berechnet (Zwischenspeicher), Zeichnen ist dann billig.
// Rückgabe: Modulgröße in Pixeln – oder nil + Fehlermeldung.
struct QrCache {
  String text;
  int n = 0;
  std::vector<uint8_t> m;
};
QrCache s_qr;

bool qrBuild(const String& text) {
  if (s_qr.n && s_qr.text == text) return true;
  s_qr.text = text;
  s_qr.n = 0;
  s_qr.m.clear();
  esp_qrcode_config_t cfg = ESP_QRCODE_CONFIG_DEFAULT();
  cfg.max_qrcode_version = 25;
  cfg.qrcode_ecc_level = ESP_QRCODE_ECC_LOW;  // Bildschirm: keine Kratzer – lieber mehr Platz für Daten
  cfg.display_func = [](esp_qrcode_handle_t q) {
    int n = esp_qrcode_get_size(q);
    s_qr.m.assign((size_t)n * n, 0);
    for (int y = 0; y < n; y++)
      for (int x = 0; x < n; x++) s_qr.m[(size_t)y * n + x] = esp_qrcode_get_module(q, x, y) ? 1 : 0;
    s_qr.n = n;
  };
  esp_qrcode_generate(&cfg, text.c_str());
  return s_qr.n > 0;
}

int u_qr(lua_State* L) {
  auto& c = dc(L);
  size_t len = 0;
  const char* t = luaL_checklstring(L, 1, &len);
  int cx = (int)luaL_checknumber(L, 2), cy = (int)luaL_checknumber(L, 3), size = (int)luaL_checknumber(L, 4);
  if (len == 0 || len > 1200 || !qrBuild(String(t))) {
    lua_pushnil(L);
    lua_pushstring(L, "Text zu lang für einen QR-Code");
    return 2;
  }
  const int n = s_qr.n, quiet = 2;
  int px = size / (n + 2 * quiet);
  if (px < 1) {
    lua_pushnil(L);
    lua_pushstring(L, "QR-Code passt nicht in diese Größe");
    return 2;
  }
  int total = px * (n + 2 * quiet);
  int x0 = cx - total / 2, y0 = cy - total / 2;
  c.cv->fillRoundRect(x0, y0, total, total, px * 2, rgb(255, 255, 255));
  for (int y = 0; y < n; y++) {
    int x = 0;
    while (x < n) {  // waagrechte Läufe als ein Rechteck zeichnen
      if (!s_qr.m[(size_t)y * n + x]) { x++; continue; }
      int x1 = x;
      while (x1 < n && s_qr.m[(size_t)y * n + x1]) x1++;
      c.cv->fillRect(x0 + (x + quiet) * px, y0 + (y + quiet) * px, (x1 - x) * px, px, rgb(0, 0, 0));
      x = x1;
    }
  }
  lua_pushinteger(L, px);
  return 1;
}

int u_width(lua_State* L) { lua_pushinteger(L, dc(L).area.w); return 1; }
int u_height(lua_State* L) { lua_pushinteger(L, dc(L).area.h); return 1; }

int u_clear(lua_State* L) {
  auto& c = dc(L);
  c.cv->fillRect(0, 0, c.area.w, c.area.h, toColor(L, 1, c.th->bg));
  return 0;
}
int u_rect(lua_State* L) {
  auto& c = dc(L);
  float x = luaL_checknumber(L, 1), y = luaL_checknumber(L, 2), w = luaL_checknumber(L, 3), h = luaL_checknumber(L, 4);
  color_t col = toColor(L, 5, c.th->accent);
  float r = (float)luaL_optnumber(L, 6, 0);
  uint8_t a = (uint8_t)constrain((int)luaL_optinteger(L, 7, 255), 0, 255);
  if (r > 0) c.cv->fillRoundRect(x, y, w, h, r, col, a);
  else c.cv->fillRect((int)x, (int)y, (int)w, (int)h, col, a);
  return 0;
}
int u_frame(lua_State* L) {
  auto& c = dc(L);
  float x = luaL_checknumber(L, 1), y = luaL_checknumber(L, 2), w = luaL_checknumber(L, 3), h = luaL_checknumber(L, 4);
  color_t col = toColor(L, 5, c.th->border);
  float r = (float)luaL_optnumber(L, 6, 0), t = (float)luaL_optnumber(L, 7, 2);
  c.cv->strokeRoundRect(x, y, w, h, r, t, col);
  return 0;
}
int u_circle(lua_State* L) {
  auto& c = dc(L);
  float x = luaL_checknumber(L, 1), y = luaL_checknumber(L, 2), r = luaL_checknumber(L, 3);
  uint8_t a = (uint8_t)constrain((int)luaL_optinteger(L, 5, 255), 0, 255);
  c.cv->fillCircle(x, y, r, toColor(L, 4, c.th->accent), a);
  return 0;
}
int u_ring(lua_State* L) {
  auto& c = dc(L);
  float x = luaL_checknumber(L, 1), y = luaL_checknumber(L, 2), r = luaL_checknumber(L, 3), t = luaL_checknumber(L, 4);
  color_t col = toColor(L, 5, c.th->accent);
  float a0 = (float)luaL_optnumber(L, 6, 0), a1 = (float)luaL_optnumber(L, 7, 360);
  c.cv->arc(x, y, r, t, a0, a1, col);
  return 0;
}
int u_line(lua_State* L) {
  auto& c = dc(L);
  c.cv->line(luaL_checknumber(L, 1), luaL_checknumber(L, 2), luaL_checknumber(L, 3), luaL_checknumber(L, 4),
             (float)luaL_optnumber(L, 5, 2), toColor(L, 6, c.th->text));
  return 0;
}
int u_text(lua_State* L) {
  auto& c = dc(L);
  int x = (int)luaL_checknumber(L, 1), y = (int)luaL_checknumber(L, 2);
  String s = argStr(L, 3);
  const KFont& f = fontFor(L, 4);
  color_t col = toColor(L, 5, c.th->text);
  Align al = alignFor(L, 6);
  // y = Oberkante der Zeile (intuitiver als Grundlinie)
  int w = c.cv->text(x, y + f.ascent, s.c_str(), f, col, al);
  lua_pushinteger(L, w);
  return 1;
}
int u_textbox(lua_State* L) {
  auto& c = dc(L);
  int x = (int)luaL_checknumber(L, 1), y = (int)luaL_checknumber(L, 2), w = (int)luaL_checknumber(L, 3);
  String s = argStr(L, 4);
  const KFont& f = fontFor(L, 5);
  color_t col = toColor(L, 6, c.th->text);
  Align al = alignFor(L, 7);
  bool draw = lua_isnoneornil(L, 9) || lua_toboolean(L, 9);  // false = nur Höhe messen
  int h = c.cv->textBox(x, y, w, s.c_str(), f, col, al, 4, (int)luaL_optinteger(L, 8, 0), draw);
  lua_pushinteger(L, h);
  return 1;
}
int u_textwidth(lua_State* L) {
  String s = argStr(L, 1);
  lua_pushinteger(L, Canvas::textWidth(s.c_str(), fontFor(L, 2)));
  return 1;
}
int u_icon(lua_State* L) {
  auto& c = dc(L);
  uint32_t cp = iconByName(luaL_checkstring(L, 1));
  int x = (int)luaL_checknumber(L, 2), y = (int)luaL_checknumber(L, 3);
  int size = (int)luaL_optinteger(L, 4, 32);
  const KFont& f = size >= 48 ? icons_64 : (size >= 28 ? icons_32 : icons_24);
  if (cp) c.cv->icon(cp, x, y, f, toColor(L, 5, c.th->text));
  return 0;
}
int u_reduced(lua_State* L) {
  lua_pushboolean(L, g_settings.reduceMotion);
  return 1;
}

int k_speaker(lua_State* L) {
  lua_pushboolean(L, wm::speakerAvailable());
  return 1;
}

// ---- Radio & Podcasts (KumiOS) ----
// Gestreamt wird nur eine Adresse, die der Nutzer selbst in die Einstellungen des Widgets eingetragen hat.
bool inList(const String& v, const String& url) {
  if (v.indexOf('\t') < 0 && v.indexOf('\n') < 0) return false;
  std::vector<std::vector<String>> rows;
  listRows(v, rows);
  for (auto& r : rows)
    for (auto& c : r)
      if (c == url) return true;
  return false;
}

// Darf das Widget diese Adresse streamen? Nur, wenn sie der Nutzer (oder der Autor als Vorgabe)
// in die Einstellungen geschrieben hat – auch als Zelle einer Liste.
bool userUrl(Widget* w, const String& url) {
  for (auto& kv : w->values)
    if (kv.second == url || inList(kv.second, url)) return true;
  for (auto& s : w->settings)
    if (s.hasDef && (s.def == url || (s.type == "list" && inList(s.def, url)))) return true;
  return false;
}

uint32_t fnv1a(const String& s) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < s.length(); i++) {
    h ^= (uint8_t)s[i];
    h *= 16777619u;
  }
  return h;
}

// Folge aus einem Podcast-Feed, den der Nutzer eingetragen hat (kumiki.podcast)?
bool episodeUrl(Widget* w, const String& url) {
  uint32_t h = fnv1a(url);
  for (uint32_t v : w->okUrls)
    if (v == h) return true;
  return false;
}

// kumiki.stream(url, name [, {at = byte, title = "…", date = "…"}])
int k_stream(lua_State* L) {
  Widget* w = W(L);
  if (!w->wantSpeaker || !w->granted) return fail(L, "Lautsprecher nicht freigegeben");
  if (!wm::speakerAvailable()) return fail(L, "kein Lautsprecher");
  String url = luaL_checkstring(L, 1);
  url.trim();
  String name = lua_isstring(L, 2) ? utf8Clip(lua_tostring(L, 2), 60) : String();
  uint32_t at = 0;
  String title, date;
  if (lua_istable(L, 3)) {
    lua_getfield(L, 3, "at");
    if (lua_isnumber(L, -1) && lua_tonumber(L, -1) > 0) at = (uint32_t)lua_tonumber(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, 3, "title");
    if (lua_isstring(L, -1)) title = utf8Clip(lua_tostring(L, -1), 120);
    lua_pop(L, 1);
    lua_getfield(L, 3, "date");
    if (lua_isstring(L, -1)) date = utf8Clip(lua_tostring(L, -1), 40);
    lua_pop(L, 1);
  }
  if (!userUrl(w, url) && !episodeUrl(w, url)) return fail(L, "Adresse muss in den Einstellungen des Widgets stehen");
  String err;
  if (!stream::start(w->token, url, name, err, at, title, date)) return fail(L, err.c_str());
  lua_pushboolean(L, 1);
  return 1;
}

// kumiki.podcast(feed) – Folgenliste eines Podcasts laden; Ergebnis kommt über on_podcast(url, folgen, titel, err)
int k_podcast(lua_State* L) {
  Widget* w = W(L);
  if (!w->wantSpeaker || !w->granted) return fail(L, "Lautsprecher nicht freigegeben");
  String url = luaL_checkstring(L, 1);
  url.trim();
  if (!url.startsWith("http://") && !url.startsWith("https://")) return fail(L, "Adresse muss mit http:// oder https:// beginnen");
  if (!userUrl(w, url)) return fail(L, "Adresse muss in den Einstellungen des Widgets stehen");
  if (!net::connected()) return fail(L, "kein WLAN");
  if (url.startsWith("https://") && !net::timeValid()) return fail(L, "Uhrzeit noch nicht synchron");
  if (w->feedBusy) return fail(L, "beschäftigt");
  String err;
  if (!httpq::enqueueFeed(w->token, url, err)) return fail(L, err.c_str());
  w->feedBusy = true;
  lua_pushboolean(L, 1);
  return 1;
}

// kumiki.sha256(daten) -> 32 Bytes (z. B. für OAuth-PKCE)
int k_sha256(lua_State* L) {
  size_t n = 0;
  const char* d = luaL_checklstring(L, 1, &n);
  uint8_t out[32];
  size_t olen = 0;
  psa_crypto_init();  // mehrfach aufrufbar
  if (psa_hash_compute(PSA_ALG_SHA_256, (const uint8_t*)d, n, out, sizeof(out), &olen) != PSA_SUCCESS || olen != 32)
    return luaL_error(L, "sha256 fehlgeschlagen");
  lua_pushlstring(L, (const char*)out, 32);
  return 1;
}

// kumiki.random(n) -> n zufällige Bytes aus dem Hardware-Zufallsgenerator (1–64)
int k_random(lua_State* L) {
  int n = (int)luaL_checkinteger(L, 1);
  if (n < 1 || n > 64) return luaL_error(L, "random: 1 bis 64 Bytes");
  uint8_t b[64];
  esp_fill_random(b, n);
  lua_pushlstring(L, (const char*)b, n);
  return 1;
}

// kumiki.address() -> "http://192.168.x.y" (Adresse der Weboberfläche im WLAN) oder nil
int k_address(lua_State* L) {
  String ip = net::ip();
  if (!ip.length() || ip == "0.0.0.0") {
    lua_pushnil(L);
    return 1;
  }
  lua_pushstring(L, ("http://" + ip).c_str());
  return 1;
}

// kumiki.volume() -> 0..100; kumiki.volume(v) setzt die Systemlautstärke (braucht Lautsprecher-Freigabe)
int k_volume(lua_State* L) {
  Widget* w = W(L);
  if (lua_gettop(L) >= 1 && !lua_isnil(L, 1)) {
    if (!w->wantSpeaker || !w->granted) return fail(L, "Lautsprecher nicht freigegeben");
    int v = (int)luaL_checknumber(L, 1);
    v = v < 0 ? 0 : (v > 100 ? 100 : v);
    if (v != g_settings.volume) {
      g_settings.volume = v;
      audio::setVolume(v);
      g_settings.save();
    }
  }
  lua_pushinteger(L, g_settings.volume);
  return 1;
}

bool ownsStream(Widget* w) { return w->token && stream::owner() == w->token; }

int k_stream_stop(lua_State* L) {
  if (ownsStream(W(L))) stream::stop();
  return 0;
}
int k_stream_pause(lua_State* L) {
  if (ownsStream(W(L))) stream::pause();
  return 0;
}
int k_stream_resume(lua_State* L) {
  if (ownsStream(W(L))) stream::resume();
  return 0;
}

int k_stream_info(lua_State* L) {
  Widget* w = W(L);
  stream::Info i = stream::info();
  bool mine = i.owner && i.owner == w->token;
  lua_createtable(L, 0, 16);
  lua_pushstring(L, stream::stateName(i.state));
  lua_setfield(L, -2, "state");
  lua_pushboolean(L, mine);
  lua_setfield(L, -2, "mine");
  lua_pushstring(L, mine ? i.url.c_str() : "");
  lua_setfield(L, -2, "url");
  lua_pushstring(L, i.name.c_str());
  lua_setfield(L, -2, "name");
  lua_pushstring(L, i.station.c_str());
  lua_setfield(L, -2, "station");
  lua_pushstring(L, i.title.c_str());
  lua_setfield(L, -2, "title");
  lua_pushstring(L, i.error.c_str());
  lua_setfield(L, -2, "error");
  lua_pushstring(L, i.date.c_str());
  lua_setfield(L, -2, "date");
  lua_pushboolean(L, i.live);
  lua_setfield(L, -2, "live");
  lua_pushinteger(L, i.posSec);
  lua_setfield(L, -2, "pos");
  lua_pushinteger(L, i.durSec);
  lua_setfield(L, -2, "dur");
  lua_pushinteger(L, i.kbps);
  lua_setfield(L, -2, "kbps");
  lua_pushinteger(L, i.buffer);
  lua_setfield(L, -2, "buffer");
  lua_pushinteger(L, mine ? i.bytePos : 0);
  lua_setfield(L, -2, "byte");
  lua_pushboolean(L, mine && i.ended);
  lua_setfield(L, -2, "ended");
  return 1;
}

int u_rgb(lua_State* L) {
  int r = (int)luaL_checkinteger(L, 1), g = (int)luaL_checkinteger(L, 2), b = (int)luaL_checkinteger(L, 3);
  lua_pushinteger(L, ((r & 255) << 16) | ((g & 255) << 8) | (b & 255));
  return 1;
}
int u_animate(lua_State* L) {
  W(L)->animate = lua_toboolean(L, 1);
  ui::requestRedraw();
  return 0;
}
int u_bar(lua_State* L) {
  // Fortschrittsbalken: ui.bar(x, y, w, h, anteil 0..1, farbe)
  auto& c = dc(L);
  float x = luaL_checknumber(L, 1), y = luaL_checknumber(L, 2), w = luaL_checknumber(L, 3), h = luaL_checknumber(L, 4);
  float p = (float)luaL_checknumber(L, 5);
  p = p < 0 ? 0 : (p > 1 ? 1 : p);
  c.cv->fillRoundRect(x, y, w, h, h / 2, c.th->surface2);
  if (p > 0) c.cv->fillRoundRect(x, y, fmaxf(h, w * p), h, h / 2, toColor(L, 6, c.th->accent));
  return 0;
}

// kumiki.face(titel, wert, icon) – einfache Kachel unter den Augen
int k_face(lua_State* L) {
  Widget* w = W(L);
  if (lua_isnoneornil(L, 1) && lua_isnoneornil(L, 2)) {
    w->faceData = false;
  } else {
    w->faceTitle = utf8Clip(argStr(L, 1), 48);
    w->faceValue = lua_isnoneornil(L, 2) ? String() : utf8Clip(argStr(L, 2), 48);
    w->faceIcon = lua_isnoneornil(L, 3) ? String() : String(luaL_checkstring(L, 3));
    w->faceData = true;
  }
  ui::requestRedraw();
  return 0;
}

// kumiki.buttons({"Start", "Woche"}) – Button-Beschriftungen zur Laufzeit ändern
int k_buttons(lua_State* L) {
  Widget* w = W(L);
  luaL_checktype(L, 1, LUA_TTABLE);
  lua_Integer n = (lua_Integer)lua_rawlen(L, 1);
  if (n > 4) n = 4;
  std::vector<WButton> bs;
  for (lua_Integer i = 1; i <= n; i++) {
    lua_rawgeti(L, 1, i);
    WButton b;
    if (lua_istable(L, -1)) {
      lua_getfield(L, -1, "label");
      b.label = utf8Clip(argStr(L, -1), 24);
      lua_pop(L, 1);
      lua_getfield(L, -1, "icon");
      if (lua_isstring(L, -1)) b.icon = lua_tostring(L, -1);
      lua_pop(L, 1);
    } else {
      b.label = utf8Clip(argStr(L, -1), 24);
    }
    lua_pop(L, 1);
    bs.push_back(b);
  }
  w->buttons = bs;
  w->buttonsChanged = true;
  w->dirty = true;
  ui::requestRedraw();
  return 0;
}

const luaL_Reg kKumiki[] = {
    {"show", k_show},       {"text", k_text},         {"plot", k_plot},       {"card", k_card},
    {"grid", k_grid},       {"get", k_get},           {"request", k_request}, {"json", k_json},
    {"encode", k_encode},   {"urlencode", k_urlencode}, {"base64", k_base64}, {"unbase64", k_unbase64},
    {"millis", k_millis},   {"theme", k_theme},       {"mood", k_mood},       {"version", k_version},
    {"record", k_record},   {"play", k_play},         {"tone", k_tone},       {"notify", k_notify},
    {"save", k_save},       {"load", k_load},         {"led", k_led},         {"time", k_time},
    {"redraw", k_redraw},   {"log", k_log},           {"face", k_face},       {"buttons", k_buttons},
    {"speaker", k_speaker}, {"stream", k_stream},   {"stream_stop", k_stream_stop},
    {"stream_pause", k_stream_pause}, {"stream_resume", k_stream_resume}, {"stream_info", k_stream_info},
    {"volume", k_volume},   {"address", k_address}, {"podcast", k_podcast}, {"sha256", k_sha256},
    {"random", k_random},
    {nullptr, nullptr}};

const luaL_Reg kUi[] = {
    {"width", u_width},   {"height", u_height}, {"clear", u_clear},   {"rect", u_rect},
    {"frame", u_frame},   {"circle", u_circle}, {"ring", u_ring},     {"line", u_line},
    {"text", u_text},     {"textbox", u_textbox}, {"textwidth", u_textwidth}, {"icon", u_icon},
    {"rgb", u_rgb},       {"animate", u_animate}, {"bar", u_bar},     {"reduced", u_reduced},
    {"qr", u_qr},
    {nullptr, nullptr}};

// os.time / os.date / os.clock (sicherer Ausschnitt)
int os_time(lua_State* L) {
  if (lua_istable(L, 1)) {
    // os.time{year=…, month=…, day=…, hour=…, min=…, sec=…} -> Zeitstempel (lokale Zeit)
    auto field = [&](const char* k, int def) {
      lua_getfield(L, 1, k);
      int v = lua_isnumber(L, -1) ? (int)lua_tointeger(L, -1) : def;
      lua_pop(L, 1);
      return v;
    };
    struct tm t = {};
    t.tm_year = field("year", 1970) - 1900;
    t.tm_mon = field("month", 1) - 1;
    t.tm_mday = field("day", 1);
    t.tm_hour = field("hour", 12);
    t.tm_min = field("min", 0);
    t.tm_sec = field("sec", 0);
    t.tm_isdst = -1;
    lua_pushinteger(L, (lua_Integer)mktime(&t));
    return 1;
  }
  lua_pushinteger(L, (lua_Integer)time(nullptr));
  return 1;
}
int os_clock(lua_State* L) {
  lua_pushnumber(L, millis() / 1000.0);
  return 1;
}
int os_date(lua_State* L) {
  const char* fmt = luaL_optstring(L, 1, "%c");
  time_t t = (time_t)luaL_optinteger(L, 2, (lua_Integer)time(nullptr));
  struct tm tmv;
  if (*fmt == '!') {
    gmtime_r(&t, &tmv);
    fmt++;
  } else localtime_r(&t, &tmv);
  if (strncmp(fmt, "*t", 2) == 0) {
    lua_createtable(L, 0, 9);
    lua_pushinteger(L, tmv.tm_year + 1900); lua_setfield(L, -2, "year");
    lua_pushinteger(L, tmv.tm_mon + 1); lua_setfield(L, -2, "month");
    lua_pushinteger(L, tmv.tm_mday); lua_setfield(L, -2, "day");
    lua_pushinteger(L, tmv.tm_hour); lua_setfield(L, -2, "hour");
    lua_pushinteger(L, tmv.tm_min); lua_setfield(L, -2, "min");
    lua_pushinteger(L, tmv.tm_sec); lua_setfield(L, -2, "sec");
    lua_pushinteger(L, tmv.tm_wday + 1); lua_setfield(L, -2, "wday");
    lua_pushinteger(L, tmv.tm_yday + 1); lua_setfield(L, -2, "yday");
    lua_pushboolean(L, tmv.tm_isdst > 0); lua_setfield(L, -2, "isdst");
    return 1;
  }
  char buf[128];
  size_t n = strftime(buf, sizeof(buf), fmt, &tmv);
  lua_pushlstring(L, buf, n);
  return 1;
}
const luaL_Reg kOs[] = {{"time", os_time}, {"clock", os_clock}, {"date", os_date}, {nullptr, nullptr}};

int l_print(lua_State* L) { return k_log(L); }

bool pcallTop(Widget& w, int nargs, uint32_t budget = LUA_EVENT_BUDGET_MS) {
  lua_State* L = w.L;
  int base = lua_gettop(L) - nargs;
  lua_pushcfunction(L, msgh);
  lua_insert(L, base);
  s_eventStart = millis();
  s_budget = budget;
  int rc = lua_pcall(L, nargs, 0, base);
  if (rc != LUA_OK) {
    String msg = lua_tostring(L, -1) ? lua_tostring(L, -1) : "Fehler";
    lua_pop(L, 1);
    // erste Zeile für die Anzeige, ganzer Text ins Protokoll
    int nl = msg.indexOf('\n');
    w.error = nl > 0 ? msg.substring(0, nl) : msg;
    w.addLog("FEHLER: " + msg);
    w.errorAt = millis();
    if (++w.errorCount >= 8) w.halted = true;  // Manager hält das Widget an
    w.dirty = true;
    ui::requestRedraw();
  }
  lua_remove(L, base);
  if (rc == LUA_OK) {
    w.errorCount = 0;
    if (w.error.length() && millis() - w.errorAt > 6000) {
      w.error = "";
      w.dirty = true;
    }
  }
  lua_gc(L, LUA_GCSTEP, 0);
  return rc == LUA_OK;
}

bool pushFn(Widget& w, const char* fn) {
  if (!w.L) return false;
  if (lua_getglobal(w.L, fn) != LUA_TFUNCTION) {
    lua_pop(w.L, 1);
    return false;
  }
  return true;
}

void setupState(lua_State* L) {
  luaL_requiref(L, LUA_GNAME, luaopen_base, 1);
  luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
  luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
  luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
  luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);
  luaL_requiref(L, LUA_COLIBNAME, luaopen_coroutine, 1);
  lua_pop(L, 6);
  // Sandbox: keine Datei- oder Bytecode-Zugriffe
  const char* blocked[] = {"dofile", "loadfile", "load", "require", "collectgarbage", nullptr};
  for (int i = 0; blocked[i]; i++) {
    lua_pushnil(L);
    lua_setglobal(L, blocked[i]);
  }
  lua_getglobal(L, "string");
  lua_pushnil(L);
  lua_setfield(L, -2, "dump");
  lua_pop(L, 1);
  lua_pushcfunction(L, l_print);
  lua_setglobal(L, "print");

  luaL_newlib(L, kKumiki);
  lua_pushvalue(L, -1);
  lua_setglobal(L, "kumi");
  lua_setglobal(L, "kumiki");
  luaL_newlib(L, kUi);
  lua_setglobal(L, "ui");
  luaL_newlib(L, kOs);
  lua_setglobal(L, "os");
}
}  // namespace

bool checkSyntax(const String& code, String& err) {
  lua_State* L = luaL_newstate();
  if (!L) {
    err = "kein Speicher";
    return false;
  }
  int rc = luaL_loadbufferx(L, code.c_str(), code.length(), "=main.lua", "t");
  if (rc != LUA_OK) err = lua_tostring(L, -1);
  lua_close(L);
  return rc == LUA_OK;
}

bool start(Widget& w) {
  stop(w);
  w.error = "";
  w.errorCount = 0;
  w.halted = false;
  w.buttons = w.baseButtons;
  w.view = WView::None;
  w.show = "";
  w.text = "";
  w.plot.clear();
  w.card.clear();
  w.grid.clear();
  w.animate = false;
  w.pendingHttp = 0;
  w.mem = 0;
  w.token = s_nextToken++;
  String code = wm::readFile(w, "main.lua");
  if (!code.length()) {
    w.error = "main.lua fehlt";
    return false;
  }
  lua_State* L = lua_newstate(lalloc, &w);
  if (!L) {
    w.error = "kein Speicher für Lua";
    return false;
  }
  *(Widget**)lua_getextraspace(L) = &w;
  w.L = L;
  lua_sethook(L, hook, LUA_MASKCOUNT, 1000);
  setupState(L);
  int rc = luaL_loadbufferx(L, code.c_str(), code.length(), "=main.lua", "t");
  if (rc != LUA_OK) {
    w.error = lua_tostring(L, -1);
    w.addLog("FEHLER: " + w.error);
    stop(w);
    return false;
  }
  if (!pcallTop(w, 0, 2000)) {
    stop(w);
    return false;
  }
  w.hasDraw = has(w, "on_draw");
  w.hasTouch = has(w, "on_touch");
  w.hasFace = has(w, "on_face");
  if (pushFn(w, "on_start")) pcallTop(w, 0, 2000);
  w.dirty = true;
  return true;
}

void stop(Widget& w) {
  if (w.token && stream::owner() == w.token) stream::stop();  // Radio des Widgets endet mit ihm
  if (w.L) {
    lua_close(w.L);
    w.L = nullptr;
  }
  w.token = 0;
  w.hasDraw = w.hasTouch = w.hasFace = false;
  w.faceData = false;
}

bool has(Widget& w, const char* fn) {
  if (!w.L) return false;
  int t = lua_getglobal(w.L, fn);
  lua_pop(w.L, 1);
  return t == LUA_TFUNCTION;
}

bool call(Widget& w, const char* fn) {
  if (!pushFn(w, fn)) return false;
  return pcallTop(w, 0);
}

bool callInt(Widget& w, const char* fn, int v) {
  if (!pushFn(w, fn)) return false;
  lua_pushinteger(w.L, v);
  return pcallTop(w, 1);
}

bool callStr(Widget& w, const char* fn, const char* s) {
  if (!pushFn(w, fn)) return false;
  lua_pushstring(w.L, s);
  return pcallTop(w, 1);
}

bool callHttp(Widget& w, int status, const char* body, size_t len, const char* err) {
  if (!pushFn(w, "on_http")) return false;
  lua_pushinteger(w.L, status);
  if (body) lua_pushlstring(w.L, body, len);
  else lua_pushnil(w.L);
  if (err && *err) lua_pushstring(w.L, err);
  else lua_pushnil(w.L);
  return pcallTop(w, 3, LUA_EVENT_BUDGET_MS * 2);
}

// Ergebnis von kumiki.podcast in Lua-Werte umwandeln – geschützt (lua_pcall), falls der Speicher knapp wird.
struct FeedParse {
  Widget* w;
  const char* body;
  size_t len;
};
int buildEpisodes(lua_State* L) {
  FeedParse* fp = (FeedParse*)lua_touserdata(L, 1);
  Widget& w = *fp->w;
  String feed, title;
  int n = 0;
  lua_newtable(L);
  const char* p = fp->body;
  const char* end = p ? p + fp->len : p;
  bool head = true;
  while (p && p < end) {
    const char* rec = (const char*)memchr(p, '\x1e', end - p);
    if (!rec) rec = end;
    const char* f[5] = {};
    size_t fl[5] = {};
    int k = 0;
    const char* q = p;
    while (q <= rec && k < 5) {
      const char* sep = (const char*)memchr(q, '\x1f', rec - q);
      if (!sep) sep = rec;
      f[k] = q;
      fl[k] = sep - q;
      k++;
      q = sep + 1;
    }
    if (head) {
      if (k >= 1) feed = String(f[0], fl[0]);
      if (k >= 2) title = String(f[1], fl[1]);
      head = false;
    } else if (k == 5) {
      uint32_t h = fnv1a(String(f[3], fl[3]));
      bool known = false;
      for (uint32_t v : w.okUrls) known |= v == h;
      if (!known) {
        if (w.okUrls.size() >= 600) w.okUrls.erase(w.okUrls.begin(), w.okUrls.begin() + 100);
        w.okUrls.push_back(h);
      }
      lua_createtable(L, 0, 5);
      lua_pushlstring(L, f[0], fl[0]);
      lua_setfield(L, -2, "id");
      lua_pushlstring(L, f[1], fl[1]);
      lua_setfield(L, -2, "title");
      lua_pushlstring(L, f[2], fl[2]);
      lua_setfield(L, -2, "date");
      lua_pushlstring(L, f[3], fl[3]);
      lua_setfield(L, -2, "url");
      lua_pushinteger(L, strtoul(String(f[4], fl[4]).c_str(), nullptr, 10));
      lua_setfield(L, -2, "dur");
      lua_rawseti(L, -2, ++n);
    }
    p = rec + 1;
  }
  lua_pushstring(L, feed.c_str());
  if (title.length()) lua_pushstring(L, title.c_str());
  else lua_pushnil(L);
  return 3;  // folgen, url, titel
}

// on_podcast(url, folgen, titel, err): folgen = { {id, title, date, url, dur}, … } (neueste zuerst)
bool callPodcast(Widget& w, const char* body, size_t len, const char* err) {
  w.feedBusy = false;
  if (!pushFn(w, "on_podcast")) return false;
  lua_State* L = w.L;
  FeedParse fp = {&w, body, len};
  lua_pushcfunction(L, buildEpisodes);
  lua_pushlightuserdata(L, &fp);
  if (lua_pcall(L, 1, 3, 0) != LUA_OK) {  // kein Speicher: ohne Folgen melden
    lua_pop(L, 1);
    lua_newtable(L);
    lua_pushstring(L, "");
    lua_pushnil(L);
    err = "zu wenig Speicher für die Folgenliste";
  }
  // Stack: fn, folgen, url, titel  ->  fn, url, folgen, titel, err
  lua_rotate(L, -3, 2);  // fn, url, titel, folgen
  lua_insert(L, -2);     // fn, url, folgen, titel
  if (err && *err) lua_pushstring(L, err);
  else lua_pushnil(L);
  return pcallTop(w, 4, LUA_EVENT_BUDGET_MS * 2);
}

bool callRecord(Widget& w, const int16_t* pcm, size_t samples, float level, const char* err) {
  if (!pushFn(w, "on_record")) return false;
  if (pcm) lua_pushlstring(w.L, (const char*)pcm, samples * 2);
  else lua_pushnil(w.L);
  lua_pushnumber(w.L, level);
  if (err) lua_pushstring(w.L, err);
  else lua_pushnil(w.L);
  return pcallTop(w, 3);
}

bool callPlay(Widget& w, const char* err) {
  if (!pushFn(w, "on_play")) return false;
  if (err) lua_pushstring(w.L, err);
  else lua_pushnil(w.L);
  return pcallTop(w, 1);
}

bool callTouch(Widget& w, int x, int y, const char* kind) {
  if (!pushFn(w, "on_touch")) return false;
  lua_pushinteger(w.L, x);
  lua_pushinteger(w.L, y);
  lua_pushstring(w.L, kind);
  return pcallTop(w, 3);
}

bool callFace(Widget& w) {
  if (!pushFn(w, "on_face")) return false;
  return pcallTop(w, 0, 120);
}

bool callDraw(Widget& w) {
  if (!pushFn(w, "on_draw")) return false;
  return pcallTop(w, 0, 150);
}

}  // namespace runtime
