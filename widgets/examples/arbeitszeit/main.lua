-- Arbeitszeit: Arbeit und Pausen zählen einfach hoch – ohne Sollzeit.
-- Jede Sitzung (Beginnen … Beenden) wird platzsparend gespeichert (13 Zeichen).
-- „QR-Code“ fasst alles seit dem letzten Code zu einem Paket zusammen und zeigt es als QR-Code: ein Link,
-- den jede Handy-Kamera (iPhone, Android) ohne App öffnet – auf eine Ansichtsseite des Kumiki oder als E-Mail.
-- Unter „Pakete“ lassen sich alle Pakete samt Daten erneut anzeigen; dort kann man auch alles löschen.

-- ------------------------------------------------------------------ Speicherformat
-- log: je Sitzung 13 Zeichen (Basis 64): Tag seit 1.1.2020 (3) · Beginn-Minute (2) · Ende-Minute (2)
--      · Arbeit in s (3) · Pause in s (3). Beginn-Minute 4095 = keine Uhrzeit (aus Version 2 übernommen).
-- pk:  je Paket 7 Zeichen: Anzahl Sitzungen bis einschließlich dieses Pakets (2) · Tag (3) · Minute (2)
local A = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_"
local WERT = {}
for i = 1, 64 do WERT[A:sub(i, i)] = i - 1 end
local REC, PK = 13, 7
local OHNE_ZEIT = 4095
local PLATZ = 7600 -- von 8 KiB Widget-Speicher (Rest: Schlüssel, laufende Sitzung)

local function enc(n, stellen)
  n = math.max(0, math.min(math.floor(n), (1 << (6 * stellen)) - 1))
  local s = ""
  for _ = 1, stellen do
    local r = n % 64
    s = A:sub(r + 1, r + 1) .. s
    n = n // 64
  end
  return s
end

local function dec(s)
  local n = 0
  for i = 1, #s do n = n * 64 + (WERT[s:sub(i, i)] or 0) end
  return n
end

local BASIS = os.time({ year = 2020, month = 1, day = 1, hour = 12 })
local WT = { "So", "Mo", "Di", "Mi", "Do", "Fr", "Sa" } -- os.date: 1 = Sonntag
local WT_MO = { "Mo", "Di", "Mi", "Do", "Fr", "Sa", "So" }

local function tagNr(ts)
  local t = os.date("*t", ts)
  return (os.time({ year = t.year, month = t.month, day = t.day, hour = 12 }) - BASIS + 43200) // 86400
end
local function mittag(nr) return BASIS + nr * 86400 end
local function minute(ts) local t = os.date("*t", ts) return t.hour * 60 + t.min end
local function mitternacht(ts)
  local t = os.date("*t", ts)
  return os.time({ year = t.year, month = t.month, day = t.day, hour = 0 })
end

local function hm(sek)
  sek = math.max(0, math.floor(sek))
  return string.format("%d:%02d", sek // 3600, (sek % 3600) // 60)
end
local function hms(sek)
  sek = math.max(0, math.floor(sek))
  return string.format("%d:%02d:%02d", sek // 3600, (sek % 3600) // 60, sek % 60)
end
local function uhrzeit(min) return string.format("%02d:%02d", min // 60, min % 60) end
local function datum(nr, jahr) return os.date(jahr and "%d.%m.%Y" or "%d.%m.", mittag(nr)) end

-- ------------------------------------------------------------------ Zustand
local log = kumiki.load("log", "")
local pk = kumiki.load("pk", "")
-- laufende Sitzung: b = Beginn, a/p = bisher Arbeit/Pause (s), s = Arbeitsabschnitt seit, z = Pause seit
local lauf = kumiki.load("lauf")

local ansicht = "heute"   -- heute | woche | qr | pakete | loeschen
local qrPaket, qrTeil, qrZurueck = 0, 1, "heute"
local listeSeite = 1
local aktionen = {}

local function anzahl() return #log // REC end
local function paketAnzahl() return #pk // PK end

local function satz(i)
  local o = (i - 1) * REC + 1
  return dec(log:sub(o, o + 2)), dec(log:sub(o + 3, o + 4)), dec(log:sub(o + 5, o + 6)),
      dec(log:sub(o + 7, o + 9)), dec(log:sub(o + 10, o + 12))
end

local function paketEnde(n) -- letzte Sitzung von Paket n (0 = vor dem ersten)
  if n <= 0 then return 0 end
  local o = (n - 1) * PK + 1
  return dec(pk:sub(o, o + 1))
end

local function belegt() return #log + #pk end
local function anz(n, eins, mehr) return n .. " " .. (n == 1 and eins or mehr) end

local function speichern()
  local ok, err = pcall(function()
    kumiki.save("log", log)
    kumiki.save("pk", pk)
    kumiki.save("lauf", lauf)
  end)
  if not ok then
    kumiki.notify("Speicher voll – unter Pakete alte Daten löschen")
    kumiki.log("Speichern fehlgeschlagen: " .. tostring(err))
  end
end

-- Version 2 hatte nur Tagessummen der letzten 3 Wochen: als Sitzungen ohne Uhrzeit übernehmen
local function uebernehmen()
  local tage, pausen = kumiki.load("tage"), kumiki.load("pausen")
  if type(tage) ~= "table" and type(pausen) ~= "table" then return end
  tage, pausen = tage or {}, pausen or {}
  local keys = {}
  for k in pairs(tage) do keys[#keys + 1] = k end
  for k in pairs(pausen) do if not tage[k] then keys[#keys + 1] = k end end
  table.sort(keys)
  for _, k in ipairs(keys) do
    local y, m, d = k:match("(%d+)-(%d+)-(%d+)")
    if y then
      local nr = tagNr(os.time({ year = tonumber(y), month = tonumber(m), day = tonumber(d), hour = 12 }))
      log = log .. enc(nr, 3) .. enc(OHNE_ZEIT, 2) .. enc(0, 2) .. enc(tage[k] or 0, 3) .. enc(pausen[k] or 0, 3)
    end
  end
  if kumiki.load("aktiv", false) and not lauf then
    local seg, pz = kumiki.load("seg"), kumiki.load("pz")
    local jetzt = os.time()
    lauf = { b = seg or pz or jetzt, a = 0, p = 0, s = seg, z = pz }
  end
  for _, k in ipairs({ "tage", "pausen", "seg", "pz", "aktiv", "seit" }) do kumiki.save(k, nil) end
  speichern()
  kumiki.log("Daten aus Version 2 übernommen: " .. #keys .. " Tage")
end

-- ------------------------------------------------------------------ Sitzungen
-- Laufende Sitzung bis t als Datensatz ablegen; sie läuft danach ab t weiter.
-- ende = angezeigte Endzeit (bei Mitternacht 23:59 statt 00:00)
local function abschliessen(t, ende)
  if not lauf then return end
  if lauf.s then lauf.a = lauf.a + math.max(0, t - lauf.s); lauf.s = t end
  if lauf.z then lauf.p = lauf.p + math.max(0, t - lauf.z); lauf.z = t end
  if lauf.a >= 1 or lauf.p >= 1 then
    log = log .. enc(tagNr(lauf.b), 3) .. enc(minute(lauf.b), 2) .. enc(minute(ende or t), 2)
        .. enc(lauf.a, 3) .. enc(lauf.p, 3)
    if belegt() > PLATZ * 0.9 then kumiki.notify("Speicher fast voll – unter Pakete alte Daten löschen") end
  end
  lauf.b, lauf.a, lauf.p = t, 0, 0
end

-- Über Mitternacht (auch wenn das Gerät aus war): je Tag eine eigene Sitzung
local function tageswechsel()
  if not lauf then return end
  local jetzt = os.time()
  local geaendert = false
  while tagNr(lauf.b) < tagNr(jetzt) do
    local m = mitternacht(mittag(tagNr(lauf.b) + 1))
    abschliessen(m, m - 60)
    geaendert = true
  end
  if geaendert then speichern() end
end

local function laufArbeit()
  if not lauf then return 0 end
  return lauf.a + (lauf.s and math.max(0, os.time() - lauf.s) or 0)
end
local function laufPause()
  if not lauf then return 0 end
  return lauf.p + (lauf.z and math.max(0, os.time() - lauf.z) or 0)
end

-- Summen ab Tag nr (rückwärts suchen – Sitzungen sind zeitlich sortiert)
local function summeAb(nr)
  local a, p = 0, 0
  for i = anzahl(), 1, -1 do
    local tag, _, _, wa, pa = satz(i)
    if tag < nr then break end
    a, p = a + wa, p + pa
  end
  return a, p
end

local function heute()
  local a, p = summeAb(tagNr(os.time()))
  return a + laufArbeit(), p + laufPause()
end

local function woche()
  local jetzt = os.time()
  local mo = tagNr(jetzt) - (os.date("*t", jetzt).wday + 5) % 7
  local werte = { 0, 0, 0, 0, 0, 0, 0 }
  for i = anzahl(), 1, -1 do
    local tag, _, _, wa = satz(i)
    if tag < mo then break end
    if tag - mo < 7 then werte[tag - mo + 1] = werte[tag - mo + 1] + wa end
  end
  local h = tagNr(jetzt) - mo + 1
  werte[h] = werte[h] + laufArbeit()
  local summe = 0
  for _, v in ipairs(werte) do summe = summe + v end
  return summe, werte, h
end

-- ------------------------------------------------------------------ Pakete
-- Zusammenfassung der Sitzungen von..bis: Tage mit Zeitspannen und Summen
local function tageVon(von, bis)
  local tage = {}
  for i = von, bis do
    local tag, b, e, wa, pa = satz(i)
    local t = tage[#tage]
    if not t or t.nr ~= tag then
      t = { nr = tag, a = 0, p = 0, spannen = {} }
      tage[#tage + 1] = t
    end
    t.a, t.p = t.a + wa, t.p + pa
    local letzte = t.spannen[#t.spannen]
    if b ~= OHNE_ZEIT and letzte and letzte[1] and math.abs(letzte[2] - b) <= 1 then
      letzte[2], letzte[3], letzte[4] = e, letzte[3] + wa, letzte[4] + pa -- nahtlos (z. B. QR-Code mitten am Tag)
    elseif b ~= OHNE_ZEIT then
      t.spannen[#t.spannen + 1] = { b, e, wa, pa }
    else
      t.spannen[#t.spannen + 1] = { false, false, wa, pa } -- ohne Uhrzeit (aus Version 2)
    end
  end
  return tage
end

local function paketInfo(n) -- n = 0..paketAnzahl()+1 (letztes = offenes Paket)
  local von, bis = paketEnde(n - 1) + 1, n <= paketAnzahl() and paketEnde(n) or anzahl()
  local tage = tageVon(von, bis)
  local a, p = 0, 0
  for _, t in ipairs(tage) do a, p = a + t.a, p + t.p end
  return { von = von, bis = bis, tage = tage, a = a, p = p }
end

local function spanne(tage)
  if #tage == 0 then return "–" end
  local a, b = tage[1].nr, tage[#tage].nr
  if a == b then return datum(a) end
  return datum(a) .. "–" .. datum(b)
end

-- QR-Inhalt, zwei Arten:
-- „Ansicht“ (Standard): ein Link auf die kleine Ansichtsseite des Kumiki (http://<IP>/a#…). Die Sitzungen
--   stehen im #-Teil des Links (13 Zeichen je Sitzung, wie gespeichert) – die Seite liest sie im Browser aus
--   und zeigt Tabelle, Summen, Kopieren, E-Mail und Excel-Datei. Jede Handy-Kamera öffnet das direkt;
--   das Handy muss dafür im selben WLAN sein.
-- „E-Mail“: ein mailto:-Link mit allen Zeiten im Text (braucht einen Empfänger, sonst bieten manche
--   Handys nur „Kontakt hinzufügen“ an). Text nur ASCII (Umlaute kosten kodiert 6 Byte).
-- Passt ein Paket nicht in einen Code, wird es auf mehrere Teile verteilt.
local function pct(s)
  return (s:gsub("[^%w%-%._~:,/()@;]", function(c) return string.format("%%%02X", c:byte()) end))
end

local function empfaenger()
  local m = kumiki.get("mail")
  if type(m) ~= "string" then return "" end
  m = m:match("^%s*(.-)%s*$")
  if m:match("^[^%s@,;?&/]+@[^%s@,;?&/]+%.[^%s@,;?&/]+$") then return m end
  return ""
end

local function perMail()
  local q = kumiki.get("qr")
  return type(q) == "string" and q:find("E-Mail", 1, true) ~= nil
end

local function alsTabelle()
  local f = kumiki.get("format")
  return type(f) == "string" and f:find("Tabelle", 1, true) ~= nil
end

-- Datenkapazität (Bytes) der QR-Versionen 1–25 bei Fehlerkorrektur L
local KAP = { 17, 32, 53, 78, 106, 134, 154, 192, 230, 271, 321, 367, 425, 458, 520, 586, 644, 718, 792, 858, 929, 1003, 1091, 1171, 1273 }
local qrBudget = 580 -- wird beim Zeichnen an die echte Fläche angepasst

-- größte Datenmenge, die auf groesse Pixel mit Modulen von mindestens 3 px passt
local function budgetFuer(groesse)
  local module = groesse // 3 - 4 -- 2 Module Ruhezone je Seite
  local v = math.min(#KAP, (module - 17) // 4)
  return v >= 1 and KAP[v] or KAP[1]
end

-- Link zur Ansichtsseite: #1.<Paket>.<Teil>.<Teile>.<Sitzungen>[.<Empfänger>]
local function ansichtTexte(n, info, adresse)
  local an = empfaenger()
  local mail = an ~= "" and ("." .. pct(an):gsub("%.", "%%2E")) or ""
  local fest = #adresse + #("/a#1." .. n .. ".99.99.") + #mail
  local pro = math.max(1, (qrBudget - fest) // REC)
  local gesamt = math.max(0, info.bis - info.von + 1)
  local zahl = math.max(1, math.ceil(gesamt / pro))
  pro = math.max(1, math.ceil(gesamt / zahl)) -- gleichmäßig verteilen
  local urls = {}
  for i = 1, zahl do
    local von = info.von + (i - 1) * pro
    local bis = math.min(info.bis, von + pro - 1)
    local saetze = bis >= von and log:sub((von - 1) * REC + 1, bis * REC) or ""
    urls[i] = adresse .. "/a#1." .. n .. "." .. i .. "." .. zahl .. "." .. saetze .. mail
  end
  return urls
end

local function qrTexte(n)
  local info = paketInfo(n)
  local adresse = not perMail() and kumiki.address and kumiki.address()
  if adresse then return ansichtTexte(n, info, adresse), info, "ansicht" end
  local tage = info.tage
  local tab = alsTabelle()
  local zeitraum = ""
  if #tage > 0 then
    zeitraum = datum(tage[1].nr, true)
    if tage[#tage].nr ~= tage[1].nr then zeitraum = datum(tage[1].nr) .. "-" .. datum(tage[#tage].nr, true) end
  end
  local zeilen = {}
  for _, t in ipairs(tage) do
    if tab then
      for _, sp in ipairs(t.spannen) do
        zeilen[#zeilen + 1] = datum(t.nr, true) .. ";" .. (sp[1] and uhrzeit(sp[1]) or "") .. ";" ..
            (sp[2] and uhrzeit(sp[2]) or "") .. ";" .. hm(sp[3]) .. ";" .. hm(sp[4])
      end
    else
      local sp = {}
      for _, x in ipairs(t.spannen) do if x[1] then sp[#sp + 1] = uhrzeit(x[1]) .. "-" .. uhrzeit(x[2]) end end
      local z = WT[os.date("*t", mittag(t.nr)).wday] .. " " .. datum(t.nr)
      if #sp > 0 then z = z .. " " .. table.concat(sp, ", ") end
      z = z .. " = " .. hm(t.a) .. " h"
      if t.p >= 60 then z = z .. " (Pause " .. hm(t.p) .. ")" end
      zeilen[#zeilen + 1] = z
    end
  end
  local kopf, fuss
  if tab then
    kopf = "Datum;Beginn;Ende;Arbeit;Pause"
    fuss = "Summe;;;" .. hm(info.a) .. ";" .. hm(info.p)
  else
    kopf = "Arbeitszeit Paket " .. n .. ": " .. zeitraum .. "\n"
    fuss = "\nSumme: " .. hm(info.a) .. " h an " .. #tage .. (#tage == 1 and " Tag" or " Tagen")
        .. (info.p >= 60 and (", Pausen " .. hm(info.p) .. " h") or "")
  end
  local an = empfaenger()
  local function betreff(i, von)
    return "Arbeitszeit Paket " .. n .. " (" .. zeitraum .. ")" .. (von > 1 and (" Teil " .. i .. "/" .. von) or "")
  end
  -- fester Anteil je Code (Adresse, Betreff, Kopf, Fuß bzw. „weiter in Teil …“)
  local fest = #("mailto:" .. an .. "?subject=&body=") + #pct(betreff(9, 9)) + #pct(kopf .. "\n") + #pct(fuss .. "\n") + 24
  local platz = math.max(60, qrBudget - fest)
  local teile, aktuell, groesse = {}, {}, 0
  for _, z in ipairs(zeilen) do
    local l = #pct(z .. "\n")
    if groesse + l > platz and #aktuell > 0 then
      teile[#teile + 1] = aktuell
      aktuell, groesse = {}, 0
    end
    aktuell[#aktuell + 1] = z
    groesse = groesse + l
  end
  teile[#teile + 1] = aktuell
  local urls = {}
  for i, t in ipairs(teile) do
    local body = kopf .. "\n" .. table.concat(t, "\n")
    if i == #teile then body = body .. "\n" .. fuss else body = body .. "\n" .. (tab and "" or "\n") .. "weiter in Teil " .. (i + 1) end
    urls[i] = "mailto:" .. an .. "?subject=" .. pct(betreff(i, #teile)) .. "&body=" .. pct(body)
  end
  return urls, info, "mail"
end

-- ------------------------------------------------------------------ Bedienung
local knoepfe

local function zeige(v)
  ansicht = v
  knoepfe()
  kumiki.redraw()
end

local function zeitOk()
  if kumiki.time().valid then return true end
  kumiki.notify("Uhrzeit noch nicht synchron – bitte WLAN verbinden")
  return false
end

local function beginnen()
  if not zeitOk() then return end
  local jetzt = os.time()
  lauf = { b = jetzt, a = 0, p = 0, s = jetzt }
  speichern()
  kumiki.notify("Arbeit läuft")
  kumiki.mood("fokussiert", 6)
end

local function pauseUmschalten()
  tageswechsel()
  local jetzt = os.time()
  if lauf.z then -- Pause beenden
    lauf.p = lauf.p + (jetzt - lauf.z)
    lauf.z, lauf.s = nil, jetzt
    kumiki.notify("Weiter geht's")
  else
    lauf.a = lauf.a + (jetzt - (lauf.s or jetzt))
    lauf.s, lauf.z = nil, jetzt
    kumiki.notify("Pause – gönn dir was")
    kumiki.mood("schlaefrig", 4)
  end
  speichern()
end

local function beenden()
  tageswechsel()
  local h = heute()
  abschliessen(os.time())
  lauf = nil
  speichern()
  kumiki.notify("Feierabend – heute " .. hm(h) .. " h gearbeitet")
  kumiki.mood("froh", 5)
end

-- QR-Code-Knopf: alles seit dem letzten Paket wird ein neues Paket (eine laufende Sitzung zählt
-- bis jetzt mit und läuft danach im nächsten Paket weiter)
local function paketErstellen()
  if not zeitOk() then return end
  tageswechsel()
  if lauf then abschliessen(os.time()) end
  local von = paketEnde(paketAnzahl()) + 1
  if anzahl() < von then
    speichern()
    kumiki.notify("Seit dem letzten QR-Code wurde nichts erfasst")
    return
  end
  local jetzt = os.time()
  pk = pk .. enc(anzahl(), 2) .. enc(tagNr(jetzt), 3) .. enc(minute(jetzt), 2)
  speichern()
  qrPaket, qrTeil, qrZurueck = paketAnzahl(), 1, "heute"
  zeige("qr")
end

local function alleLoeschen()
  log, pk = "", ""   -- eine gerade laufende Sitzung bleibt erhalten
  speichern()
  kumiki.notify("Alle gespeicherten Arbeitszeiten gelöscht")
  listeSeite = 1
  zeige("pakete")
end

local PRO_SEITE = 5
local function seiten() return math.max(1, math.ceil((paketAnzahl() + 1) / PRO_SEITE)) end

local function teile() return #(qrTexte(qrPaket)) end

knoepfe = function()
  local b, f = {}, {}
  local function k(label, icon, fn) b[#b + 1] = { label = label, icon = icon }; f[#f + 1] = fn end
  if ansicht == "qr" then
    local n = teile()
    if n > 1 then k("", "chevron_left", function() qrTeil = (qrTeil - 2) % n + 1; kumiki.redraw() end) end
    k("Fertig", "check", function() zeige(qrZurueck) end)
    if n > 1 then k("", "chevron_right", function() qrTeil = qrTeil % n + 1; kumiki.redraw() end) end
  elseif ansicht == "pakete" then
    k("", "arrow_back", function() zeige("heute") end)
    if seiten() > 1 then
      k("", "chevron_left", function() listeSeite = (listeSeite - 2) % seiten() + 1; kumiki.redraw() end)
      k("", "chevron_right", function() listeSeite = listeSeite % seiten() + 1; kumiki.redraw() end)
    end
    if belegt() > 0 then k("Alles löschen", "delete", function() zeige("loeschen") end) end
  elseif ansicht == "loeschen" then
    k("Abbrechen", "close", function() zeige("pakete") end)
    k("Löschen", "delete", alleLoeschen)
  else
    if not lauf then
      k("Beginnen", "play_arrow", function() beginnen(); knoepfe(); kumiki.redraw() end)
    else
      k(lauf.z and "Weiter" or "Pause", lauf.z and "play_arrow" or "pause", function() pauseUmschalten(); knoepfe(); kumiki.redraw() end)
      k("Beenden", "stop", function() beenden(); knoepfe(); kumiki.redraw() end)
    end
    k("", "qr_code_2", paketErstellen)
    k("", "format_list_bulleted", function() listeSeite = 1; zeige("pakete") end)
  end
  aktionen = f
  kumiki.buttons(b)
end

function on_start()
  uebernehmen()
  tageswechsel()
  knoepfe()
  kumiki.redraw()
end

function on_config()
  knoepfe()
  kumiki.redraw()
end

function on_button(i)
  if aktionen[i] then aktionen[i]() end
end

function on_touch(x, y, art)
  if art ~= "tap" then return end
  if ansicht == "heute" or ansicht == "woche" then
    zeige(ansicht == "heute" and "woche" or "heute")
  elseif ansicht == "pakete" then
    if y < 40 then return end
    local zeile = (y - 40) // 46 + 1
    local idx = (listeSeite - 1) * PRO_SEITE + zeile -- 1 = offenes Paket, dann neueste zuerst
    local gesamt = paketAnzahl() + 1
    if zeile < 1 or zeile > PRO_SEITE or idx > gesamt then return end
    if idx == 1 then
      kumiki.notify("Offenes Paket – mit dem QR-Knopf abschließen")
    else
      qrPaket, qrTeil, qrZurueck = gesamt - idx + 1, 1, "pakete"
      zeige("qr")
    end
  end
end

function on_tick()
  tageswechsel()
  if lauf and (ansicht == "heute" or ansicht == "woche") then kumiki.redraw() end
end

-- ------------------------------------------------------------------ Zeichnen
-- größte Schrift, die in die Breite passt
local function passend(text, breite, ...)
  local fonts = { ... }
  for _, f in ipairs(fonts) do
    if ui.textwidth(text, f) <= breite then return f end
  end
  return fonts[#fonts]
end
local HOEHE = { num = 48, xl = 34, l = 26 }

local function zeichneHeute(w, h)
  local arbeit, pause = heute()
  -- passt sich der Höhe an: mit vier Knöpfen (zwei Reihen) bleibt weniger Platz
  local r = math.max(46, math.min(86, (h - 98) // 2))
  local cx, cy = w / 2, r + 12
  local innen = 2 * r - 28
  -- Ring = Minutenzeiger der aktuellen Stunde (läuft sichtbar mit wie bei einer Stoppuhr)
  ui.ring(cx, cy, r, 12, "surface2")
  local anteil = (arbeit % 3600) / 3600
  if anteil > 0.002 then ui.ring(cx, cy, r, 12, lauf and lauf.z and "muted" or "accent", 0, anteil * 360) end
  if lauf and lauf.z then
    local t = hms(os.time() - lauf.z)
    local f = passend(t, innen, "num", "xl", "l")
    ui.text(cx, cy - HOEHE[f] / 2 - 18, "Pause", "sb", "warn", "center")
    ui.text(cx, cy - HOEHE[f] / 2 + 2, t, f, "warn", "center")
    ui.text(cx, cy + HOEHE[f] / 2 + 8, "Arbeit " .. hms(arbeit), "xs", "muted", "center")
  else
    local t = hms(arbeit)
    local f = passend(t, innen, "num", "xl", "l")
    ui.text(cx, cy - HOEHE[f] / 2 - 8, t, f, lauf and "text" or "muted", "center")
    ui.text(cx, cy + HOEHE[f] / 2 + 2, "heute", "s", "muted", "center")
  end
  local zeile, farbe
  if lauf and lauf.z then zeile, farbe = "Pausen heute " .. hm(pause) .. " h", "warn"
  elseif lauf then
    zeile, farbe = "Läuft" .. (pause >= 60 and (" · Pausen " .. hm(pause) .. " h") or ""), "accent"
  elseif arbeit > 0 then zeile, farbe = "Beendet – Beginnen zählt weiter", "muted"
  else zeile, farbe = "Noch nicht begonnen", "muted" end
  ui.text(cx, cy + r + 10, zeile, lauf and "sb" or "s", farbe, "center")
  local summe = woche()
  local oa = paketInfo(paketAnzahl() + 1).a + laufArbeit()
  ui.line(0, h - 30, w, h - 30, 1, "border")
  ui.text(0, h - 22, "Woche " .. hm(summe) .. " h", "xs", "muted")
  ui.text(w, h - 22, "Paket " .. (paketAnzahl() + 1) .. ": " .. hm(oa) .. " h", "xs", "muted", "right")
end

local function zeichneWoche(w, h)
  local summe, werte, heuteNr = woche()
  local max = 3600
  for _, v in ipairs(werte) do max = math.max(max, v) end
  ui.text(0, 4, "Diese Woche", "m", "text")
  ui.text(w, 8, hm(summe) .. " h", "sb", "accent", "right")
  local top, unten = 50, h - 30
  local bw = (w - 6 * 10) / 7
  for i = 1, 7 do
    local x = (i - 1) * (bw + 10)
    local hh = (unten - top) * werte[i] / max
    ui.rect(x, top, bw, unten - top, "surface", 8)
    if hh > 2 then ui.rect(x, unten - hh, bw, hh, i == heuteNr and "accent" or "muted", 8) end
    ui.text(x + bw / 2, unten + 6, WT_MO[i], "xs", i == heuteNr and "accent" or "muted", "center")
    if werte[i] > 0 then ui.text(x + bw / 2, math.max(top, unten - hh - 20), hm(werte[i]), "xs", "text", "center") end
  end
end

local function zeichneQr(w, h)
  local groesse = math.min(w, h - 18)
  local budget = budgetFuer(groesse)
  if budget ~= qrBudget then
    qrBudget = budget
    knoepfe() -- Anzahl der Teile kann sich ändern
  end
  local texte, info, art = qrTexte(qrPaket)
  if qrTeil > #texte then qrTeil = 1 end
  local wie = art == "ansicht" and "im WLAN scannen" or (perMail() and "= E-Mail" or "kein WLAN: E-Mail")
  local p = "Paket " .. qrPaket
  local wahl = #texte > 1
      and { p .. " · Teil " .. qrTeil .. "/" .. #texte .. " · " .. wie, p .. " · Teil " .. qrTeil .. "/" .. #texte }
      or { p .. " · " .. spanne(info.tage) .. " · " .. hm(info.a) .. " h · " .. wie, p .. " · " .. hm(info.a) .. " h · " .. wie,
        p .. " · " .. spanne(info.tage) .. " · " .. hm(info.a) .. " h" }
  local titel = wahl[#wahl]
  for _, t in ipairs(wahl) do
    if ui.textwidth(t, "xs") <= w then titel = t; break end
  end
  ui.textbox(0, 0, w, titel, "xs", "muted", "center", 1)
  local px, err = ui.qr(texte[qrTeil], w / 2, 18 + groesse / 2, groesse)
  if not px then ui.textbox(10, h / 2, w - 20, err or "QR-Code nicht möglich", "s", "bad", "center") end
end

local function zeichnePakete(w, h)
  local n = paketAnzahl()
  ui.text(0, 2, "Pakete", "m", "text")
  local prozent = math.floor(belegt() * 100 / PLATZ + 0.5)
  ui.text(w, 8, anz(anzahl(), "Sitzung", "Sitzungen") .. " · Speicher " .. prozent .. " %", "xs", prozent > 85 and "warn" or "muted", "right")
  local gesamt = n + 1
  local erste = (listeSeite - 1) * PRO_SEITE + 1
  for z = 0, PRO_SEITE - 1 do
    local idx = erste + z
    if idx > gesamt then break end
    local y = 40 + z * 46
    local nr = gesamt - idx + 1 -- idx 1 = offenes Paket (Nummer n+1)
    local info = paketInfo(nr)
    local offen = nr == gesamt
    local a = info.a + (offen and laufArbeit() or 0)
    ui.rect(0, y, w, 40, "surface", 12)
    ui.icon(offen and "hourglass_empty" or "qr_code_2", 20, y + 20, 24, offen and "muted" or "accent")
    ui.text(40, y + 3, offen and ("Paket " .. nr .. " · offen") or ("Paket " .. nr), "sb", "text")
    local unter = #info.tage > 0 and (spanne(info.tage) .. " · " .. #info.tage .. (#info.tage == 1 and " Tag" or " Tage"))
        or (offen and (lauf and "läuft gerade" or "noch leer") or "–")
    ui.textbox(40, y + 21, w - 110, unter, "xs", "muted", "left", 1)
    ui.text(w - (offen and 10 or 28), y + 11, hm(a) .. " h", "sb", offen and "muted" or "text", "right")
    if not offen then ui.icon("chevron_right", w - 12, y + 20, 24, "muted") end
  end
  if n == 0 then
    ui.textbox(0, 40 + 50, w, "Noch keine Pakete. Der QR-Knopf fasst alles bisher Erfasste zu einem Paket zusammen und zeigt es als QR-Code.", "s", "muted", "center")
  end
  if seiten() > 1 then ui.text(w / 2, h - 16, "Seite " .. listeSeite .. "/" .. seiten(), "xs", "muted", "center") end
end

local function zeichneLoeschen(w, h)
  ui.icon("delete", w / 2, 30, 32, "bad")
  local th = ui.textbox(0, 56, w, "Alle gespeicherten Arbeitszeiten und Pakete löschen?", "m", "text", "center")
  ui.textbox(10, 56 + th + 12, w - 20, anz(anzahl(), "Sitzung", "Sitzungen") .. " in " .. anz(paketAnzahl(), "Paket", "Paketen") .. ", " ..
    string.format("%.1f", belegt() / 1024) .. " KB. Das lässt sich nicht rückgängig machen – vorher ggf. die QR-Codes scannen.",
    "s", "muted", "center")
end

function on_draw()
  local w, h = ui.width(), ui.height()
  if not kumiki.time().valid and (ansicht == "heute" or ansicht == "woche") then
    ui.icon("schedule", w / 2, h / 2 - 30, 64, "muted")
    ui.textbox(10, h / 2 + 20, w - 20, "Warte auf die Uhrzeit … (WLAN nötig)", "s", "muted", "center")
    return
  end
  if ansicht == "qr" then zeichneQr(w, h)
  elseif ansicht == "pakete" then zeichnePakete(w, h)
  elseif ansicht == "loeschen" then zeichneLoeschen(w, h)
  elseif ansicht == "woche" then zeichneWoche(w, h)
  else zeichneHeute(w, h) end
end

-- Kachel unter den Augen
function on_face()
  local w, h = ui.width(), ui.height()
  local arbeit = heute()
  local farbe = lauf and (lauf.z and "warn" or "accent") or "muted"
  local breit, hoch = w > 200, h > 120
  local oy = hoch and math.max(0, (h - 112) // 2) or math.max(0, (h - 72) // 2)
  ui.circle(6, oy + 12, 5, farbe)
  ui.text(18, oy + 3, lauf and (lauf.z and "Pause" or "Arbeitet") or "Arbeitszeit", "xs", farbe)
  if lauf and lauf.z then
    ui.text(0, oy + 24, hms(os.time() - lauf.z), breit and "xl" or "l", "warn")
  else
    ui.text(0, oy + 24, (breit and hms or hm)(arbeit) .. (breit and "" or " h"), breit and "xl" or "l", lauf and "text" or "muted")
  end
  if breit then
    ui.text(w, oy + 3, lauf and lauf.z and ("Arbeit " .. hm(arbeit) .. " h") or "heute", "xs", "muted", "right")
  end
  if hoch then
    local summe = woche()
    local offen = paketInfo(paketAnzahl() + 1).a + laufArbeit()
    ui.line(0, oy + 82, w, oy + 82, 1, "border")
    if breit then
      ui.text(0, oy + 92, "Woche " .. hm(summe) .. " h", "xs", "muted")
      ui.text(w, oy + 92, "Paket " .. hm(offen) .. " h", "xs", "muted", "right")
    else
      ui.text(0, oy + 92, "Woche " .. hm(summe) .. " h", "xs", "muted")
    end
  end
end
