---
name: android-emulator-test
description: Build XCSoar for Android and test it on an emulator inside a Claude Code cloud session, which has no KVM and restricted network access. Covers SDK/NDK setup, x86_64 APKs of two commits for a before/after comparison, native command-line tests against Android's C library, driving the full app with screenshots and logs, and a fake Skysight server. Use this whenever the user asks to test, reproduce, verify or screenshot something on Android or "on the emulator" from a cloud or remote session, asks whether a fix also works on Android, or wants an APK built in the cloud, even if they do not say "emulator".
---

# Test XCSoar on an Android emulator in a cloud session

A cloud container has no `/dev/kvm`, so Android runs in software emulation: it
works, but it is slow and easily upset. The scripts here encode what it takes
to get reliable results anyway.

`AGENTS.md` says not to build unless explicitly asked. A request to test on
Android is such a request; a request to merely change Android code is not.

## Choose the kind of test

| | Native test | Full app |
|---|---|---|
| What | a small program linked with the real XCSoar code | the real APK, driven by taps |
| Good for | logic, networking, files, threads, crashes, races | startup, settings, rendering, whole features |
| Speed | seconds per run | about a minute per run, after a 10 minute boot |
| Reliability | high, needs no Android UI | Android's UI may stall |

Prefer the native test when the code under test needs no UI, and run it first
even if you want both, because it does not need the 10 minute boot.

When verifying a fix, test the commit before it as well. A test that passes on
both sides has shown nothing.

## Steps

Run everything from the repository root. Measured on a 4-core session: setup
1 minute, first build 8, further builds under 1, emulator start 1, Android UI
10. Run the long ones in the background. Do not edit these scripts while one
of them is running, because bash reads them as it goes.

```bash
export EMU_WORK=<scratchpad>/emu    # all output, 3 GB; the SDK in ~/opt takes 6 GB
K=.claude/skills/android-emulator-test/scripts
```

### 1. Network access and setup

The SDK, NDK, emulator and system images exist only on `dl.google.com`, which
is not on the default allowlist. If it is blocked, call `get_environment`, then
`update_environment` with that one host. The user approves it on a card; it
applies to their future sessions too, so say so, and mention at the end that it
is still allowed.

```bash
$K/setup.sh
```

### 2. Build

```bash
$K/build_apk.sh <commit> before
$K/build_apk.sh <commit> after      # "worktree" = uncommitted tracked changes
```

This builds in a scratch checkout, never in the user's. The first build
compiles everything, later ones only what differs. APKs from CI are no
shortcut: GitHub serves artifacts from a storage host that is blocked too.

Some third-party sources are blocked as well. The script then uses substitutes
and prints `SUBSTITUTE` lines. Repeat those in your report.

**Finish all builds before starting the emulator.** Android's watchdog kills
its own system process when it gets no CPU for 60 seconds, which looks like
random missing services. `build_apk.sh` refuses to run beside the emulator.

### 3. Start the emulator

```bash
$K/emulator.sh start
$K/emulator.sh wait      # only needed for the full app
```

### 4a. Native test

Write a `main()` that calls the real code and replaces the few symbols it needs
from the rest of the app. `assets/native_skysight_request.cpp` is a working
example. `build_native.sh` uses the libraries of the *latest* APK build, so
build in pairs: APK before, native before, APK after, native after.

```bash
$K/build_native.sh before my_test.cpp src/Path/To/CodeUnderTest.cpp
$K/emulator.sh ui-stop                       # frees the CPU
adb=~/opt/android-sdk-linux/platform-tools/adb
$adb reverse tcp:8443 tcp:443                # device port -> port here
$adb push $EMU_WORK/native/before /data/local/tmp/
$adb shell 'mkdir -p /data/local/tmp/w; /data/local/tmp/before https://127.0.0.1:8443/status/ /data/local/tmp/w'
```

- With the UI stopped Android has no routes, so `10.0.2.2` is unreachable. Use
  `adb reverse` and `127.0.0.1`.
- Include a control case that must pass on every version, and treat the run as
  void if it fails. Otherwise a broken connection looks like a result.
- Android's C library often tolerates what aborts on Linux (a double
  `fclose()`, for example). "No crash" does not mean "no bug": check for the
  side effect, and repeat races often enough to compare counts.

`$K/emulator.sh ui-start` brings the UI back for the full app.

### 4b. Full app

```bash
$K/app.sh install before
FRESH=1 $K/app.sh run before-normal
```

`run` starts the app, dismisses "isn't responding" pop-ups, taps FLY, waits,
and writes `logcat.txt`, `screen.png`, `files.txt` and `xcsoar.log` to
`$EMU_WORK/results/<name>/`. Look at the screenshot yourself before believing
the summary line. Without `FRESH=1` the app keeps its data, which is how to
test a restart. Use `PROFILE=file.prf` for other settings; the keys are in
`src/Profile/Keys.hpp`. The display is 480x800, so for further steps use
`adb shell input tap X Y` with positions taken from a screenshot.

### 5. Servers

Do not test against a live service or with the user's account. For Skysight:

```bash
$K/mock_skysight.py start
$K/emulator.sh redirect skysight.io api.skysight.io   # after "wait"
$K/mock_skysight.py mode err500      # or err429, err404, ok
$K/mock_skysight.py log              # what the app asked for
```

`redirect` works for any host name, so another service only needs another
small server. Its map data covers Europe, and `run` puts the GPS there. With
the default data and position the map must be green around the glider and red
to the north-east, which checks colours and georeferencing at a glance. To
serve a real file, copy it to `$EMU_WORK/mock/data.nc` before `start`.

### 6. Clean up

```bash
$K/mock_skysight.py stop
$K/emulator.sh stop
git worktree remove --force $EMU_WORK/tree
```

## Report

Give the before/after comparison first, then what was not covered. Always true
of this setup: it is x86_64 and one Android version, not an ARM phone, and
nothing about speed or battery can be concluded from it.

If Android's UI does not become ready, or its system process keeps restarting
with nothing else running, report the native results and say the full app is
untested. Do not keep retrying.

## Problems and causes

| Symptom | Cause |
|---|---|
| `Software CPU emulation ... is not supported` | needs `ANDROID_I_WANT_MY_TCG=yes`; `emulator.sh` sets it |
| `Can't find service: input` after boot | the system process restarted; `emulator.sh status` shows `system_starts` rising. Something else was using the CPU |
| `pm install` hangs | Android is still settling; use `emulator.sh wait` first |
| `Source option 7 is no longer supported` | JDK 21 picked up instead of 17 |
| `not found in libs.py` | a library version changed; update the lists in `prepare_sources.py` |
| both APKs have the same size | normal, sizes are padded; `build_apk.sh` prints a hash of the library, which must differ |
