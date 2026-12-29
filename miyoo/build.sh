#!/bin/sh
# Cross-build for the Miyoo Mini (Cortex-A7, glibc). Needs: pip install ziglang
# Leaves the folder to copy on the SD card in build-miyoo/App/VDreamTest.
set -e
cd "$(dirname "$0")/.."
OUT=${OUT:-build-miyoo}; TARGET=${TARGET:-"-target arm-linux-gnueabihf.2.23 -mcpu=cortex_a7"}; OPT=${OPT:--O3}
STRIP=${STRIP--s}; APP=$OUT/App/VDreamTest; mkdir -p "$OUT/App"
SRC=$(sed -n '/^set(VDREAM_CORE_SOURCES/,/^)/p' core/CMakeLists.txt | tr -d '\r' | grep '\.c$' | sed 's|^[[:space:]]*|core/|')
RC=3rdparty/rcheevos/src
cp -r miyoo/VDreamTest "$OUT/App/"
mkdir -p "$APP/roms" "$APP/bios"
cp LICENSE "$APP/LICENSE.txt"
${PYTHON:-python3} -m ziglang cc $TARGET $OPT ${LTO--flto} -std=gnu11 -DNDEBUG -DRC_STATIC -DRC_DISABLE_LUA -Wall \
	-Wno-unused-function -Wno-unused-variable -ffunction-sections -Wl,--gc-sections $STRIP -fno-sanitize=undefined \
	-Icore -I3rdparty/rcheevos/include miyoo/main.c $SRC \
	$(find $RC/api $RC/client $RC/hash $RC/runtime $RC/util -name '*.c') $EXTRA -o "$APP/vdream-miyoo" -lm -lpthread -ldl
chmod +x "$APP/launch.sh" "$APP/vdream-miyoo"
