#!/usr/bin/env bash
# Lance le mode football natif et capture le rendu Vulkan sur emulateur Android.
set -euo pipefail
PKG=com.marv.engine
mkdir -p captures
APK="$(find android/app/build/outputs/apk/debug -maxdepth 1 -name '*.apk' -print -quit)"
if [[ -z "$APK" ]]; then echo "::error::APK x86_64 introuvable"; exit 1; fi

adb install -r "$APK"
# NativeActivity est deja en sensorLandscape dans le manifeste. Ne pas forcer
# user_rotation : cela declenchait un changement de surface pendant l'initialisation Vulkan.
adb shell setprop debug.marv.view football
adb logcat -c
adb shell am force-stop "$PKG"
adb shell am start -W -n "$PKG/android.app.NativeActivity"

for t in 20 45 70; do
  sleep "$((t == 20 ? 20 : 25))"
  adb exec-out screencap -p > "captures/football_${t}s.png"
  test -s "captures/football_${t}s.png" || { echo "::error::Capture vide a ${t}s"; exit 1; }
  echo "Capture football_${t}s.png : $(stat -c%s "captures/football_${t}s.png") octets"
done

adb logcat -d > captures/football-logcat.txt
if ! adb shell pidof "$PKG" >/dev/null; then
  echo "::error::Marv Engine s'est arrete dans l'emulateur"
  grep -E "FATAL|Fatal signal|AndroidRuntime|Vulkan|MarvGame" captures/football-logcat.txt | tail -80 || true
  exit 1
fi

echo "---- Logs football / chargement GLB / erreurs ----"
grep -Ei "football|Sports_Male|Animation manquante|Vulkan|FATAL|Fatal signal|AndroidRuntime" captures/football-logcat.txt | tail -100 || true
