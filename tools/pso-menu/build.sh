#!/bin/bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
cd "$root/buildenv/pso"
rev=e3116ec7db33f3e1cf13f167e38e99135d6a4ab4
up=$PWD/upstream-$rev
mode=${1:-host}
dest=$PWD/$mode
mkdir -p "$dest/bin"
flags=(-std=gnu11 -O3 -fno-lto -ffunction-sections -fdata-sections -Wall -Wextra -Wno-unused-function
    -I"$dest/include" -I"$here" -I"$up/include" -I"$up/src" -I"$up/examples/tv-launcher" -Wl,--gc-sections)
json=("$dest/lib/libjansson.a" -lm)
case "$mode" in
    ir)
        arm-linux-gnueabihf-gcc "${flags[@]}" -static -s -DPSO_SESSION \
            "$here/../irserv/irserv.c" "$here/config.c" "${json[@]}" -o "$dest/bin/irserv"
        exit ;;
    host)
        cc=(gcc)
        flags+=("-DPSO_HOME=\"$dest\"")
        read -ra libs <<<"$(pkg-config --cflags --libs sdl2 SDL2_ttf)"
        ;;
    tv)
        cc=("$PWD/cross/ziglang/zig" cc -target arm-linux-gnueabi.2.18 -mcpu=cortex_a5 -s)
        b=$root/.buildenv
        flags+=(-DPSO_TV -D_FILE_OFFSET_BITS=64 -fPIC -pie -Wl,-T,"$here/arm.ld"
            -I"$b/DirectFB-1.4.3/include" -I"$b/DirectFB-1.4.3/lib"
            -I"$dest/include/SDL2" -I"$dest/include/freetype2" -I"$PWD/SDL2_ttf-2.24.0"
            -include "$here/glshim.h")
        for dir in EGL GLES2 KHR; do
            test -d "$dest/include/$dir" || cp -r "/usr/include/$dir" "$dest/include/"
        done
        graphics=(-L"$b/mslib" -ldirectfb -lEGL -Wl,-rpath,/mslib -Wl,--allow-shlib-undefined)
        libs=("$PWD/SDL2_ttf-2.24.0/SDL_ttf.c" "$dest/lib/libfreetype.a" "$dest/lib/libSDL2.a"
            -lpthread -ldl -lrt "${graphics[@]}")
        ;;
    *) exit 2 ;;
esac
"${cc[@]}" "${flags[@]}" "$here/supervisor.c" "$here/config.c" "$here/oc.c" "${json[@]}" -o "$dest/bin/pso-supervisor"
if [[ $mode == tv ]]; then
    "${cc[@]}" "${flags[@]}" -DPSO_PATTERN "$here/../dfbtest/dfb2i.c" "${graphics[@]}" -lm -o "$dest/bin/dfb2i"
fi
python3 "$here/prepare.py" "$up" "$dest"
extra=()
if [[ $mode == tv ]]; then extra=("$here/glrenderer.c"); fi
"${cc[@]}" "${flags[@]}" -I"$dest" "$here"/{menu,config,display,oc}.c \
    "$up"/src/{core,widgets,control_icons,i18n,ui_navigation,ui_feedback,ui_settings,ui_window,theme_file,crt,layout,input,config,text,extra,image,filter,cyber,retro_settings,terminal_stub}.c \
    "$here/render_fast.c" "${extra[@]}" \
    "${libs[@]}" "${json[@]}" -o "$dest/bin/pso-menu"
if [[ $mode == tv ]]; then
    for binary in "$dest/bin/dfb2i" "$dest/bin/pso-menu"; do
        patchelf --replace-needed "$b/mslib/libEGL.so" libEGL.so "$binary"
        patchelf --set-rpath /mslib "$binary"
        chmod 755 "$binary"
    done
    # ocd: lightweight OC daemon, keeps clocks applied after menu exit.
    arm-linux-gnueabihf-gcc -O2 -static -s -DPSO_TV -I"$here" \
        "$here/ocd.c" "$here/oc.c" -o "$dest/bin/ocd"
    chmod 755 "$dest/bin/ocd"
    # psolaunch: standalone supervisor launcher for testing (no DFB).
    # Static: it must run before/independent of the uClibc runtime.
    arm-linux-gnueabihf-gcc -O2 -static -s "$here/psolaunch.c" -o "$dest/bin/psolaunch"
    chmod 755 "$dest/bin/psolaunch"
fi
chmod 755 "$dest/bin/pso-menu" "$dest/bin/pso-supervisor"
