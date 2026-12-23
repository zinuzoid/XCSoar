#!/bin/bash
# Install host packages, NDK, SDK, emulator and system image; create the AVD.
# Safe to re-run: finished parts are skipped.
set -eo pipefail
. "$(dirname "$0")/env.sh"

curl -sS -m 20 -o /dev/null https://dl.google.com/android/repository/repository2-3.xml ||
  die "dl.google.com is not reachable: allow it for this environment first (see SKILL.md)"

export DEBIAN_FRONTEND=noninteractive
apt-get update -qq || true
apt-get install -y -qq --no-install-recommends make quilt cmake ninja-build \
  autoconf automake libtool gettext xsltproc librsvg2-bin imagemagick \
  vorbis-tools sox sqlite3 flex bison m4 unzip wget pkg-config \
  openjdk-17-jdk-headless fonts-dejavu openssl > "$EMU_WORK/apt.log" 2>&1 ||
  { tail -5 "$EMU_WORK/apt.log"; die "apt-get failed"; }

# the project's own script installs the versions it builds with
"$REPO/ide/provisioning/install-android-tools.sh" NDK SDK > "$EMU_WORK/sdk.log" 2>&1 ||
  { tail -5 "$EMU_WORK/sdk.log"; die "install-android-tools.sh failed"; }

IMG="system-images;android-$API;default;x86_64"
(yes 2>/dev/null || true) | "$SDK/cmdline-tools/bin/sdkmanager" --sdk_root="$SDK" \
  platform-tools emulator "$IMG" >> "$EMU_WORK/sdk.log" 2>&1 ||
  { tail -5 "$EMU_WORK/sdk.log"; die "sdkmanager failed"; }

if [ ! -d "$ANDROID_AVD_HOME/$AVD.avd" ]; then
  echo no | "$SDK/cmdline-tools/bin/avdmanager" --silent create avd \
    -n "$AVD" -k "$IMG" -d pixel > "$EMU_WORK/avd.log" 2>&1 || { cat "$EMU_WORK/avd.log"; die "avdmanager failed"; }
  cfg=$ANDROID_AVD_HOME/$AVD.avd/config.ini
  # avdmanager writes a system path the emulator rejects with this SDK layout;
  # the small screen keeps software rendering bearable and tap positions fixed
  sed -i -E '/^(image.sysdir.1|hw.ramSize|hw.lcd.(width|height|density)) *=/d' "$cfg"
  cat >> "$cfg" <<CFG
image.sysdir.1=system-images/android-$API/default/x86_64/
hw.ramSize=3072
hw.lcd.width=480
hw.lcd.height=800
hw.lcd.density=160
CFG
fi
echo "ready: NDK, SDK, emulator, AVD $AVD"
