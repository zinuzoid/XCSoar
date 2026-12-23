#!/bin/bash
# usage: emulator.sh start | wait | redirect HOST... | ui-stop | ui-start | status | stop
. "$(dirname "$0")/env.sh"

starts() { T=15 a shell getprop sys.system_server.start_count 2>/dev/null | tr -d '\r'; }
# published services appear one by one, sys.boot_completed alone proves little
ui_ready() {
  T=20 a shell 'for s in input window package activity; do service check $s | grep -q ": found" || exit 1; done
    ip route get 10.0.2.2 2>/dev/null | grep -q dev || exit 1
    [ "$(cut -d. -f1 /proc/loadavg)" -lt 6 ]' >/dev/null 2>&1
}
wait_ui() { # $1=initial system start count, "" to ignore restarts
  # poll rarely: the checks themselves cost the emulator time
  local t0=$SECONDS last=$1 now
  while [ $((SECONDS - t0)) -lt "${LIMIT:-1200}" ]; do
    now=$(starts)
    if [ -n "$last" ] && [ -n "$now" ] && [ "$now" -gt "$last" ]; then
      echo "note: Android restarted its system process ($last -> $now)"; last=$now
    fi
    ui_ready && { echo "Android UI ready after $((SECONDS - t0))s"; return 0; }
    sleep 20
  done
  echo "Android UI not ready after ${LIMIT:-1200}s"; return 1
}

case $1 in
start)
  [ "$(pgrep -fc 'qemu-system')" = 0 ] || die "already running"
  if [ -w /dev/kvm ]; then accel=on; else
    accel=off; export ANDROID_I_WANT_MY_TCG=yes   # the emulator refuses without it
    echo "no KVM: software emulation, expect minutes instead of seconds"; fi
  T=20 a start-server 2>/dev/null
  setsid nohup "$SDK/emulator/emulator" -avd "$AVD" -no-window -no-audio -no-boot-anim \
    -no-snapshot -accel $accel -gpu swiftshader_indirect -cores 2 -memory 3072 \
    -writable-system > "$EMU_WORK/emulator.log" 2>&1 < /dev/null &
  # a new device stays "offline" for a minute or more on its first boot
  sleep 10
  for i in $(seq 60); do
    T=5 a get-state 2>/dev/null | grep -q device && break
    [ "$(pgrep -fc 'qemu-system')" = 0 ] && { grep -E 'FATAL|ERROR' "$EMU_WORK/emulator.log"; die "the emulator exited"; }
    sleep 4
  done
  T=5 a get-state 2>/dev/null | grep -q device || die "no connection to the emulator after 5 minutes"
  echo "emulator is up, Android is booting" ;;
wait) wait_ui 1 ;;
redirect) # make host names resolve to this machine, for a fake server on its port
  shift; { echo "127.0.0.1 localhost"; for h; do echo "10.0.2.2 $h"; done; } > "$EMU_WORK/hosts"
  T=20 a root >/dev/null; sleep 3; T=30 a wait-for-device
  a push "$EMU_WORK/hosts" /data/local/tmp/hosts >/dev/null 2>&1 || die "push failed"
  a shell 'setenforce 0; umount /system/etc/hosts 2>/dev/null; mount -o bind /data/local/tmp/hosts /system/etc/hosts; cat /system/etc/hosts' ;;
ui-stop) T=20 a root >/dev/null; sleep 3; T=30 a wait-for-device; T=30 a shell stop; echo "UI layer stopped" ;;
ui-start) T=30 a shell start; sleep 60; wait_ui "" ;;
status) echo "state=$(T=5 a get-state 2>&1) system_starts=$(starts) load=$(T=10 a shell cat /proc/loadavg | cut -d' ' -f1)"
  T=10 a shell 'dumpsys window 2>/dev/null | grep mCurrentFocus' ;;
stop) T=20 a emu kill; for i in $(seq 10); do [ "$(pgrep -fc 'qemu-system')" = 0 ] && break; sleep 1; done
  T=5 a kill-server; echo "still running: $(pgrep -fc 'qemu-system')" ;;
*) die "usage: emulator.sh start | wait | redirect HOST... | ui-stop | ui-start | status | stop" ;;
esac
