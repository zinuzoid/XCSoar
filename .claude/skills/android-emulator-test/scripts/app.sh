#!/bin/bash
# usage: app.sh install LABEL        install $EMU_WORK/apk/LABEL.apk
#        app.sh run NAME [SECONDS]   start in FLY mode, collect $EMU_WORK/results/NAME
# environment for "run":
#   PROFILE=file.prf   profile to use (default: assets/skysight.prf)
#   FRESH=1            delete the app's data directory first
#   GEO="LON LAT"      GPS position (default 8.0 47.0)
. "$(dirname "$0")/env.sh"

pid() { T=15 a shell pidof $PKG | tr -d '\r'; }
case $1 in
install)
  apk=$EMU_WORK/apk/$2.apk; [ -f "$apk" ] || die "no $apk"
  a shell am force-stop $PKG; a push "$apk" /data/local/tmp/app.apk >/dev/null 2>&1 || die "push failed"
  T=420 a shell pm install -r -g -t /data/local/tmp/app.apk ;;
run)
  name=$2; secs=${3:-25}; o=$EMU_WORK/results/$name; mkdir -p "$o"
  a shell am force-stop $PKG; sleep 2
  [ -n "$FRESH" ] && a shell "rm -rf $DATA"
  a shell "mkdir -p $DATA"; a push "${PROFILE:-$SKILL_DIR/assets/skysight.prf}" $DATA/default.prf >/dev/null 2>&1
  a emu geo fix ${GEO:-8.0 47.0} >/dev/null
  a logcat -c; a shell am start -n $PKG/$ACTIVITY >/dev/null 2>&1
  # the FLY/SIM screen follows the last OpenGL line
  for i in $(seq 25); do sleep 3; a logcat -d 2>/dev/null | grep -q 'XCSoar *: OpenGL:' && break; done; sleep 4
  for i in $(seq 10); do
    # a slow Android puts "isn't responding" pop-ups on top; tap "Wait"
    if a shell 'dumpsys window 2>/dev/null | grep mCurrentFocus' | grep -q 'Not Responding'; then
      a shell input tap 160 438; sleep 3; continue; fi
    a shell input tap 115 692; sleep 5     # FLY
    a logcat -d | grep -q 'Skysight load' && break
  done
  sleep "$secs"
  T=60 a logcat -d > "$o/logcat.txt"; a exec-out screencap -p > "$o/screen.png"
  a shell "cd $DATA && ls -lR" > "$o/files.txt" 2>&1; a pull $DATA/xcsoar.log "$o/" >/dev/null 2>&1
  echo "$name: version=$(grep -m1 -oE 'Starting XCSoar .*' "$o/logcat.txt" | sed 's/.*~//') started=$(grep -c 'Skysight load' "$o/logcat.txt") running=$(pid | grep -c .) crashes=$(grep -cE 'Fatal signal|FATAL EXCEPTION.*' "$o/logcat.txt")"
  echo "results in $o" ;;
*) die "usage: app.sh install LABEL | run NAME [SECONDS]" ;;
esac
