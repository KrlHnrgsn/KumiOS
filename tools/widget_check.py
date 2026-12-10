#!/usr/bin/env python3
"""
KumiOS Widget-Prüfer – testet ein Widget auf dem Mac, ohne Gerät.

    ./kumi widget test widgets/examples/wetter

Prüft das Manifest, kompiliert main.lua mit echtem Lua 5.4 und spielt die
wichtigsten Ereignisse (on_start, on_tick, on_button, on_draw, on_touch, on_http, on_stream, on_close)
gegen eine nachgebaute Geräte-API durch. Fehler werden mit Zeilennummer gemeldet.
"""
import json
import os
import re
import sys
import time

try:
    from lupa import lua54
except ImportError:
    print("lupa fehlt – bitte './kumi setup' ausführen.")
    sys.exit(2)

SOURCES = {"script", "text", "time", "date", "calendar", "counter", "stopwatch", "flow"}
OPS = {"counter": {"add", "set", "reset"}, "stopwatch": {"toggle", "reset"},
       "calendar": {"prevMonth", "nextMonth", "thisMonth"}}
SETTING_TYPES = {"text", "secret", "boolean", "number", "select", "date", "list"}


class Fail(Exception):
    pass


def check_manifest(m):
    errs = []
    if m.get("schema") not in (1, 2):
        errs.append("schema muss 1 oder 2 sein")
    if not re.fullmatch(r"[a-z][a-z0-9.-]{0,39}", str(m.get("id", ""))):
        errs.append("id: 1–40 Zeichen a–z, 0–9, Punkt, Bindestrich; beginnt mit a–z")
    if not re.fullmatch(r"\d{1,3}\.\d{1,3}\.\d{1,3}", str(m.get("version", ""))):
        errs.append("version braucht die Form 1.0.0")
    name = m.get("name", "")
    if not name or len(name.encode()) > 32:
        errs.append("name: 1–32 Bytes")
    if len(m.get("subtitle", "").encode()) > 56:
        errs.append("subtitle: höchstens 56 Bytes")
    for k in ("accent", "lightAccent"):
        if k in m and not re.fullmatch(r"#[0-9a-fA-F]{6}", m[k]):
            errs.append(f"{k} braucht #RRGGBB")
    d = m.get("display") or {}
    src = d.get("source")
    if src not in SOURCES:
        errs.append("display.source unbekannt")
    if m.get("schema") == 2 and src != "script":
        errs.append("Code-Widgets brauchen display.source = script")
    btns = m.get("buttons", [])
    if len(btns) > 4:
        errs.append("höchstens 4 Buttons (Kumiki-Original: 2)")
    for b in btns:
        if not b.get("label"):
            errs.append("Button ohne label")
        if m.get("schema") == 1 and src in OPS and b.get("op") not in OPS[src]:
            errs.append(f"op '{b.get('op')}' passt nicht zu {src}")
    if src == "flow":
        steps = d.get("steps", [])
        if not 1 <= len(steps) <= 12:
            errs.append("flow braucht 1–12 Schritte")
        for s in steps:
            for n in s.get("next", []):
                if not 0 <= n.get("to", -1) < len(steps):
                    errs.append("flow: 'to' zeigt auf fehlenden Schritt")
    keys = set()
    for s in m.get("settings", []):
        if s.get("type") not in SETTING_TYPES:
            errs.append(f"Einstellung {s.get('key')}: unbekannter Typ")
        if s.get("key") in keys:
            errs.append(f"doppelter Schlüssel {s.get('key')}")
        keys.add(s.get("key"))
        if not s.get("label") or len(s.get("label", "").encode("utf-8")) > 48:
            errs.append(f"{s.get('key')}: label fehlt oder länger als 48 Bytes")
        if s.get("type") == "select" and not s.get("options"):
            errs.append(f"{s.get('key')}: select braucht options")
        if s.get("type") == "list":
            cols = s.get("columns") or [s.get("label")]
            if not 1 <= len(cols) <= 4 or any(not c or len(str(c).encode()) > 40 for c in cols):
                errs.append(f"{s.get('key')}: list braucht 1–4 Spaltennamen (je max. 40 Bytes)")
            d = s.get("default", [])
            if not isinstance(d, list) or any(not isinstance(r, (list, str)) for r in d):
                errs.append(f"{s.get('key')}: default einer list ist ein Array von Zeilen, z. B. [[\"Name\", \"Adresse\"]]")
            elif len(d) > s.get("max", 20):
                errs.append(f"{s.get('key')}: mehr Vorgaben als max")
            if s.get("search") not in (None, "audio"):
                errs.append(f"{s.get('key')}: search kennt nur \"audio\"")
            elif s.get("search") == "audio" and len(cols) != 2:
                errs.append(f"{s.get('key')}: search braucht zwei Spalten (Name, Adresse)")
    if len(m.get("settings", [])) > 12:
        errs.append("höchstens zwölf Einstellungen")
    return errs


MOCK = r"""
local log = {}
local calls = { show = 0, text = 0, plot = 0, draw = 0, request = 0 }
local stored = {}
pending_feeds, episodes = {}, {}
local settings, hosts = ...
local function str(v) return tostring(v) end
local function num(v, name)
  if type(v) ~= "number" then error(name .. ": Zahl erwartet, bekommen " .. type(v), 3) end
end
local function color(v)
  if v ~= nil and type(v) ~= "string" and type(v) ~= "number" then error("Farbe: Text oder Zahl erwartet", 3) end
end
local t0 = os.clock()
kumiki = {
  show = function(t) calls.show = calls.show + 1; log[#log+1] = "show: " .. str(t) end,
  text = function(t, s, p) calls.text = calls.text + 1; log[#log+1] = "text: " .. string.sub(str(t), 1, 60); return 3 end,
  plot = function(v) calls.plot = calls.plot + 1; assert(type(v) == "table", "plot erwartet Tabelle") end,
  card = function(...) log[#log+1] = "card: " .. table.concat({...}, " | ") end,
  grid = function(t, k) log[#log+1] = "grid: " .. str(t) end,
  get = function(k) return settings[k] end,
  request = function(m, url, body, h)
    calls.request = calls.request + 1
    local host = string.match(url, "^https://([^/:?]+)")
    if not host then return nil, "nur HTTPS erlaubt" end
    if not hosts[host] then error("Host nicht in permissions.hosts: " .. host, 2) end
    log[#log+1] = "request: " .. m .. " " .. url
    return true
  end,
  json = function(s) return {} end,
  encode = function(t) return "{}" end,
  urlencode = function(s) return (string.gsub(s, "[^%w%-_%.~]", function(c) return string.format("%%%02X", string.byte(c)) end)) end,
  base64 = function(s) return "" end, unbase64 = function(s) return "" end,
  millis = function() return math.floor((os.clock() - t0) * 1000) + 1000 end,
  theme = function() return "dark" end,
  mood = function(n, s) return true end,
  version = function() return "1.0.0" end,
  record = function() return true end, play = function() return true end, tone = function() return true end,
  notify = function(t) log[#log+1] = "notify: " .. str(t) end,
  save = function(k, v) stored[k] = v end,
  load = function(k, d) if stored[k] == nil then return d end return stored[k] end,
  led = function() end,
  time = function() local t = os.date("*t"); return {year=t.year, month=t.month, day=t.day, hour=t.hour, min=t.min, sec=t.sec, wday=t.wday, yday=t.yday, valid=true, epoch=os.time()} end,
  address = function() return "http://192.168.0.10" end,
  redraw = function() end,
  buttons = function(t) assert(type(t) == "table", "buttons erwartet eine Tabelle"); log[#log+1] = "buttons: " .. #t end,
  face = function(title, value, icon) end,
  speaker = function() return true end,
  stream = function(url, name, opts)
    assert(type(url) == "string", "stream: Adresse erwartet")
    assert(opts == nil or type(opts) == "table", "stream: drittes Argument muss eine Tabelle sein")
    local ok = episodes[url] or false
    for _, v in pairs(settings) do
      if v == url then ok = true end
      if type(v) == "table" then
        for _, r in ipairs(v) do for _, c in ipairs(r) do if c == url then ok = true end end end
      end
    end
    if not ok then return nil, "Adresse muss in den Einstellungen des Widgets stehen" end
    stream_state = { state = "connecting", mine = true, url = url, name = name or "", station = "", title = opts and opts.title or "", error = "", date = "", live = not (opts and opts.title), pos = 0, dur = 0, kbps = 0, buffer = 0, byte = opts and opts.at or 0, ended = false }
    log[#log+1] = "stream: " .. url .. (opts and opts.at and opts.at > 0 and (" ab " .. opts.at) or "")
    return true
  end,
  stream_stop = function() stream_state = nil end,
  stream_pause = function() if stream_state then stream_state.state = "paused" end end,
  stream_resume = function() if stream_state then stream_state.state = "connecting" end end,
  stream_info = function()
    return stream_state or { state = "idle", mine = false, url = "", name = "", station = "", title = "", error = "", date = "", live = true, pos = 0, dur = 0, kbps = 0, buffer = 0, byte = 0, ended = false }
  end,
  podcast = function(url)
    assert(type(url) == "string", "podcast: Adresse erwartet")
    local ok = false
    for _, v in pairs(settings) do
      if v == url then ok = true end
      if type(v) == "table" then
        for _, r in ipairs(v) do for _, c in ipairs(r) do if c == url then ok = true end end end
      end
    end
    if not ok then return nil, "Adresse muss in den Einstellungen des Widgets stehen" end
    pending_feeds[#pending_feeds+1] = url
    log[#log+1] = "podcast: " .. url
    return true
  end,
  sha256 = function(s) assert(type(s) == "string", "sha256: Text erwartet"); return string.rep("\0", 32) end,
  random = function(n) assert(math.type(n) == "integer" and n >= 1 and n <= 64, "random: 1 bis 64 Bytes"); return string.rep("\1", n) end,
  volume = function(v) if v then vol = math.max(0, math.min(100, v)) end return vol or 70 end,
  log = function(...) end,
}
kumi = kumiki
local W, H = 284, 274
ui = {
  width = function() return W end, height = function() return H end,
  clear = function(c) color(c) end,
  rect = function(x, y, w, h, c, r) num(x, "x"); num(y, "y"); num(w, "w"); num(h, "h"); color(c) end,
  frame = function(x, y, w, h, c, r, t) num(x, "x"); num(y, "y"); num(w, "w"); num(h, "h"); color(c) end,
  circle = function(x, y, r, c) num(x, "x"); num(y, "y"); num(r, "r"); color(c) end,
  ring = function(x, y, r, t, c, a0, a1) num(x, "x"); num(y, "y"); num(r, "r"); num(t, "t"); color(c) end,
  line = function(x0, y0, x1, y1, t, c) num(x0, "x0"); num(y0, "y0"); num(x1, "x1"); num(y1, "y1"); color(c) end,
  text = function(x, y, s, size, c, al) num(x, "x"); num(y, "y"); color(c); calls.draw = calls.draw + 1; return 10 end,
  textbox = function(x, y, w, s, size, c) num(x, "x"); num(y, "y"); num(w, "w"); return 20 end,
  textwidth = function(s) return 10 end,
  icon = function(n, x, y, s, c) assert(type(n) == "string", "icon: Name erwartet"); num(x, "x"); num(y, "y") end,
  rgb = function(r, g, b) return r * 65536 + g * 256 + b end,
  animate = function(on) end,
  reduced = function() return false end,
  bar = function(x, y, w, h, p) num(p, "anteil") end,
  qr = function(t, x, y, s)
    assert(type(t) == "string", "qr: Text erwartet"); num(x, "x"); num(y, "y"); num(s, "size")
    if #t == 0 or #t > 1200 then return nil, "Text zu lang für einen QR-Code" end
    return 3
  end,
}
-- wie auf dem Gerät: Zeichenfunktionen (auch width/height) nur in on_draw()/on_face()
__drawing = false
for k, f in pairs(ui) do
  if k ~= "textwidth" and k ~= "reduced" and k ~= "rgb" and k ~= "animate" then
    ui[k] = function(...)
      if not __drawing then error("ui." .. k .. " ist nur in on_draw() erlaubt (auf dem Gerät ein Laufzeitfehler)", 2) end
      return f(...)
    end
  end
end
print = function(...) local t = {} for i = 1, select("#", ...) do t[#t+1] = tostring(select(i, ...)) end log[#log+1] = "print: " .. table.concat(t, "\t") end
os.execute, os.remove, os.rename, os.exit, os.getenv, io, require, dofile, loadfile = nil
return log, calls
"""


def run(folder):
    print(f"\n▶ {folder}")
    mf = os.path.join(folder, "widget.json")
    if not os.path.isfile(mf):
        raise Fail("widget.json fehlt")
    with open(mf, encoding="utf-8") as f:
        try:
            m = json.load(f)
        except json.JSONDecodeError as e:
            raise Fail(f"widget.json: {e}")
    errs = check_manifest(m)
    if errs:
        raise Fail("Manifest: " + "; ".join(errs))
    print(f"  ✓ Manifest ({m['name']} {m['version']}, Schema {m['schema']}, {m['display']['source']})")
    if m["schema"] != 2:
        return
    lua_path = os.path.join(folder, "main.lua")
    if not os.path.isfile(lua_path):
        raise Fail("main.lua fehlt")
    code = open(lua_path, encoding="utf-8").read()
    if len(code.encode()) > 65536:
        raise Fail("main.lua größer als 64 KiB")
    L = lua54.LuaRuntime(unpack_returned_tuples=True)
    settings = {}
    for s in m.get("settings", []):
        if s["type"] == "list":
            ncol = len(s.get("columns") or [1])
            rows = [r if isinstance(r, list) else [r] for r in s.get("default", [])]
            settings[s["key"]] = L.table_from([L.table_from((list(r) + [""] * ncol)[:ncol]) for r in rows])
        elif "default" in s:
            settings[s["key"]] = s["default"]
        elif s["type"] == "select":
            settings[s["key"]] = s["options"][0]
        elif s["type"] == "secret":
            settings[s["key"]] = "{{secret." + s["key"] + "}}"
    hosts = {h: True for h in m.get("permissions", {}).get("hosts", [])}
    log, calls = L.execute(MOCK, L.table_from(settings), L.table_from(hosts))
    loader = L.eval("function(src) local f, e = load(src, '=main.lua', 't'); return f or false, e or false end")
    fn, err = loader(code)
    if not fn:
        raise Fail(f"Lua-Syntax: {err}")
    print("  ✓ Lua-Syntax")
    pcall = L.eval("function(f, ...) local ok, e = xpcall(f, debug.traceback, ...); return ok, e or false end")
    ok, e = pcall(fn)
    if not ok:
        raise Fail(f"Beim Laden: {e}")
    G = L.globals()

    def ev(name, *args):
        f = G[name]
        if f is None:
            return False
        G["__drawing"] = name in ("on_draw", "on_face")
        ok, e = pcall(f, *args)
        G["__drawing"] = False
        if not ok:
            raise Fail(f"{name}: {e}")
        return True

    called = []
    for name, args in [("on_start", ()), ("on_open", ()), ("on_tick", ()), ("on_tick", ()), ("on_draw", ()), ("on_draw", ())]:
        if ev(name, *args):
            called.append(name)
    for i in range(1, len(m.get("buttons", [])) + 1):
        ev("on_button", i)
        ev("on_draw")
        called.append(f"on_button({i})")
    if ev("on_face"):
        called.append("on_face")
    if ev("on_touch", 100, 100, "tap"):
        called.append("on_touch")
        ev("on_draw")
    if ev("on_config"):
        called.append("on_config")
    # Podcast-Feeds: Folgenliste ausliefern, Liste öffnen, wischen, Folge antippen
    if G["on_podcast"] is not None:
        feeds = list(G["pending_feeds"].values())
        L.execute("pending_feeds = {}")
        for url in feeds[:2]:
            eps = L.eval("""function(url)
              local t = {}
              for i = 1, 25 do
                local u = "https://cdn.example.org/ep" .. i .. ".mp3"
                episodes[u] = true
                t[i] = { id = string.format("%08x", i), title = "Folge " .. i .. " – ein ziemlich langer Titel einer Podcastfolge",
                         date = i .. ". Dez.", url = u, dur = 1800 + i }
              end
              return t
            end""")(url)
            ev("on_podcast", url, eps, "Beispiel-Podcast", None)
        ev("on_podcast", "https://example.org/kaputt.xml", L.table(), None, "Das ist kein Podcast-Feed")
        ev("on_draw")
        for args in [(100, 60, "tap"), (0, 0, "up"), (0, 0, "up"), (0, 0, "down"), (100, 100, "tap"), (100, 150, "tap")]:
            ev("on_touch", *args); ev("on_draw")
        for i in range(1, len(m.get("buttons", [])) + 1):
            ev("on_button", i); ev("on_draw")
        called.append("on_podcast")
    # Radio/Podcast: Statuswechsel durchspielen
    if G["on_stream"] is not None:
        L.execute("if stream_state then stream_state.state='playing'; stream_state.title='Ein sehr langer Titel – Interpret'; stream_state.live=false; stream_state.dur=120; stream_state.pos=30 end")
        ev("on_stream", "playing"); ev("on_tick"); ev("on_draw"); ev("on_face")
        ev("on_touch", 10, 260, "tap"); ev("on_touch", 270, 260, "tap")
        L.execute("if stream_state then stream_state.state='error'; stream_state.error='Verbindung verloren' end")
        ev("on_stream", "error"); ev("on_draw")
        called.append("on_stream")
    if ev("on_close"):
        called.append("on_close")
    # Robustheit gegen Netzwerkfehler und leere Antworten
    if G["on_http"] is not None:
        ev("on_http", 0, None, "Verbindung fehlgeschlagen")
        ev("on_http", 500, "", None)
        ev("on_http", 200, "{}", None)
        ev("on_draw")
        called.append("on_http")
    ev("on_theme", "light")
    print("  ✓ Ereignisse: " + ", ".join(called))
    for line in list(log.values())[-6:]:
        print("    · " + line)


def main(argv):
    targets = argv or [os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "widgets", "examples")]
    folders = []
    for t in targets:
        if os.path.isfile(os.path.join(t, "widget.json")):
            folders.append(t)
        elif os.path.isdir(t):
            folders += [os.path.join(t, d) for d in sorted(os.listdir(t)) if os.path.isfile(os.path.join(t, d, "widget.json"))]
    bad = 0
    for f in folders:
        try:
            run(f)
        except Fail as e:
            bad += 1
            print(f"  ✗ {e}")
    print(f"\n{len(folders) - bad}/{len(folders)} Widgets in Ordnung.")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
