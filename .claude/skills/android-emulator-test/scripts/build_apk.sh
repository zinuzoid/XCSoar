#!/bin/bash
# usage: build_apk.sh REF LABEL
# Build an x86_64 debug APK of a commit into $EMU_WORK/apk/LABEL.apk.
# REF "worktree" means the uncommitted state of tracked files.
set -eo pipefail
. "$(dirname "$0")/env.sh"
[ $# = 2 ] || die "usage: build_apk.sh REF LABEL"

# building starves the emulator until Android's watchdog kills its own system
[ "$(pgrep -fc 'qemu-system')" = 0 ] || die "stop the emulator first (emulator.sh stop)"

if [ "$1" = worktree ]; then
  sha=$(git -C "$REPO" stash create); sha=${sha:-$(git -C "$REPO" rev-parse HEAD)}
else
  sha=$(git -C "$REPO" rev-parse --verify "$1^{commit}")
fi

# a separate tree, so the patched build files can never end up in a commit
if [ ! -e "$TREE/.git" ]; then
  git -C "$REPO" worktree prune
  git -C "$REPO" worktree add --detach "$TREE" "$sha" >/dev/null 2>&1
else
  git -C "$TREE" checkout -q -- build
  git -C "$TREE" checkout -q --detach "$sha"
fi
git -C "$TREE" submodule update --init --depth 1 android/UsbSerial android/ioio lib/glm >/dev/null 2>&1 ||
  die "cannot fetch the submodules"

# make does not notice when a commit changes a library's version or patches
id=$(git -C "$TREE" rev-parse HEAD:build/python HEAD:build/thirdparty.py HEAD:lib | sha256sum)
[ "$id" = "$(cat "$EMU_WORK/libs.id" 2>/dev/null)" ] || rm -f "$TREE/output/ANDROID/x86_64/lib/stamp"
echo "$id" > "$EMU_WORK/libs.id"

python3 "$SKILL_DIR/scripts/prepare_sources.py" "$TREE" "$NDK" | tee "$EMU_WORK/sources.log"

# the commit shown in the app's log is compiled into this file only
touch "$TREE/src/Version.cpp"

# the Java sources still target release 7, which JDK 21 no longer accepts
export JAVA_HOME=/usr/lib/jvm/java-17-openjdk-amd64
export PATH=$JAVA_HOME/bin:$PATH
mkdir -p "$EMU_WORK/apk"
log=$EMU_WORK/build-$2.log
cd "$TREE"
make -j"$(nproc)" TARGET=ANDROIDX64 DEBUG=y USE_CCACHE=n \
  output/ANDROID/bin/XCSoar-debug.apk > "$log" 2>&1 || {
  grep -nE 'error:|\*\*\*|not found' "$log" | head -8; tail -5 "$log"; die "build failed, see $log"; }
cp output/ANDROID/bin/XCSoar-debug.apk "$EMU_WORK/apk/$2.apk"
echo "built $EMU_WORK/apk/$2.apk from ${sha:0:10}; libxcsoar.so $(unzip -p "$EMU_WORK/apk/$2.apk" lib/x86_64/libxcsoar.so | sha256sum | cut -c1-12)"
