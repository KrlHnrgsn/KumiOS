#!/bin/bash
# Doppelklick im Finder: installiert KumiOS per USB auf das angeschlossene Gerät.
cd "$(dirname "$0")"
clear
echo ""
echo "   ●●  KumiOS-Installer"
echo ""
echo "   Schließe das Gerät jetzt per USB-C-Datenkabel an."
echo ""
read -p "   Bereit? Dann Enter drücken … " _
./kumi flash
echo ""
read -p "Fertig. Enter schließt dieses Fenster. " _
