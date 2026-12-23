#!/bin/bash
# usage: build_native.sh LABEL MAIN.cpp [SOURCE.cpp ...]
# Link a command-line test for the emulator from MAIN.cpp, the given sources
# (relative to the scratch tree) and the static libraries of the APK that
# build_apk.sh built last.  Output: $EMU_WORK/native/LABEL
set -eo pipefail
. "$(dirname "$0")/env.sh"
[ $# -ge 2 ] || die "usage: build_native.sh LABEL MAIN.cpp [SOURCE.cpp ...]"
label=$1; main=$(realpath "$2"); shift 2
cd "$TREE"; mkdir -p "$EMU_WORK/native"
D=output/ANDROID/x86_64/dbg; L=$PWD/output/ANDROID/x86_64/lib/x86_64-linux-android
[ -f $D/io.a ] || die "run build_apk.sh first"
# there is no Java VM in a command-line program
printf '#include <jni.h>\nnamespace Java { JavaVM *jvm; }\n' > "$EMU_WORK/native/jvm.cpp"
"$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang++" -target "x86_64-linux-android$API" \
  -g -Og -std=c++20 -fPIC -fvisibility=hidden -w -DLIBCXX -D__STDC_VERSION__=199901L \
  -DHAVE_POSIX -DHAVE_VASPRINTF -DANDROID -DBIONIC -DBOOST_MATH_NO_LEXICAL_CAST \
  -DXCSOAR_VERSION='"test"' -DPRODUCT_NAME='"XCSoar"' \
  -I./src/unix -I./output/include -isystem "$(ls -d ./output/src/boost_*/ | head -1)" \
  -I./src -I./src/Engine -I./output/ANDROID/include -isystem "$L/include" \
  "$main" "$EMU_WORK/native/jvm.cpp" "$@" test/src/FakeLogFile.cpp src/net/SocketError.cxx src/Version.cpp \
  -o "$EMU_WORK/native/$label" -static-libstdc++ -Wl,--start-group \
  $D/{libhttp,async,libevent,libnet,liboperation,io,libos,libthread,util,time,fmt,zzip}.a \
  -L"$L/lib" -lcurl -lssl -lcrypto -lz -lcares -lfmt -Wl,--end-group -llog -lm
echo "built $EMU_WORK/native/$label from $(git log -1 --format=%h)"
