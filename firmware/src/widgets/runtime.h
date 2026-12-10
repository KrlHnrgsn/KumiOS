#pragma once
#include "widget.h"

namespace runtime {
bool start(Widget& w);         // Lua-Zustand erzeugen, main.lua laden, on_start()
void stop(Widget& w);
bool has(Widget& w, const char* fn);
bool call(Widget& w, const char* fn);                      // ohne Argumente
bool callInt(Widget& w, const char* fn, int v);
bool callStr(Widget& w, const char* fn, const char* s);
bool callHttp(Widget& w, int status, const char* body, size_t len, const char* err);
bool callPodcast(Widget& w, const char* body, size_t len, const char* err);  // on_podcast(url, folgen, titel, err)
bool callRecord(Widget& w, const int16_t* pcm, size_t samples, float level, const char* err);
bool callPlay(Widget& w, const char* err);
bool callTouch(Widget& w, int x, int y, const char* kind);
bool callDraw(Widget& w);
bool callFace(Widget& w);   // Kachel unter den Augen zeichnen
// Syntaxprüfung ohne Ausführung (für Installation)
bool checkSyntax(const String& code, String& err);
}  // namespace runtime
