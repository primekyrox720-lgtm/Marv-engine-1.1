#!/usr/bin/env bash
# Installe l'APK x86_64, lance le niveau de parking et prend des captures + logcat.
set -u
PKG=com.marv.engine
mkdir -p captures
APK=$(ls android/app/build/outputs/apk/debug/*.apk | head -1)
adb install -r "$APK" || { echo "::error::Installation de l'APK impossible"; exit 1; }

# Paysage force (le jeu est en sensorLandscape)
adb shell settings put system accelerometer_rotation 0
adb shell settings put system user_rotation 1

adb logcat -c
adb shell am start -W -n $PKG/android.app.NativeActivity

# Le rendu Vulkan est logiciel (SwiftShader) : on laisse le temps de charger les assets.
for t in 20 40 60; do
  sleep 20
  adb exec-out screencap -p > "captures/niveau_${t}s.png"
  echo "Capture ${t}s : $(stat -c%s "captures/niveau_${t}s.png") octets"
done

# Quartier du port (streaming) : on relance le jeu sur la route du port, de jour puis de nuit
for view in port port_night; do
  adb shell am force-stop $PKG
  adb shell setprop debug.marv.view $view
  adb shell am start -W -n $PKG/android.app.NativeActivity
  sleep 45
  adb exec-out screencap -p > "captures/${view}.png"
  echo "Capture ${view} : $(stat -c%s "captures/${view}.png") octets"
done
adb shell setprop debug.marv.view ""

adb logcat -d > captures/logcat.txt
adb shell dumpsys SurfaceFlinger --latency 2>/dev/null | head -5 > /dev/null

if ! adb shell pidof $PKG > /dev/null; then
  echo "::warning::Le jeu ne tourne plus apres 60 s (crash ?). Voir captures/logcat.txt"
fi
echo "---- Streaming ----"
grep -E "WorldStreamer|Streaming:" captures/logcat.txt | tail -20 || true
echo "---- Erreurs du moteur ----"
grep -E "VulkanEngine|WorldStreamer|Marv|FATAL|AndroidRuntime|DEBUG   :" captures/logcat.txt | grep -E " E |F |FATAL|crash" | tail -40 || true
exit 0
