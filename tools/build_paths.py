"""
Entfernt lokale Pfade (z. B. den Benutzernamen im Home-Ordner) aus der Firmware.
__FILE__ steckt in Assert- und Fehlermeldungen; ohne diese Zuordnung stünde dort
der vollständige Pfad des Rechners, auf dem gebaut wurde. Läuft vor jedem Build.
"""
import os

Import("env")  # noqa: F821 – von PlatformIO bereitgestellt

home = os.path.expanduser("~")
if home and " " not in home:
    env.Append(CCFLAGS=["-ffile-prefix-map=%s=~" % home])  # noqa: F821
