# Shared settings; sourced by the other scripts.
SKILL_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
REPO=$(git -C "$SKILL_DIR" rev-parse --show-toplevel)
EMU_WORK=${EMU_WORK:-/tmp/xcsoar-emulator}   # everything generated goes here
TREE=$EMU_WORK/tree                          # scratch checkout that gets built
SDK=$HOME/opt/android-sdk-linux              # same paths as ide/provisioning
NDK=$HOME/opt/android-ndk-r27c
ADB=$SDK/platform-tools/adb
API=${API:-30}
AVD=xcsoar$API
PKG=com.zinuzoid.xcsoar_jet
ACTIVITY=org.xcsoar.testing.XCSoar
DATA=/sdcard/Android/media/$PKG
export ANDROID_HOME=$SDK ANDROID_SDK_ROOT=$SDK ANDROID_AVD_HOME=$EMU_WORK/avd
mkdir -p "$EMU_WORK" "$ANDROID_AVD_HOME"

# adb can hang for minutes on a busy emulator, so never call it unbounded
a() { timeout "${T:-30}" "$ADB" "$@"; }
die() { echo "ERROR: $*" >&2; exit 1; }
