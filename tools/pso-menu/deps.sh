#!/bin/bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$root/buildenv/pso"
cd "$root/buildenv/pso"
rev=e3116ec7db33f3e1cf13f167e38e99135d6a4ab4
src=${PSO_SOURCE:-"$root/../proto-pso-menu"}
if ! git -C "$src" cat-file -e "$rev^{commit}" 2>/dev/null; then
    src=$PWD/pso-source
    test -d "$src" || git clone --no-checkout https://github.com/wozt/proto-pso-menu.git "$src"
fi
if ! test -f "upstream-$rev/meson.build"; then
    dest=$(mktemp -d)
    git -C "$src" archive "$rev" | tar xf - -C "$dest"
    mv "$dest" "upstream-$rev"
fi
fetch() {
    local archive=${1##*/}
    test -f "$archive" || curl -fLSs "$1" -o "$archive.part" && {
        test -f "$archive" || mv "$archive.part" "$archive"
    }
    echo "$2  $archive" | sha256sum -c -
    test -d "$3" || tar xf "$archive"
}
fetch https://deb.debian.org/debian/pool/main/j/jansson/jansson_2.14.orig.tar.gz c739578bf6b764aa0752db9a2fdadcfe921c78f1228c7ec0bb47fa804c55d17b jansson-2.14
mode=${1:-host}
flags=(-GNinja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PWD/$mode")
case "$mode" in
    host) ;;
    ir) flags+=(-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=arm -DCMAKE_C_COMPILER=arm-linux-gnueabihf-gcc) ;;
    tv)
        fetch https://www.libsdl.org/release/SDL2-2.32.4.tar.gz f15b478253e1ff6dac62257ded225ff4e7d0c5230204ac3450f1144ee806f934 SDL2-2.32.4
        fetch https://www.libsdl.org/projects/SDL_ttf/release/SDL2_ttf-2.24.0.tar.gz 0b2bf1e7b6568adbdbc9bb924643f79d9dedafe061fa1ed687d1d9ac4e453bfd SDL2_ttf-2.24.0
        test -x cross/ziglang/zig || python3 -m pip install --no-deps --target ./cross ziglang==0.13.0
        flags+=(-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=arm
            "-DCMAKE_C_COMPILER=$PWD/cross/ziglang/zig;cc;-target;arm-linux-gnueabi.2.18;-mcpu=cortex_a7"
            -DCMAKE_C_FLAGS=-D_FILE_OFFSET_BITS=64
            -DCMAKE_AR=/usr/bin/arm-linux-gnueabihf-ar -DCMAKE_RANLIB=/usr/bin/arm-linux-gnueabihf-ranlib
            -DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=OFF)
        export PKG_CONFIG_LIBDIR="$PWD/tv/lib/pkgconfig" PKG_CONFIG_PATH=
        ;;
    *) exit 2 ;;
esac
build() {
    local dir=$mode-$1 source=$2
    shift 2
    cmake -S "$source" -B "$dir" "${flags[@]}" "$@"
    cmake --build "$dir" -j 6
    cmake --install "$dir"
}
build json jansson-2.14 -DJANSSON_EXAMPLES=OFF -DJANSSON_WITHOUT_TESTS=ON
if [[ $mode == tv ]]; then
    build ft SDL2_ttf-2.24.0/external/freetype -DFT_DISABLE_ZLIB=ON -DFT_DISABLE_BZIP2=ON \
        -DFT_DISABLE_PNG=ON -DFT_DISABLE_HARFBUZZ=ON -DFT_DISABLE_BROTLI=ON
    build sdl SDL2-2.32.4 -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF \
        -DSDL_X11=OFF -DSDL_WAYLAND=OFF -DSDL_KMSDRM=OFF -DSDL_DIRECTFB=OFF \
        -DSDL_OPENGL=OFF -DSDL_OPENGLES=OFF -DSDL_VULKAN=OFF -DSDL_LIBUDEV=OFF \
        -DSDL_JOYSTICK=OFF -DSDL_HAPTIC=OFF -DSDL_SENSOR=OFF -DSDL_HIDAPI=OFF \
        -DSDL_AUDIO=OFF -DSDL_DBUS=OFF -DSDL_IBUS=OFF -DSDL_FCITX=OFF \
        -DSDL_RPI=OFF -DSDL_OFFSCREEN=OFF -DSDL_DUMMYVIDEO=ON -DSDL_UNIX_CONSOLE_BUILD=ON
fi
