#!/bin/sh
# Cross-build for the Miyoo Mini (Cortex-A7, glibc). Needs: pip install ziglang
# Leaves the folder to copy on the SD card in miyoo/build-miyoo/App/VDream.
set -e
cd "$(dirname "$0")/.."
OUT=${OUT:-miyoo/build-miyoo}; TARGET=${TARGET:-"-target arm-linux-gnueabihf.2.23 -mcpu=cortex_a7"}; OPT=${OPT:--O3}
STRIP=${STRIP--s}; APP=$OUT/App/VDream; mkdir -p "$OUT/App"
SRC=$(sed -n '/^set(VDREAM_CORE_SOURCES/,/^)/p' core/CMakeLists.txt | tr -d '\r' | grep '\.c$' | sed 's|^[[:space:]]*|core/|')
VERSION=${VERSION:-$(git describe --tags --abbrev=0 2>/dev/null || true)}
[ -n "$VERSION" ] || VERSION=$(sed -n 's/^project(VDream VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
RC=3rdparty/rcheevos/src
cp -r miyoo/VDream "$OUT/App/"
mkdir -p "$APP/roms" "$APP/bios"
cp LICENSE "$APP/LICENSE.txt"
${PYTHON:-python3} -m ziglang cc $TARGET $OPT ${LTO--flto} -std=gnu11 -D_GNU_SOURCE -DNDEBUG -DAPP_VERSION="\"${VERSION#v}\"" -DRC_STATIC -DRC_DISABLE_LUA -Wall \
	-Wno-unused-function -Wno-unused-variable -ffunction-sections -Wl,--gc-sections $STRIP -fno-sanitize=undefined \
	-Icore -Icore/vsmile -I3rdparty/rcheevos/include miyoo/src/*.c $SRC \
	$(find $RC/api $RC/client $RC/hash $RC/runtime $RC/util -name '*.c') $EXTRA -o "$APP/vdream-miyoo" -lm -lpthread -ldl
chmod +x "$APP/launch.sh" "$APP/vdream-miyoo"
