#!/bin/bash
# Build the Twitch app for host (SDL2 desktop) or TV (armv7l, DirectFB+GLES).
# Usage: build.sh [host|tv]   (default: host)
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
cd "$root/buildenv/pso"
rev=e3116ec7db33f3e1cf13f167e38e99135d6a4ab4
up=$PWD/upstream-$rev
mode=${1:-host}
dest=$PWD/$mode-twitch
base=$PWD/$mode           # reuse pso-menu's dep build (include/lib)
mkdir -p "$dest/bin"
flags=(-std=gnu11 -O2 -fno-lto -ffunction-sections -fdata-sections -Wall -Wextra
    -Wno-unused-function -I"$base/include" -I"$here" -I"$up" -I"$up/include" -I"$up/src"
    -Wl,--gc-sections)
json=("$base/lib/libjansson.a" -lm)
case "$mode" in
    host)
        cc=(gcc)
        read -ra libs <<<"$(pkg-config --cflags --libs sdl2 SDL2_ttf)"
        ;;
    tv)
        cc=("$PWD/cross/ziglang/zig" cc -target arm-linux-gnueabi.2.18 -mcpu=cortex_a5 -s)
        b=$root/.buildenv
        flags+=(-DPSO_TV -D_FILE_OFFSET_BITS=64 -fPIC -pie -Wl,-T,"$here/arm.ld"
            -I"$b/DirectFB-1.4.3/include" -I"$b/DirectFB-1.4.3/lib"
            -I"$base/include/SDL2" -I"$base/include/freetype2" -I"$PWD/SDL2_ttf-2.24.0"
            -include "$here/glshim.h")
        graphics=(-L"$b/mslib" -ldirectfb -lEGL -Wl,-rpath,/mslib -Wl,--allow-shlib-undefined)
        libs=("$PWD/SDL2_ttf-2.24.0/SDL_ttf.c" "$base/lib/libfreetype.a" "$base/lib/libSDL2.a"
            -lpthread -ldl -lrt "${graphics[@]}")
        ;;
    *) exit 2 ;;
esac
extra=()
if [[ $mode == tv ]]; then extra=("$here/glrenderer.c"); fi
"${cc[@]}" "${flags[@]}" \
    "$here"/{twitch,api,player,display}.c \
    "$here/../pso-menu/render_fast.c" \
    "$up"/src/{core,widgets,control_icons,i18n,ui_navigation,ui_feedback,ui_settings,ui_window,theme_file,crt,layout,input,config,text,extra,image,filter,cyber,retro_settings,terminal_stub}.c \
    "${extra[@]}" "${libs[@]}" "${json[@]}" -o "$dest/bin/twitch"
if [[ $mode == tv ]]; then
    patchelf --replace-needed "$b/mslib/libEGL.so" libEGL.so "$dest/bin/twitch"
    patchelf --set-rpath /mslib "$dest/bin/twitch"
fi
chmod 755 "$dest/bin/twitch"
echo "built $dest/bin/twitch"
