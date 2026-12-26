#!/bin/bash
# app_smoke.sh app.apk rom.nds: installs the app on a running emulator, goes through its pages with the buttons, and fails when it crashes.
P=dev.recompds; mkdir -p screens; bad=0
adb() { timeout 90 adb "$@"; }        # an emulator that is gone is waited for else
key() { for k in "$@"; do adb shell input keyevent $k; sleep .4; done; }
alive() { [ "$(adb shell echo yes 2> /dev/null | tr -d '\r')" = yes ]; }
gone() { echo "FAILED $1: the emulator is gone, $2"; grep "$P\|OpenGLRenderer\|audio" screens/log.txt | tail -25 | cut -c1-200; exit 1; }
look() {       # look NAME ACTIVITY: a picture, and whether that page is in front and nothing has crashed
    sleep ${3:-2}
    alive || gone $1 before
    adb exec-out screencap -p > screens/$1.png
    alive || gone $1 "with the picture"
    # which window has the buttons, and what in it
    adb shell uiautomator dump /sdcard/ui.xml > /dev/null 2>&1
    echo "     $1: $(adb shell dumpsys window | grep -m1 mCurrentFocus | tr -d '\r' | sed 's/.*u0 //') | $(adb exec-out cat /sdcard/ui.xml | tr '>' '\n' | python3 -c "
import sys,re
t=sys.stdin.read().split('\n'); g=lambda l,k:(re.search(k+'=\"([^\"]*)\"',l) or [0,''])[1]
f=[l for l in t if 'focused=\"true\"' in l]
print('focus:',[(g(l,'text') or g(l,'content-desc') or g(l,'class'),g(l,'bounds')) for l in f],'texts:',[g(l,'text')[:28] for l in t if g(l,'text')][:14])")"
    top=$(adb shell dumpsys activity activities | grep -m1 -E "topResumedActivity|mResumedActivity")
    case "$top" in *$2*) echo "ok   $1";; *) echo "FAILED $1: in front is $top"; bad=1;; esac
    if adb logcat -d -s AndroidRuntime:E | grep -q "Process: $P"; then echo "FAILED $1: crashed"; adb logcat -d -s AndroidRuntime:E | tail -40; exit 1; fi
}
adb root; sleep 3; adb wait-for-device
# a screen that is wide by itself: whether an emulator turns when told to is luck, and the way through the pages is that of a wide one
adb shell wm size 1920x1080; adb shell wm density 400
adb shell settings put system accelerometer_rotation 0; adb shell settings put system user_rotation 0
adb shell settings put secure immersive_mode_confirmations confirmed
adb shell cmd uimode night yes
adb shell settings put global animator_duration_scale 1        # else the opening animation is left out
# the icon: how much of a picture has the colour of the handheld's lid, now and before it was drawn anew
seen() { adb exec-out screencap -p > screens/$1.png; python3 -c "
from PIL import Image
n=[0,0]
for r,g,b in Image.open('screens/$1.png').convert('RGB').getdata():
    n[0]+=abs(r-143)<14 and abs(g-102)<14 and abs(b-222)<14; n[1]+=abs(r-95)<14 and abs(g-221)<14 and abs(b-190)<14
print(*n)"; }
drawer() { adb shell input keyevent 3; sleep 2; adb shell input swipe 960 1000 960 200 300; sleep 3; }
if [ -f old.apk ]; then         # updated over a version with another icon, does the launcher show the new one?
    adb install old.apk > /dev/null; drawer; echo "     launcher before the update, new and old colour: $(seen icon_old)"
fi
adb install -r "$1" || exit 1
drawer; echo "     launcher after it: $(seen icon_new)"
adb shell am start -W -a android.settings.APPLICATION_DETAILS_SETTINGS -d package:$P > /dev/null; sleep 3
i=$(seen icon_info); if [ "${i%% *}" -gt 150 ]; then echo "ok   icon ($i)"; else echo "FAILED icon: $i"; bad=1; fi
adb shell input keyevent 3; sleep 1
# a sound of the player's own, as Settings keeps it
adb push android/app/src/main/res/raw/hello.ogg /data/local/tmp/in.ogg > /dev/null
adb shell "CLASSPATH=\$(pm path $P | head -1 | cut -d: -f2) app_process / $P.Tune /data/local/tmp/in.ogg /data/local/tmp/out.wav" 2>&1 | tail -3
n=$(adb shell stat -c %s /data/local/tmp/out.wav | tr -d '\r'); if [ "${n:-0}" -gt 300000 ]; then echo "ok   own sound, $n bytes"; else echo "FAILED own sound: $n"; bad=1; fi
adb logcat -c
# kept beside the pictures, to see what went on if the emulator goes away
command adb logcat > screens/log.txt & trap "kill $! 2> /dev/null" EXIT
U=$(adb shell stat -c %u /data/data/$P | tr -d '\r')
# the opening (a gradient of four colours on the stylus once brought the emulator down): a few times without sounds, then with them, then with a picture of it
opening() { adb shell am force-stop $P; adb shell "mkdir -p /data/data/$P/files; echo sound=$1 > /data/data/$P/files/settings.txt; chown -R $U:$U /data/data/$P/files; restorecon -R /data/data/$P"; adb shell am start -W -n $P/.LibraryActivity > /dev/null; }
for i in 1 2; do opening 0; sleep 10; alive || gone "opening without sounds, $i" ""; done; echo "ok   opening without sounds"
for i in 1 2; do opening 1; sleep 10; alive || gone "opening with sounds, $i" ""; done; echo "ok   opening with sounds"
opening 1; look opening LibraryActivity 2; look empty LibraryActivity 8
adb shell am force-stop $P
for i in 0 1 2 3 4 5 6; do
    D=/data/data/$P/files/games/TST$i-000$i
    adb shell mkdir -p $D; adb push "$2" $D/game.nds > /dev/null
    adb shell "echo name=Test $i > $D/mine.txt; echo last=17000000000$i > $D/played.txt; echo seconds=${i}000 >> $D/played.txt"
done
adb shell "chown -R $U:$U /data/data/$P/files; restorecon -R /data/data/$P"
adb shell am start -W -n $P/.LibraryActivity; look library LibraryActivity 10
key 22; look card LibraryActivity
key 99; look options LibraryActivity
key 4 100; look favourite LibraryActivity 1
key 108; look settings SettingsActivity 3
key 20 23; look graphics SettingsActivity
key 22 23; look choice SettingsActivity
key 4 4; look back LibraryActivity
key 19 20 96; look loading GameActivity 1
look game GameActivity 15
key 4; look menu GameActivity
key 20 23; look states GameActivity
key 4 20 20 20 23; look game_settings GameActivity 3
key 4 4; look resumed GameActivity
adb shell am force-stop $P
adb shell cmd uimode night no; adb shell am start -W -n $P/.LibraryActivity; look light LibraryActivity 5
adb shell wm size 1080x1920; look upright LibraryActivity 4
exit $bad
