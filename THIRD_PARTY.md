# Fremdbestandteile

KumiOS selbst steht unter der [MIT-Lizenz](LICENSE). Folgende enthaltene oder beim Build verwendete Bestandteile
behalten ihre eigenen Lizenzen:

| Bestandteil | Version | Lizenz | Ort im Repository |
|---|---|---|---|
| [Lua](https://www.lua.org) | 5.4.7 | MIT (Hinweis am Ende von `lua.h`) | `firmware/lib/lua/` |
| [esptool-js](https://github.com/espressif/esptool-js) (Espressif) | 0.7.1 | Apache-2.0 | `tools/vendor/esptool-js/` (im Installer eingebettet) |
| [Inter](https://github.com/rsms/inter) (Schrift) | Variable | SIL Open Font License 1.1 | `tools/fonts/Inter-Variable.ttf`, `tools/fonts/Inter-OFL.txt`; gerendert in `firmware/src/gfx/fonts_data.h` |
| [Material Symbols Rounded](https://github.com/google/material-design-icons) (Google) | – | Apache-2.0 | `tools/fonts/MaterialSymbolsRounded.ttf`, `tools/fonts/MaterialSymbols-LICENSE.txt`; gerendert in `firmware/src/gfx/icons.h` |
| [ArduinoJson](https://arduinojson.org) | 7.x | MIT | beim Build über PlatformIO geladen |
| [Arduino-ESP32](https://github.com/espressif/arduino-esp32) / [ESP-IDF](https://github.com/espressif/esp-idf) | 4.0 / 6.x | Apache-2.0 | beim Build über PlatformIO (pioarduino) geladen; Teil der Firmware-Binärdateien |
| [libhelix-mp3](https://github.com/chmorgan/libhelix-mp3) | – | RealNetworks Public Source License (RPSL) / RCSL | Teil von Arduino-ESP32, MP3-Dekodierung |
| ESP-IDF `qrcode` (nach Project Nayuki) | – | MIT / Apache-2.0 | Teil von ESP-IDF, QR-Codes |
| AirPort-Express-Schlüssel aus [shairport-sync](https://github.com/mikebrady/shairport-sync) (James Laird, Mike Brady) | – | MIT | `firmware/src/board/airplay_key.h` (öffentlich bekannter RSA-Schlüssel für AirPlay 1) |

Die Hardware-Details stammen aus dem Herstellerbeispiel (LCDwiki, ST77922) sowie den Projekten
[jlmeredith/ES3C35P](https://github.com/jlmeredith/ES3C35P) und [JasonBolbach/ES3C35P](https://github.com/JasonBolbach/ES3C35P).
Das Widget-Format folgt dem öffentlichen Kumiki-Widget-SDK.

KumiOS ist kein offizielles Kumiki-Produkt und enthält keine Kumiki-Firmware.
