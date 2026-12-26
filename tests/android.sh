#!/bin/sh
# Run inside an emulator: install, play LibreQuake briefly, take screenshots.
#   sh tests/android.sh app.apk testdata
set -ex
apk=$1
data=$2
app=org.quakec.engine
files=/sdcard/Android/data/$app/files
mkdir -p android-shots

adb install -r "$apk"
adb shell am start -W -n $app/.LauncherActivity
sleep 5
adb exec-out screencap -p > android-shots/1-launcher.png
adb shell mkdir -p $files/id1
adb push "$data/id1/pak0.pak" $files/id1/
adb push "$data/id1/pak1.pak" $files/id1/
adb shell am force-stop $app
adb shell am start -W -n $app/.LauncherActivity
sleep 3
# the Play button: find it on screen rather than guess
adb shell uiautomator dump /sdcard/ui.xml
adb pull /sdcard/ui.xml .
set -- $(python3 -c "import re; s=open('ui.xml').read(); m=re.search(r'text=\"(?:Play|PLAY)\"[^>]*bounds=\"\[(\d+),(\d+)\]\[(\d+),(\d+)\]\"', s); a=list(map(int,m.groups())); print((a[0]+a[2])//2, (a[1]+a[3])//2)")
adb shell input tap $1 $2
sleep 20
adb exec-out screencap -p > android-shots/2-title.png
adb shell pidof $app
# drawn by the OpenGL ES renderer, not the software one it falls back to
adb logcat -d | grep "quake.c: drawing with OpenGL ES"
# the game must be drawing a picture: not a black screen, not an error box
adb exec-out screencap > screen.raw
python3 - <<'PY'
raw = open('screen.raw', 'rb').read()
body = raw[16:] if len(raw) % 4 == 0 else raw[12:]
colours = {body[i:i + 3] for i in range(0, len(body) - 3, 4 * 101)}
print("colours on screen:", len(colours))
assert len(colours) > 60, "the screen is blank or nearly so"
PY
adb shell uiautomator dump /sdcard/ui.xml || true
adb pull /sdcard/ui.xml . || true
! grep 'android:id/message' ui.xml
# a tap opens the menu
adb shell input tap 1200 500
sleep 3
adb exec-out screencap -p > android-shots/3-menu.png
adb logcat -d > android-shots/logcat.txt
adb shell pidof $app
! grep -E "FATAL EXCEPTION|Fatal signal" android-shots/logcat.txt
