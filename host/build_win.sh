#!/bin/bash
# build_win.sh -- build the native Gauntlet 4 host as a Windows program (gamepads via XInput /
# DirectInput need a Windows build: WSL does not see controllers). Needs the MinGW-w64 cross
# compiler (sudo apt install mingw-w64); SDL3 comes from host/win/sdl (the official SDL3 MinGW
# development package, SDL3-devel-3.4.20-mingw.tar.gz). Output: host/win/ghost.exe + SDL3.dll
# Icon: if host/win/ghost.ico exists (sizes up to 256x256), it becomes the program's icon (in
# Explorer, the window and the taskbar). Without it the program builds with no icon.
set -e
cd "$(dirname "$0")/.."
SDL=host/win/sdl/SDL3-3.4.20/x86_64-w64-mingw32
if [ ! -f $SDL/lib/libSDL3.dll.a ]; then
    echo "SDL3 for Windows is missing (it is not kept in the repository). Get it with:"
    echo "    bash host/get_sdl.sh win"
    echo "(downloads SDL's official SDL3-devel-3.4.20-mingw.tar.gz and unpacks it into host/win/sdl/)"
    exit 1
fi
command -v x86_64-w64-mingw32-g++ >/dev/null || { echo "The MinGW-w64 cross compiler is missing: sudo apt install mingw-w64"; exit 1; }
bash gen_code.sh || exit 1         # the translated game code (c/gen) is made from your own ROM first
# Ghost is C++17 (since 2026-12-01). Third-party parts written in C (Musashi, SoftFloat, the Nuked YM chip) are
# compiled as C on their own and linked in; ymfm (the YM2151) is C++ already.
OBJ=$(mktemp -d)
for f in host/musashi/m68kcpu.c host/musashi/m68kops.c host/musashi/m68kdasm.c host/musashi/softfloat/softfloat.c host/ym/ym3438.c; do
    x86_64-w64-mingw32-gcc -std=c99 -O2 -w -c -o $OBJ/$(basename $f .c).o $f
done
x86_64-w64-mingw32-g++ -std=c++14 -O2 -c -o $OBJ/ymfm_opm.o host/ymfm/ymfm_opm.cpp
SRC="host/g4host.cpp host/g4audio.cpp host/g4net.cpp host/g4mods.cpp host/g4music.cpp host/g4extract.cpp host/g4launch.cpp host/g4data.cpp host/matdisc.cpp host/chd.cpp host/g2run.cpp host/g2pics.cpp host/g2walls.cpp host/g2levels.cpp host/g2attract.cpp host/g1colours.cpp host/g4pack.cpp host/g4upscale.cpp host/g2sfx.cpp host/nesrooms.cpp host/nesmusic.cpp host/ym2151_wrap.cpp c/g4_bits.cpp c/g4_password.cpp c/g4_password_b.cpp c/g4_dispatch.cpp c/g4_main.cpp c/g4_level.cpp c/g4_levelend.cpp c/gen/*.cpp c/gen_z80/g4_z80.cpp"
# Resources: the icon (when present) and the usual Windows version block (Properties -> Details: name, description,
# version); the exe is linked without debug symbols (-s). User's choice 2026-12-08, after Windows Defender's
# machine-learning check ("Program:Win32/Contebrew.A!ml") blocked an unsigned build that had neither.
VER=$(sed -n 's/^#define GHOST_VERSION "\([0-9.]*\)".*/\1/p' host/g4launch.h); VC="$(echo "$VER" | tr . ,),0"
RES=$(mktemp --suffix=.o)
{
    [ -f host/win/ghost.ico ] && echo '1 ICON "ghost.ico"'
    echo "1 VERSIONINFO FILEVERSION $VC PRODUCTVERSION $VC FILEOS 0x40004 FILETYPE 1"
    echo 'BEGIN BLOCK "StringFileInfo" BEGIN BLOCK "040904B0" BEGIN'
    echo '  VALUE "FileDescription", "Ghost - a PC port of Gauntlet 4 (Mega Drive)"'
    echo "  VALUE \"FileVersion\", \"$VER\""
    echo '  VALUE "ProductName", "Ghost"'
    echo "  VALUE \"ProductVersion\", \"$VER\""
    echo '  VALUE "OriginalFilename", "ghost.exe"'
    echo '  VALUE "InternalName", "ghost"'
    echo 'END END BLOCK "VarFileInfo" BEGIN VALUE "Translation", 0x409, 1200 END END'
} > "$RES.rc"
(cd host/win && x86_64-w64-mingw32-windres -O coff -i "$RES.rc" -o "$RES") || { echo "resource step failed"; exit 1; }
rm -f "$RES.rc"
[ -f host/win/ghost.ico ] && echo "with icon host/win/ghost.ico and version $VER"
x86_64-w64-mingw32-g++ -std=c++17 -O2 -DG4_TICK -DG4_SDL -I$SDL/include \
    -s -o host/win/ghost.exe $SRC $OBJ/*.o $RES -L$SDL/lib -lSDL3 -lws2_32 -lm -static-libgcc -static-libstdc++ -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic
[ -n "$RES" ] && rm -f "$RES"
rm -rf $OBJ
cp $SDL/bin/SDL3.dll host/win/
echo "built host/win/ghost.exe"
