#!/bin/bash
# build.sh -- build Ghost for Linux. Output: host/ghost (with an SDL window if SDL3 is found; Ubuntu 24.04 has no SDL3
# package, so host/linux/sdl/ -- SDL3 built from its source, see make_linux_release.sh -- is used when present).
# The program looks for libSDL3.so.0 in its own folder first (rpath $ORIGIN), then the system's.
set -e
cd "$(dirname "$0")/.."
bash gen_code.sh || exit 1         # the translated game code (c/gen) is made from your own ROM first
[ -f host/linux/sdl/lib/pkgconfig/sdl3.pc ] && export PKG_CONFIG_PATH="$PWD/host/linux/sdl/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
# Ghost is C++17 (since 2026-12-01). Third-party parts written in C (Musashi, SoftFloat, the Nuked YM chip) are
# compiled as C on their own and linked in; ymfm (the YM2151) is C++ already.
OBJ=$(mktemp -d)
for f in host/musashi/m68kcpu.c host/musashi/m68kops.c host/musashi/m68kdasm.c host/musashi/softfloat/softfloat.c host/ym/ym3438.c; do
    gcc -std=c99 -O2 -w -c -o $OBJ/$(basename $f .c).o $f
done
g++ -std=c++14 -O2 -c -o $OBJ/ymfm_opm.o host/ymfm/ymfm_opm.cpp
SRC="host/g4host.cpp host/g4audio.cpp host/g4net.cpp host/g4mods.cpp host/g4music.cpp host/g4extract.cpp host/g4launch.cpp host/g4data.cpp host/matdisc.cpp host/chd.cpp host/g2run.cpp host/g2pics.cpp host/g2walls.cpp host/g2levels.cpp host/g2attract.cpp host/g1colours.cpp host/g4pack.cpp host/g4upscale.cpp host/g2sfx.cpp host/nesrooms.cpp host/nesmusic.cpp host/ym2151_wrap.cpp c/g4_bits.cpp c/g4_password.cpp c/g4_password_b.cpp c/g4_dispatch.cpp c/g4_main.cpp c/g4_level.cpp c/g4_levelend.cpp c/gen/*.cpp c/gen_z80/g4_z80.cpp"
if pkg-config --exists sdl3 2>/dev/null; then            # with SDL3 installed: a window, sound, gamepads
    g++ -std=c++17 -O2 -DG4_TICK -DG4_SDL $(pkg-config --define-prefix --cflags sdl3) -o host/ghost $SRC $OBJ/*.o $(pkg-config --define-prefix --libs-only-L sdl3) -lSDL3 -Wl,-rpath,'$ORIGIN:$ORIGIN/linux/sdl/lib' -static-libgcc -static-libstdc++ -lm
else
    echo "note: SDL3 not found -- building without a window or sound (tests only). For the real game run:"
    echo "      bash host/get_sdl.sh linux    and build again"
    g++ -std=c++17 -O2 -DG4_TICK -o host/ghost $SRC $OBJ/*.o -static-libgcc -static-libstdc++ -lm
fi
rm -rf $OBJ
echo "built host/ghost"
