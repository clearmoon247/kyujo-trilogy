#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
#
# Pokemon Stadium Trilogy - standalone build script for Linux, Windows, Android and Nintendo Switch.
#
#   ./build.sh --roms ~/Roms              Linux and Windows (the default)
#   ./build.sh linux --roms ~/Roms        only Linux        (also: windows, android, switch)
#   ./build.sh all --roms ~/Roms          all four platforms
#   ./build.sh --install-deps ...         install missing Debian/Ubuntu build packages via sudo apt
#
# Per-platform shortcuts are also provided:
#   ./build-linux.sh [--roms ~/Roms]
#   ./build-windows.sh [--roms ~/Roms]
#   ./build-android.sh [--roms ~/Roms]
#   ./build-switch.sh [--roms ~/Roms]
#
# --roms names the folder that holds your game files (or place them in ./roms/). Only Kyujo2 needs
# them while it is built (it is recompiled from your Pokemon Stadium 2 (USA) cartridge, and its menus
# take their letters from Pokemon Stadium (USA), any revision); Kyujo and Kyujo0 read theirs only when
# you play. .z64, .n64 and .v64 all work (your originals are never modified).
#
# Results:  dist/KyujoTrilogy-Linux/      (and KyujoTrilogy-Linux.tar.gz, KyujoTrilogy-x86_64.AppImage)
#           dist/KyujoTrilogy-Windows/    (and KyujoTrilogy-Windows.zip)
#           dist/KyujoTrilogy-Android.apk
#           dist/KyujoTrilogy-Switch/     (copy its "switch" folder to the SD card; also as a .zip)
# They contain the games' code: they are for you. Do not share them (see NOTICE.md).
#
# Settings: KYUJO_JOBS=<n> parallel jobs; KYUJO_YES=1 answer yes to questions; KYUJO_TRILOGY_WORK=<dir> for the
# downloaded tools and build cache (default .work, about 6 GB).
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
ROOT="$PWD"
WORK="${KYUJO_TRILOGY_WORK:-$ROOT/.work}"
LOGS="$WORK/logs"
mkdir -p "$WORK" "$LOGS"
# Ensure helper scripts are executable even if the source archive was unpacked without Unix execute bits.
chmod +x "$ROOT"/tools/*.sh "$ROOT"/tools/*.py 2>/dev/null || true

# ---- the pinned upstream decompilations (not stored in this repository; see NOTICE.md) --------------------------
# The three Kyujo ports (Kyujo, Kyujo0, kyujo2) are bundled directly in games/ so this repository is standalone
# and does not depend on any individual Kyujo GitHub repository or release existing.
S1US_DECOMP_URL=https://github.com/team-hippodrome/pokestadium.git
S1US_DECOMP_REV=8efced606b389f8ff2793ad52beddf60aba213ab
S1JP_DECOMP_URL=https://github.com/team-hippodrome/pokestadium0.git
S1JP_DECOMP_REV=35d7a615152f2fd074b6b6aeca62ae2361f551e1
S2DECOMP_URL=https://github.com/team-hippodrome/pokestadiumgs.git
S2DECOMP_REV=c0e10f23d90cc4f335b654711f13e53c2c07323b

# The supported dumps, by SHA-1 of the .z64 form.
SHA_S1US=ed7bef5a306f88c0a6e96b15e71fee2ef32058f3          # Pokemon Stadium (USA) Rev 0
SHA_S1US1=488bb6d112427823d77fcecdd9297fd86875263d         # Pokemon Stadium (USA) Rev 1
SHA_S1US2=0d3b1d740c6ee6da6923550bf24ad827262fd8c0         # Pokemon Stadium (USA) Rev 2
SHA_S1JP=8bc8d2ff7df25b26bd0c353d2adfe83e4e3a7a87          # Pokemon Stadium (Japan)
SHA_S2US=d8343e69a7dc63b869cf6361d87cde64444281d3          # Pokemon Stadium 2 (USA)

# ---- messages ----------------------------------------------------------------------------------------------------
STEP=0
step() { STEP=$((STEP + 1)); echo; echo "== [$STEP] $*"; }
note() { echo "   $*"; }
fail() { echo; echo "Pokemon Stadium Trilogy build stopped: $*" >&2; exit 1; }
quiet() {               # logname command...  (the output goes to a log; its end is shown if it fails)
    local name="$1"; shift
    if ! "$@" > "$LOGS/$name.log" 2>&1; then
        tail -n 30 "$LOGS/$name.log" >&2
        fail "$name failed; the whole log is $LOGS/$name.log"
    fi
}
apply_patch() {         # dir patch_file
    local dir="$1" pfile="$2"
    (cd "$dir" && patch -p1 --batch --no-backup-if-mismatch -s < "$pfile") \
        || fail "could not apply $(basename "$pfile") to $dir"
}
[ "$(id -u)" != 0 ] || [ -n "${KYUJO_ALLOW_ROOT:-}" ] || fail "run this as your normal user, not with sudo (it asks for sudo itself if it must)."

# ---- arguments ---------------------------------------------------------------------------------------------------
TARGETS=()
ROMS="${KYUJO_ROMS:-}"
STADIUM_REV=""
INSTALL_DEPS=0
ALLOW_MISSING_ROMS="${KYUJO_ALLOW_MISSING_ROMS:-0}"
while (($#)); do
    case "$1" in
        linux|windows|android|switch) TARGETS+=("$1") ;;
        all) TARGETS+=(linux windows android switch) ;;
        --roms) ROMS="${2:?--roms needs a folder}"; shift ;;
        --roms=*) ROMS="${1#--roms=}" ;;
        --stadium-rev) STADIUM_REV="${2:?--stadium-rev needs 0, 1 or 2}"; shift ;;
        --stadium-rev=*) STADIUM_REV="${1#--stadium-rev=}" ;;
        --install-deps) INSTALL_DEPS=1 ;;
        --allow-missing-roms) ALLOW_MISSING_ROMS=1 ;;
        -h|--help) sed -n '3,28p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) fail "unknown argument '$1' (try --help)" ;;
    esac
    shift
done
((${#TARGETS[@]})) || TARGETS=(linux windows)
want() { local t; for t in "${TARGETS[@]}"; do [ "$t" = "$1" ] && return 0; done; return 1; }
JOBS="${KYUJO_JOBS:-$(nproc 2>/dev/null || echo 4)}"

# ---- 1. tools (works across Debian, Ubuntu, Mint, Fedora, Arch, openSUSE) ----------------------------------------
step "Checking the tools"
# Reuse a cached local sysroot if a previous build staged one.
CACHED_SYSROOT="$WORK/games/kyujo2/.work/sysroot/usr"
if [ -d "$CACHED_SYSROOT/bin" ]; then
    export PATH="$CACHED_SYSROOT/bin:$PATH"
    export LD_LIBRARY_PATH="$CACHED_SYSROOT/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi

find_sdl_linux() {
    SDL_ROOT=""; SDL_INC=""; SDL_LIB=""
    local d
    for d in "$CACHED_SYSROOT" /usr /usr/local; do
        if [ -f "$d/include/SDL2/SDL.h" ]; then
            local lib
            for lib in "$d/lib/x86_64-linux-gnu/libSDL2.so" "$d/lib64/libSDL2.so" "$d/lib/libSDL2.so" "$d/lib/x86_64-linux-gnu/libSDL2-2.0.so.0" "$d/lib64/libSDL2-2.0.so.0" "$d/lib/libSDL2-2.0.so.0"; do
                if [ -f "$lib" ]; then
                    SDL_ROOT="$d"; SDL_INC="$d/include/SDL2"; SDL_LIB="$lib"
                    return 0
                fi
            done
        fi
    done
    if command -v pkg-config >/dev/null 2>&1 && pkg-config --exists sdl2 2>/dev/null; then
        SDL_ROOT="$(pkg-config --variable=prefix sdl2)"
        SDL_INC="$(pkg-config --variable=includedir sdl2)/SDL2"
        local libdir="$(pkg-config --variable=libdir sdl2)"
        for lib in "$libdir/libSDL2.so" "$libdir/libSDL2-2.0.so.0"; do
            [ -f "$lib" ] && { SDL_LIB="$lib"; return 0; }
        done
    fi
    return 1
}

check_missing_tools() {
    missing=()
    for t in git gcc clang clang++ ld.lld llvm-ar llvm-ranlib llvm-dlltool llvm-readobj cmake ninja make python3 curl unzip patch sha1sum; do
        command -v "$t" >/dev/null 2>&1 || missing+=("$t")
    done
    python3 -c 'import venv' 2>/dev/null || missing+=(python3-venv)
    if want linux || want windows; then
        find_sdl_linux || missing+=(libsdl2-dev)
    fi
    if want windows; then
        command -v x86_64-w64-mingw32-g++-posix >/dev/null 2>&1 || command -v x86_64-w64-mingw32-g++ >/dev/null 2>&1 || missing+=(mingw-w64)
    fi
    if want android; then
        for t in java javac keytool; do command -v "$t" >/dev/null 2>&1 || missing+=("$t"); done
    fi
    if want switch && [ ! -x "${DEVKITPRO:-/opt/devkitpro}/devkitA64/bin/aarch64-none-elf-gcc" ]; then
        command -v wget >/dev/null 2>&1 || missing+=(wget)
    fi
}

# Distro-specific package lists (Debian/Ubuntu/Mint, Fedora, Arch/Manjaro, openSUSE)
PKG_MGR=""; PKG_CMD=""
if command -v apt-get >/dev/null 2>&1; then
    PKG_MGR="apt"
    DISTRO_PKGS=(build-essential git clang lld llvm cmake ninja-build make python3 python3-venv python3-pil curl unzip patch squashfs-tools binutils-mips-linux-gnu)
    (want linux || want windows) && DISTRO_PKGS+=(libsdl2-dev)
    want windows && DISTRO_PKGS+=(g++-mingw-w64-x86-64-posix)
    want android && DISTRO_PKGS+=(default-jdk-headless)
    want switch && DISTRO_PKGS+=(wget)
    PKG_CMD="sudo apt-get update && sudo apt-get install -y ${DISTRO_PKGS[*]}"
elif command -v dnf >/dev/null 2>&1; then
    PKG_MGR="dnf"
    DISTRO_PKGS=(gcc git clang lld llvm cmake ninja-build make python3 python3-pillow curl unzip patch squashfs-tools)
    (want linux || want windows) && DISTRO_PKGS+=(SDL2-devel)
    want windows && DISTRO_PKGS+=(mingw64-gcc mingw64-gcc-c++ mingw64-binutils)
    want android && DISTRO_PKGS+=(java-21-openjdk-headless)
    want switch && DISTRO_PKGS+=(wget)
    PKG_CMD="sudo dnf install -y ${DISTRO_PKGS[*]}"
elif command -v pacman >/dev/null 2>&1; then
    PKG_MGR="pacman"
    DISTRO_PKGS=(base-devel git clang lld llvm cmake ninja make python python-pillow curl unzip patch squashfs-tools)
    (want linux || want windows) && DISTRO_PKGS+=(sdl2)
    want windows && DISTRO_PKGS+=(mingw-w64-gcc)
    want android && DISTRO_PKGS+=(jdk-openjdk)
    want switch && DISTRO_PKGS+=(wget)
    PKG_CMD="sudo pacman -S --needed ${DISTRO_PKGS[*]}"
elif command -v zypper >/dev/null 2>&1; then
    PKG_MGR="zypper"
    DISTRO_PKGS=(gcc git clang lld llvm cmake ninja make python3 python3-Pillow curl unzip patch squashfs)
    (want linux || want windows) && DISTRO_PKGS+=(libSDL2-devel)
    want windows && DISTRO_PKGS+=(mingw64-cross-gcc mingw64-cross-gcc-c++ mingw64-cross-binutils)
    want android && DISTRO_PKGS+=(java-21-openjdk-headless)
    want switch && DISTRO_PKGS+=(wget)
    PKG_CMD="sudo zypper install -y ${DISTRO_PKGS[*]}"
fi

check_missing_tools
if ((${#missing[@]} > 0)) && [ -n "$PKG_MGR" ]; then
    do_install=0
    if [ "$INSTALL_DEPS" = 1 ]; then
        do_install=1
    elif [ -t 0 ]; then
        echo "   Missing build tools/libraries: ${missing[*]}"
        read -r -p "   Install missing packages now ($PKG_MGR, requires sudo)? [y/N] " ans
        case "$ans" in y|Y|yes|YES) do_install=1 ;; esac
    fi
    if [ "$do_install" = 1 ]; then
        note "installing packages via $PKG_MGR"
        case "$PKG_MGR" in
            apt)    sudo apt-get update && sudo apt-get install -y "${DISTRO_PKGS[@]}" ;;
            dnf)    sudo dnf install -y "${DISTRO_PKGS[@]}" ;;
            pacman) sudo pacman -S --needed --noconfirm "${DISTRO_PKGS[@]}" ;;
            zypper) sudo zypper install -y "${DISTRO_PKGS[@]}" ;;
        esac
        check_missing_tools
    fi
fi
((${#missing[@]} == 0)) || fail "missing: ${missing[*]}.${PKG_CMD:+
Install them with:
   $PKG_CMD
Or re-run with --install-deps.}"

CLANG_VER="$(clang --version | sed -n 's/.*clang version \([0-9]*\).*/\1/p' | head -1)"
[ "${CLANG_VER:-0}" -ge 18 ] || fail "clang ${CLANG_VER:-?} is too old; clang 18 or newer is required (Ubuntu 24.04+, Debian 13+, Fedora 40+, Arch)."
python3 -c 'import PIL' 2>/dev/null || note "Python Pillow (python3-pil) is not installed: the AppImage will have no icon"
note "all found (clang $CLANG_VER, $JOBS jobs${SDL_ROOT:+, SDL2 from $SDL_ROOT})"

# ---- 2. the game files -------------------------------------------------------------------------------------------
step "Looking at your game files"
scan_roms() {
    S1US=""; S1JP=""; S2US=""; S1US1=""; S1US2=""
    [ -n "$ROMS" ] || return 0
    [ -d "$ROMS" ] || fail "--roms: '$ROMS' is not a folder"
    ROMS="$(cd "$ROMS" && pwd)"
    note "scanning folder: $ROMS"
    while IFS= read -r -d '' f; do
        size=$(stat -c %s "$f")
        case "$size" in 16777216|33554432|67108864) ;; *) continue ;; esac
        # .v64 and .n64 are hashed in .z64 byte order, like the games do
        sum=$(python3 -I - "$f" <<'PY'
import hashlib, sys
d = bytearray(open(sys.argv[1], 'rb').read())
if d[:2] == b'\x37\x80': d[0::2], d[1::2] = d[1::2], d[0::2]
elif d[:2] == b'\x40\x12':
    for i in range(0, len(d), 4): d[i:i+4] = d[i:i+4][::-1]
print(hashlib.sha1(d).hexdigest())
PY
)
        case "$sum" in
            "$SHA_S1US")  [ -z "$S1US" ]  && S1US="$f" ;;
            "$SHA_S1US1") [ -z "$S1US1" ] && S1US1="$f" ;;
            "$SHA_S1US2") [ -z "$S1US2" ] && S1US2="$f" ;;
            "$SHA_S1JP")  [ -z "$S1JP" ]  && S1JP="$f" ;;
            "$SHA_S2US")  [ -z "$S2US" ]  && S2US="$f" ;;
        esac
    done < <(find "$ROMS" -maxdepth 3 -type f \( -iname '*.z64' -o -iname '*.n64' -o -iname '*.v64' \) -print0)
}

resolve_stadium_rev() {
    S1VER=us; S1REV=0; S1PICK="$S1US"
    KYUJO_REVS=(0 1 2)
    case "$STADIUM_REV" in
        ""|all)
            if [ -z "$S1PICK" ] && [ -n "$S1US1" ]; then S1PICK="$S1US1"; S1VER=us_rev1; S1REV=1; fi
            if [ -z "$S1PICK" ] && [ -n "$S1US2" ]; then S1PICK="$S1US2"; S1VER=us_rev2; S1REV=2; fi ;;
        0|us)
            S1PICK="$S1US"; S1VER=us; S1REV=0; KYUJO_REVS=(0) ;;
        1|us_rev1)
            S1PICK="$S1US1"; S1VER=us_rev1; S1REV=1; KYUJO_REVS=(1) ;;
        2|us_rev2)
            S1PICK="$S1US2"; S1VER=us_rev2; S1REV=2; KYUJO_REVS=(2) ;;
        *) fail "--stadium-rev '$STADIUM_REV': use all, 0, 1 or 2" ;;
    esac
}

print_rom_status() {
    echo "   Game files status:"
    if [ -n "$S1JP" ]; then
        echo "     [OK]      Pokemon Stadium (Japan)                 -> $(basename "$S1JP")"
    else
        echo "     [MISSING] Pokemon Stadium (Japan)                 (optional to build; needed to play Stadium 0)"
    fi
    if [ -n "$S1PICK" ]; then
        local rev_lbl="Rev 0"
        [ "$S1REV" = 1 ] && rev_lbl="Rev 1"
        [ "$S1REV" = 2 ] && rev_lbl="Rev 2"
        echo "     [OK]      Pokemon Stadium (USA) [$rev_lbl]           -> $(basename "$S1PICK")"
    else
        echo "     [MISSING] Pokemon Stadium (USA) [Rev 0, 1 or 2]   (REQUIRED at build time for Stadium 2)"
    fi
    if [ -n "$S2US" ]; then
        echo "     [OK]      Pokemon Stadium 2 (USA)                 -> $(basename "$S2US")"
    else
        echo "     [MISSING] Pokemon Stadium 2 (USA)                 (REQUIRED at build time for Stadium 2)"
    fi
}

if [ -z "$ROMS" ] && [ -d "$ROOT/roms" ] && [ -n "$(find "$ROOT/roms" -maxdepth 3 -type f \( -iname '*.z64' -o -iname '*.n64' -o -iname '*.v64' \) -print -quit 2>/dev/null)" ]; then
    ROMS="$ROOT/roms"
    note "no --roms given: found game files in ./roms"
elif [ -z "$ROMS" ] && [ -f "$WORK/roms-folder.txt" ] && [ -d "$(cat "$WORK/roms-folder.txt")" ]; then
    ROMS="$(cat "$WORK/roms-folder.txt")"
    note "no --roms given: using the folder of the last build, $ROMS"
fi

while true; do
    scan_roms
    resolve_stadium_rev
    print_rom_status

    if [ -n "$S2US" ] && [ -n "$S1PICK" ]; then
        BUILD_KYUJO2=1
        break
    fi

    BUILD_KYUJO2=0
    echo
    echo "   =========================================================================="
    echo "   WARNING: Pokemon Stadium 2 WILL NOT BE INCLUDED in this build!"
    echo "   Building Pokemon Stadium 2 requires BOTH of these ROMs (.z64/.n64/.v64):"
    [ -z "$S1PICK" ] && echo "     - Pokemon Stadium (USA) [Rev 0, Rev 1, or Rev 2]  (missing)"
    [ -z "$S2US" ]   && echo "     - Pokemon Stadium 2 (USA)                         (missing)"
    if [ -z "$ROMS" ]; then
        echo "   Reason: No --roms folder was provided and no ROMs were found in ./roms/"
    else
        echo "   Scanned folder: $ROMS"
        echo "   Make sure the ROMs are standard dumps (.z64, .n64 or .v64) inside that folder."
    fi
    echo
    echo "   How to include all 3 games:"
    echo "     1. Copy your ROM files into:  $ROOT/roms/"
    echo "     2. Or re-run with:            ./build.sh ${TARGETS[*]} --roms /path/to/your/roms"
    echo "   =========================================================================="

    if [ "$ALLOW_MISSING_ROMS" = 1 ]; then
        note "continuing WITHOUT Pokemon Stadium 2 (--allow-missing-roms was set)."
        break
    elif [ -t 0 ]; then
        echo
        read -r -p "   Enter your ROMs folder path now (or 'skip' to build WITHOUT Stadium 2, or Enter to stop): " reply
        reply="${reply#\"}"
        reply="${reply%\"}"
        reply="${reply#\'}"
        reply="${reply%\'}"
        case "$reply" in
            "")
                fail "stopped so you can provide your ROMs folder (pass --roms <dir>, place ROMs in ./roms/, or pass --allow-missing-roms)." ;;
            skip|SKIP|continue|CONTINUE)
                note "continuing WITHOUT Pokemon Stadium 2 as requested."
                break ;;
            *)
                # Expand leading ~ if typed interactively
                reply="${reply/#\~/$HOME}"
                if [ -d "$reply" ]; then
                    ROMS="$reply"
                    echo
                    continue
                else
                    echo "   Folder not found: $reply"
                    continue
                fi ;;
        esac
    else
        fail "missing required ROMs for Pokemon Stadium 2. Pass --roms /path/to/your/roms (or put ROMs in ./roms/), or pass --allow-missing-roms to build only Stadium 0 and Stadium."
    fi
done

S1US="$S1PICK"
note "Pokemon Stadium (USA) revisions bundled: ${KYUJO_REVS[*]}"
export TRILOGY_KYUJO_REVS="${KYUJO_REVS[*]}"
export TRILOGY_KYUJO_REV="$S1REV"                  # default revision if single-rev; multi-rev selects at runtime
[ -n "$ROMS" ] && [ -n "$S2US$S1US$S1JP" ] && echo "$ROMS" > "$WORK/roms-folder.txt"
# Ensure Kyujo2 receives big-endian .z64 files (convert .v64/.n64 into .work/roms-z64/ without touching the originals).
ensure_z64() {          # src dest_name -> prints path to .z64
    local src="$1" name="$2"
    local dst="$WORK/roms-z64/$name"
    python3 -I - "$src" "$dst" <<'PY'
import os, sys
src, dst = sys.argv[1], sys.argv[2]
with open(src, 'rb') as f:
    head = f.read(2)
if head == b'\x80\x37':
    print(src)
    raise SystemExit(0)
os.makedirs(os.path.dirname(dst), exist_ok=True)
if not os.path.exists(dst) or os.path.getmtime(dst) < os.path.getmtime(src):
    d = bytearray(open(src, 'rb').read())
    if d[:2] == b'\x37\x80':
        d[0::2], d[1::2] = d[1::2], d[0::2]
    elif d[:2] == b'\x40\x12':
        for i in range(0, len(d), 4):
            d[i:i+4] = d[i:i+4][::-1]
    open(dst, 'wb').write(d)
print(dst)
PY
}
if [ "$BUILD_KYUJO2" = 1 ]; then
    S2US_Z64="$(ensure_z64 "$S2US" "Pokemon Stadium 2 (USA).z64")"
    S1US_Z64="$(ensure_z64 "$S1US" "Pokemon Stadium (USA).z64")"
fi

# ---- 3. sources (standalone bundled ports + pinned upstream decompilations) -------------------------------------
step "Preparing the games' sources and pinned decompilations"
fetch_decomp() {        # dir url rev [reuse_dir]
    local dir="$1" url="$2" rev="$3" reuse="${4:-}"
    if [ -d "$dir/.git" ] && [ "$(git -C "$dir" rev-parse HEAD 2>/dev/null || true)" = "$rev" ]; then
        echo "$dir"
        return 0
    fi
    if [ -n "$reuse" ] && [ ! -L "$reuse" ] && [ -d "$reuse/.git" ] && [ "$(git -C "$reuse" rev-parse HEAD 2>/dev/null || true)" = "$rev" ]; then
        echo "$reuse"
        return 0
    fi
    if [ ! -d "$dir/.git" ]; then git clone -q --no-checkout "$url" "$dir"; fi
    if [ "$(git -C "$dir" rev-parse HEAD 2>/dev/null || true)" != "$rev" ]; then
        git -C "$dir" cat-file -e "$rev^{commit}" 2>/dev/null || git -C "$dir" fetch -q --depth 1 origin "$rev"
        git -C "$dir" checkout -q --detach "$rev"
    fi
    [ "$(git -C "$dir" rev-parse HEAD)" = "$rev" ] || fail "$dir is not at the expected commit $rev"
    echo "$dir"
}
G="$WORK/games"; mkdir -p "$G" "$WORK/decomps"
for repo in Kyujo Kyujo0 kyujo2; do
    [ -d "$ROOT/games/$repo" ] || fail "missing bundled source directory games/$repo"
    python3 -I "$ROOT/tools/sync_tree.py" sync "$ROOT/games/$repo" "$G/$repo"
done
note "Kyujo, Kyujo0 and Kyujo2 prepared from bundled standalone sources (games/)"
S1US_DECOMP="$(fetch_decomp "$WORK/decomps/pokestadium" "$S1US_DECOMP_URL" "$S1US_DECOMP_REV" "$G/Kyujo/ext/decomp")"
S1JP_DECOMP="$(fetch_decomp "$WORK/decomps/pokestadium0" "$S1JP_DECOMP_URL" "$S1JP_DECOMP_REV" "$G/Kyujo0/ext/decomp")"
# Keep ext/decomp linked to the pinned decompilations so any helper script that looks there finds them.
if [ "$S1US_DECOMP" != "$G/Kyujo/ext/decomp" ] && { [ ! -e "$G/Kyujo/ext/decomp" ] || [ -L "$G/Kyujo/ext/decomp" ]; }; then
    mkdir -p "$G/Kyujo/ext" && ln -sfn "$S1US_DECOMP" "$G/Kyujo/ext/decomp"
fi
if [ "$S1JP_DECOMP" != "$G/Kyujo0/ext/decomp" ] && { [ ! -e "$G/Kyujo0/ext/decomp" ] || [ -L "$G/Kyujo0/ext/decomp" ]; }; then
    mkdir -p "$G/Kyujo0/ext" && ln -sfn "$S1JP_DECOMP" "$G/Kyujo0/ext/decomp"
fi
note "pinned decompilations ready (pokestadium ${S1US_DECOMP_REV:0:7}, pokestadium0 ${S1JP_DECOMP_REV:0:7})"

# ---- 4. Host tools and pinned SDL2 / AppImage runtime (distro-independent) --------------------------------------
K2="$G/kyujo2"
step "Host tools and SDL2"
fetch_checked() {       # url sha256 dest
    local url="$1" sum="$2" out="$3"
    mkdir -p "$(dirname "$out")"
    if [ ! -f "$out" ] || ! printf '%s  %s\n' "$sum" "$out" | sha256sum -c --status -; then
        note "downloading $(basename "$out")"
        curl -fsSL --retry 3 -o "$out.part" "$url" || fail "could not download $url"
        printf '%s  %s\n' "$sum" "$out.part" | sha256sum -c --status - || { rm -f "$out.part"; fail "SHA-256 mismatch for $(basename "$out")"; }
        mv "$out.part" "$out"
    fi
}
mkdir -p "$K2/.work/packages"
if want android || [ "$BUILD_KYUJO2" = 1 ]; then
    fetch_checked "https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz" \
        "5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165" "$K2/.work/packages/SDL2-2.32.10.tar.gz"
    [ -d "$K2/.work/SDL2-2.32.10" ] || tar -xzf "$K2/.work/packages/SDL2-2.32.10.tar.gz" -C "$K2/.work"
fi
if want windows; then
    fetch_checked "https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-devel-2.32.10-mingw.tar.gz" \
        "83a5d74012311edc3c0d40ea6faecbe57ad692aa033fa5dc273cc937e3938ff2" "$K2/.work/packages/SDL2-devel-2.32.10-mingw.tar.gz"
    mkdir -p "$K2/.work/sdl-windows"
    [ -d "$K2/.work/sdl-windows/SDL2-2.32.10" ] || tar -xzf "$K2/.work/packages/SDL2-devel-2.32.10-mingw.tar.gz" -C "$K2/.work/sdl-windows"
fi
if want linux; then
    fetch_checked "https://github.com/AppImage/type2-runtime/releases/download/continuous/runtime-x86_64" \
        "${KYUJO2_APPIMAGE_RUNTIME_SHA256:-617aa77314d57c8b8e4fae9c3f0b35af7b30d5529cb69e98f64f92510ed98a46}" "$K2/.work/packages/appimage-runtime-x86_64"
fi
if [ "$BUILD_KYUJO2" = 1 ] && ! command -v mips-linux-gnu-ld >/dev/null 2>&1; then
    if command -v apt-get >/dev/null 2>&1; then
        if [ "$INSTALL_DEPS" = 1 ]; then
            note "installing binutils-mips-linux-gnu via sudo apt-get"
            sudo apt-get update && sudo apt-get install -y binutils-mips-linux-gnu
        else
            fail "mips-linux-gnu-ld is required to build Pokemon Stadium 2.
Install it with:  sudo apt install binutils-mips-linux-gnu   (or re-run with --install-deps)"
        fi
    else
        fail "mips-linux-gnu-ld is required to build Pokemon Stadium 2.
Install MIPS binutils for your Linux distribution (e.g., Debian/Ubuntu: binutils-mips-linux-gnu; Arch AUR: mips-linux-gnu-binutils)."
    fi
fi
if want linux || want windows; then
    find_sdl_linux || fail "SDL2 development headers/library not found (install libsdl2-dev on Debian/Ubuntu, SDL2-devel on Fedora, sdl2 on Arch)."
fi
MINGW_CXX="$(command -v x86_64-w64-mingw32-g++-posix || command -v x86_64-w64-mingw32-g++ || true)"
if want windows && [ -z "$MINGW_CXX" ]; then
    fail "MinGW-w64 x86_64 C++ compiler not found (install g++-mingw-w64-x86-64-posix on Debian/Ubuntu, mingw64-gcc-c++ on Fedora, mingw-w64-gcc on Arch)."
fi
note "ready${SDL_ROOT:+ (Linux SDL2: $SDL_LIB)}${MINGW_CXX:+ (MinGW: $(basename "$MINGW_CXX"))}"

# ---- 5. Pokemon Stadium 0 and Pokemon Stadium (Kyujo0, Kyujo) ---------------------------------------------------
# Both run in their 64-bit form on every system: the game compiled to WebAssembly and translated to C (wasm2c), in its sandboxed SDL shell.
# Their objects become modules of the trilogy's one program (tools/build_modules.py).
KW="$WORK/kyujo-work"
step "Building Pokemon Stadium 0 and Pokemon Stadium"
# The trilogy's wording in the games (tools/trilogy_text.py): reset the files from games/, then apply patches once.
for repo in Kyujo Kyujo0; do
    lower="$(echo "$repo" | tr A-Z a-z)"
    files=(src/platform/host_menu.c src/platform/host_rom.c src/platform/host_x11.c tools/native/winres.py shell/sdl/main_sdl.c tools/native/gen_platform_symbols.py)
    restore_list=("${files[@]}" port/patches src/platform/host_cheat.c src/platform/host_settings.c src/platform/host_window_shell.c src/ultra/hw_ai.c src/ultra/hw_regs.c src/platform/host_audio.c src/platform/platform.h src/render/f3dex2.c)
    if [ "$repo" = Kyujo ]; then
        restore_list+=(tools/native/compile_decomp.py tools/native/romlayout.py tools/native/srctree.py tools/native/be_memory.py
            tools/native/build_native.py tools/native/build_shell.py src/platform/host_gbemu.c src/platform/host_gameui.c src/platform/host_mips.c shell/core/mips_native.c shell/core/core_host.c shell/core/gpu_gles.c port/decomp-manifest.txt)
        rm -f "$G/$repo/tools/native/romversion.py"
    fi
    if [ "$repo" = Kyujo0 ]; then
        restore_list+=(build-android.sh assets/kyujo0-en.loc)
    fi
    python3 -I "$ROOT/tools/sync_tree.py" restore "$ROOT/games/$repo" "$G/$repo" "${restore_list[@]}"
    apply_patch "$G/$repo" "$ROOT/patches/$lower-switch-return.patch"
    if [ -f "$ROOT/patches/$lower-window-fullscreen.patch" ]; then apply_patch "$G/$repo" "$ROOT/patches/$lower-window-fullscreen.patch"; fi
    if [ -f "$ROOT/patches/$lower-switch-thread-join.patch" ]; then apply_patch "$G/$repo" "$ROOT/patches/$lower-switch-thread-join.patch"; fi
    if [ -f "$ROOT/patches/$lower-gb-fast-load.patch" ]; then apply_patch "$G/$repo" "$ROOT/patches/$lower-gb-fast-load.patch"; fi
    if [ -f "$ROOT/patches/$lower-android-loc.patch" ]; then apply_patch "$G/$repo" "$ROOT/patches/$lower-android-loc.patch"; fi
    if [ -f "$ROOT/patches/$lower-loc-reselect.patch" ]; then apply_patch "$G/$repo" "$ROOT/patches/$lower-loc-reselect.patch"; fi
    apply_patch "$G/$repo" "$ROOT/patches/$lower-cheat-lr-wins.patch"           # the battle cheat as in Stadium 2: L + R wins
    # the Pokemon icon loader waits for the running graphics task before it reuses a slot (a freeze on Windows); a port patch of the game's own
    if [ "$repo" = Kyujo ]; then pp=0041; else pp=0038; fi
    cp "$ROOT/patches/$lower-port-pokeicon-gfx-idle.patch" "$G/$repo/port/patches/$pp-pokeicon-gfx-idle.patch"
    if [ "$repo" = Kyujo0 ]; then
        cp "$ROOT/patches/kyujo0-port-order-select-reselect.patch" "$G/$repo/port/patches/0039-order-select-reselect.patch"
    fi
    if [ -f "$ROOT/patches/$lower-wasm-linker-symbols.patch" ]; then apply_patch "$G/$repo" "$ROOT/patches/$lower-wasm-linker-symbols.patch"; fi
    if [ -f "$ROOT/patches/$lower-ai-queue.patch" ]; then apply_patch "$G/$repo" "$ROOT/patches/$lower-ai-queue.patch"; fi    # Stadium: Kyujo0's audio queue (no clicks from dropped buffers)
    if [ "$repo" = Kyujo ]; then
        # Stadium for the first release, Rev 1 or Rev 2 (KYUJO_ROM_VERSION); Rev 2's functions that the
        # decomp has only as assembly are compiled from its C (port patch 0042)
        apply_patch "$G/$repo" "$ROOT/patches/kyujo-rom-revisions.patch"
        cp "$ROOT/patches/kyujo-port-rev2-c-versions.patch" "$G/$repo/port/patches/0042-rev2-c-versions.patch"
        quiet Kyujo-gpu-perf python3 -I "$ROOT/tools/gpu_gles_perf.py" "$G/$repo/shell/core/gpu_gles.c"
    fi
    (cd "$G/$repo" && quiet "$repo-text" python3 -I "$ROOT/tools/trilogy_text.py" "$lower" "${files[@]:0:5}" src/render/f3dex2.c)
    quiet "$repo-shell-trilogy" python3 -I "$ROOT/tools/shell_trilogy.py" "$G/$repo/shell/sdl/main_sdl.c"     # the shared window size; Windows: software drawing, shown with Direct3D
done
kyujo_ver_of() { case "$1" in 0) echo us ;; 1) echo us_rev1 ;; 2) echo us_rev2 ;; esac; }
kyujo_suf_of() { case "$1" in 0) echo "" ;; 1) echo "_us_rev1" ;; 2) echo "_us_rev2" ;; esac; }

if want linux || want windows; then
    for rev in "${KYUJO_REVS[@]}"; do
        v="$(kyujo_ver_of "$rev")"; suf="$(kyujo_suf_of "$rev")"
        note "Kyujo ($v): the game as WebAssembly"
        (cd "$G/Kyujo" && KYUJO_DECOMP="$S1US_DECOMP" KYUJO_ROM_VERSION="$v" KYUJO_WORK="$KW" KYUJO_JOBS="$JOBS" SUF="$suf" quiet "Kyujo$suf-wasm" bash -c 'set -e; . tools/build-lib.sh; ensure_decomp; ensure_wasi_sysroot; ensure_wabt; ensure_binaryen
            build_wasm "desktop$SUF"')
        note "Kyujo ($v): its 64-bit shell for the desktop"
        KYUJO_DECOMP="$S1US_DECOMP" KYUJO_ROM_VERSION="$v" quiet "Kyujo$suf-shell-linux" python3 -I "$G/Kyujo/tools/native/build_shell.py" --wasm "$G/Kyujo/build/desktop$suf-opt.wasm" --wabt "$KW/tools/src/wabt" \
            --out "$G/Kyujo/build/shell-linux$suf" --front sdl --target linux --gpu --cc "$ROOT/tools/cc_compile_only.sh" --jobs "$JOBS" \
            --sdl-include "$SDL_INC" --gl-headers "$ROOT/launcher/third_party/khronos" "$SDL_ROOT/include/x86_64-linux-gnu" "$SDL_ROOT/include"
        if want windows; then
            KYUJO_DECOMP="$S1US_DECOMP" KYUJO_ROM_VERSION="$v" quiet "Kyujo$suf-shell-windows" python3 -I "$ROOT/tools/build_shell_windows.py" --repo "$G/Kyujo" --w2c "$G/Kyujo/build/shell-linux$suf/w2c" \
                --wabt "$KW/tools/src/wabt" --sdl-include "$K2/.work/sdl-windows/SDL2-2.32.10/x86_64-w64-mingw32/include/SDL2" \
                --gl-headers "$ROOT/launcher/third_party/khronos" --out "$G/Kyujo/build/shell-windows$suf" --jobs "$JOBS"
        fi
    done
    note "Kyujo0: the game as WebAssembly"
    (cd "$G/Kyujo0" && KYUJO_DECOMP="$S1JP_DECOMP" KYUJO_WORK="$KW" KYUJO_JOBS="$JOBS" quiet Kyujo0-wasm bash -c 'set -e; . tools/build-lib.sh; ensure_decomp; ensure_wasi_sysroot; ensure_wabt; ensure_binaryen
        loc=(); if [ -f assets/kyujo0-en.loc ]; then loc=(--bundle-loc assets/kyujo0-en.loc); fi
        build_wasm desktop "${loc[@]}"')
    note "Kyujo0: its 64-bit shell for the desktop"
    quiet Kyujo0-shell-linux python3 -I "$G/Kyujo0/tools/native/build_shell.py" --wasm "$G/Kyujo0/build/desktop-opt.wasm" --wabt "$KW/tools/src/wabt" \
        --out "$G/Kyujo0/build/shell-linux" --front sdl --target linux --gpu --cc "$ROOT/tools/cc_compile_only.sh" --jobs "$JOBS" \
        --sdl-include "$SDL_INC" --gl-headers "$ROOT/launcher/third_party/khronos" "$SDL_ROOT/include/x86_64-linux-gnu" "$SDL_ROOT/include"
    if want windows; then
        KYUJO_DECOMP="$S1JP_DECOMP" quiet Kyujo0-shell-windows python3 -I "$ROOT/tools/build_shell_windows.py" --repo "$G/Kyujo0" --w2c "$G/Kyujo0/build/shell-linux/w2c" \
            --wabt "$KW/tools/src/wabt" --sdl-include "$K2/.work/sdl-windows/SDL2-2.32.10/x86_64-w64-mingw32/include/SDL2" \
            --gl-headers "$ROOT/launcher/third_party/khronos" --out "$G/Kyujo0/build/shell-windows" --jobs "$JOBS"
    fi
fi
# Switch and Android: per-revision build folders for Kyujo (switch, switch_us_rev1, switch_us_rev2; android, android_us_rev1, android_us_rev2).
if want switch; then
    # Run devkitPro check/install visibly on the terminal so interactive prompts and sudo are never hidden in a log.
    (cd "$G/Kyujo" && KYUJO_WORK="$KW" KYUJO_JOBS="$JOBS" bash -c 'set -e; . tools/build-lib.sh; ensure_devkitpro')
    for rev in "${KYUJO_REVS[@]}"; do
        v="$(kyujo_ver_of "$rev")"; suf="$(kyujo_suf_of "$rev")"
        note "Kyujo ($v) for switch"
        if [ "$rev" = 0 ]; then
            (cd "$G/Kyujo" && KYUJO_DECOMP="$S1US_DECOMP" KYUJO_ROM_VERSION=us KYUJO_WORK="$KW" KYUJO_JOBS="$JOBS" quiet Kyujo-switch bash ./build-switch.sh)
        else
            (cd "$G/Kyujo" && KYUJO_DECOMP="$S1US_DECOMP" KYUJO_ROM_VERSION="$v" KYUJO_WORK="$KW" KYUJO_JOBS="$JOBS" SUF="$suf" quiet "Kyujo$suf-switch-wasm" bash -c 'set -e; . tools/build-lib.sh; ensure_decomp; ensure_wasi_sysroot; ensure_wabt; ensure_binaryen
                build_wasm "switch$SUF"')
            KYUJO_DECOMP="$S1US_DECOMP" KYUJO_ROM_VERSION="$v" quiet "Kyujo$suf-switch-shell" python3 -I "$G/Kyujo/tools/native/build_shell.py" --wasm "$G/Kyujo/build/switch$suf-opt.wasm" --wabt "$KW/tools/src/wabt" \
                --out "$G/Kyujo/build/switch$suf" --front sdl --target switch --devkitpro "${DEVKITPRO:-/opt/devkitpro}" --gpu --jobs "$JOBS"
        fi
    done
    note "Kyujo0 for switch"
    (cd "$G/Kyujo0" && KYUJO_DECOMP="$S1JP_DECOMP" KYUJO_WORK="$KW" KYUJO_JOBS="$JOBS" quiet Kyujo0-switch bash ./build-switch.sh)
fi
if want android; then
    # Run Android SDK/NDK check & Google licence prompt visibly on the terminal so it is never hidden in a log file.
    (cd "$G/Kyujo" && KYUJO_WORK="$KW" KYUJO_JOBS="$JOBS" bash -c 'set -e; . tools/build-lib.sh; ensure_android')
    for rev in "${KYUJO_REVS[@]}"; do
        v="$(kyujo_ver_of "$rev")"; suf="$(kyujo_suf_of "$rev")"
        note "Kyujo ($v) for android"
        if [ "$rev" = 0 ]; then
            (cd "$G/Kyujo" && KYUJO_DECOMP="$S1US_DECOMP" KYUJO_ROM_VERSION=us KYUJO_WORK="$KW" KYUJO_JOBS="$JOBS" quiet Kyujo-android bash ./build-android.sh)
        else
            (cd "$G/Kyujo" && KYUJO_DECOMP="$S1US_DECOMP" KYUJO_ROM_VERSION="$v" KYUJO_WORK="$KW" KYUJO_JOBS="$JOBS" SUF="$suf" quiet "Kyujo$suf-android-wasm" bash -c 'set -e; . tools/build-lib.sh; ensure_decomp; ensure_wasi_sysroot; ensure_wabt; ensure_binaryen
                build_wasm "android$SUF" --define HOST_SHELL_PICKER')
            ndk="$KW/tools/android-sdk/ndk/27.3.13750724"
            sdlbuild="$G/Kyujo/build/android"; [ -d "$sdlbuild/sdl-arm64-v8a" ] || sdlbuild="$G/Kyujo/build/android-app"
            for abi in arm64-v8a x86_64; do
                KYUJO_DECOMP="$S1US_DECOMP" KYUJO_ROM_VERSION="$v" quiet "Kyujo$suf-android-$abi" python3 -I "$G/Kyujo/tools/native/build_shell.py" --wasm "$G/Kyujo/build/android$suf-opt.wasm" --wabt "$KW/tools/src/wabt" \
                    --out "$G/Kyujo/build/android$suf/shell-$abi" --front sdl --gpu --target android --ndk "$ndk" --abi "$abi" --api 24 \
                    --sdl-include "$KW/tools/src/SDL/include" --sdl-lib "$sdlbuild/sdl-$abi" --opt O1 --jobs "$JOBS"
            done
        fi
    done
    note "Kyujo0 for android"
    (cd "$G/Kyujo0" && KYUJO_DECOMP="$S1JP_DECOMP" KYUJO_WORK="$KW" KYUJO_JOBS="$JOBS" quiet Kyujo0-android bash ./build-android.sh)
fi

# ---- 6. Pokemon Stadium 2 (Kyujo2) ------------------------------------------------------------------------------
if [ "$BUILD_KYUJO2" = 1 ]; then
    step "Building Pokemon Stadium 2 (Kyujo2; the first time takes 15 to 30 minutes)"
    k2files=(native/desktop.cpp native/trace.cpp native/shared_menu.cpp native/menu_windows.cpp)
    python3 -I "$ROOT/tools/sync_tree.py" restore "$ROOT/games/kyujo2" "$K2" \
        CMakeLists.txt tools/prepare-sources.sh tools/kyujo-menu-assets.py "${k2files[@]}"
    apply_patch "$K2" "$ROOT/patches/kyujo2-prepare-from-git.patch"
    apply_patch "$K2" "$ROOT/patches/kyujo2-trilogy-text.patch"
    mkdir -p "$K2/trilogy"
    cp "$ROOT/tools/trilogy_text.py" "$K2/trilogy/trilogy_text.py"
    cp "$ROOT/tools/gpu_gles_perf.py" "$K2/trilogy/gpu_gles_perf.py"
    # Stadium 2 writes its Game Boy saves back into the player's shared .sav files (Stadium 0 and Stadium use them directly)
    apply_patch "$K2" "$ROOT/patches/kyujo2-save-write-back.patch"
    apply_patch "$K2" "$ROOT/patches/kyujo2-switch-return.patch"       # Switch: "Exit to Main Menu" returns to the trilogy
    # its menu letters from Pokemon Stadium (USA): the first release, Rev 1 or Rev 2
    apply_patch "$K2" "$ROOT/patches/kyujo2-menu-assets-revisions.patch"
    if [ "$(cat "$K2/build/.stadium-reference" 2>/dev/null || true)" != "$S1VER" ]; then rm -f "$K2"/build/*/kyujo_menu_assets.inc; fi
    mkdir -p "$K2/build" && echo "$S1VER" > "$K2/build/.stadium-reference"
    (cd "$K2" && quiet kyujo2-text python3 -I "$ROOT/tools/trilogy_text.py" kyujo2 "${k2files[@]}")
    mkdir -p "$K2/other_projects" "$K2/source"
    ln -sfn "$S2US_Z64" "$K2/other_projects/Pokemon Stadium 2 (USA).z64"
    ln -sfn "$S1US_Z64" "$K2/other_projects/Pokemon Stadium (USA).z64"
    fetch_decomp "$K2/source/pokestadiumgs-master" "$S2DECOMP_URL" "$S2DECOMP_REV" >/dev/null
    KYUJO_HASH="$(python3 -I "$ROOT/tools/sync_tree.py" hash "$ROOT/games/Kyujo")"
    if [ ! -f "$K2/source/Kyujo-main/.trilogy-hash" ] || [ "$(cat "$K2/source/Kyujo-main/.trilogy-hash")" != "$KYUJO_HASH" ]; then
        rm -rf "$K2/source/Kyujo-main"
        python3 -I "$ROOT/tools/sync_tree.py" sync "$ROOT/games/Kyujo" "$K2/source/Kyujo-main"
        echo "$KYUJO_HASH" > "$K2/source/Kyujo-main/.trilogy-hash"
    fi
    # Kyujo2 builds its renderer from that copy of Kyujo's sources: the same display-list guard as the other two games
    python3 -I "$ROOT/tools/trilogy_text.py" kyujo2 "$K2/source/Kyujo-main/src/render/f3dex2.c" > /dev/null
    if [ ! -f "$K2/build/recompiled/us/.trilogy-done" ]; then
        note "rebuilding the game from the decompilation, checking it against your cartridge, recompiling it"
        (cd "$K2" && KYUJO2_SOURCES_FROM_GIT=1 JOBS="$JOBS" quiet kyujo2-prepare bash tools/prepare-sources.sh us)
        touch "$K2/build/recompiled/us/.trilogy-done"
    fi
    if [ -d "$K2/.work/N64ModernRuntime" ]; then
        git -C "$K2/.work/N64ModernRuntime" apply --reverse --check "$ROOT/patches/kyujo2-switch-threads.patch" 2>/dev/null || \
            git -C "$K2/.work/N64ModernRuntime" apply "$ROOT/patches/kyujo2-switch-threads.patch"
    fi
    if want linux; then
        # Linux: only the game's objects (the trilogy links them into one program); Kyujo2's own standalone AppImage/Flatpak packaging is not needed.
        note "compiling for linux"
        (cd "$K2" && CC=clang CXX=clang++ quiet kyujo2-linux-cfg cmake -S . -B build/native-linux -GNinja -DBUILD_RUNTIME_TRACE=ON -DKYUJO2_REVISION="Trilogy" \
            -DKYUJO_REFERENCE_ROM="$K2/other_projects/Pokemon Stadium (USA).z64" -DCMAKE_BUILD_TYPE=Debug -DKYUJO2_GPU=OFF \
            -DSDL_ROOT="$SDL_ROOT" -DSDL_HEADERS="$SDL_INC" -DSDL_LIB="$SDL_LIB")
        (cd "$K2" && quiet kyujo2-linux cmake --build build/native-linux --target Kyujo2 -j"$JOBS")
    fi
    k2t=(); want windows && k2t+=(windows); want switch && k2t+=(switch)
    if ((${#k2t[@]})); then
        note "compiling for ${k2t[*]}"
        (cd "$K2" && quiet kyujo2-build bash tools/build.sh --label Trilogy --jobs "$JOBS" "${k2t[@]}")
    fi
    if want android; then
        # Android: only the game's library (the trilogy's app carries it); Kyujo2's own app packaging is not needed.
        # The same steps as Kyujo2's tools/build.sh build_android, with Kyujo's Android SDK and NDK.
        note "compiling for android (the library; arm64)"
        ndk="$KW/tools/android-sdk/ndk/27.3.13750724"
        tc="$ndk/build/cmake/android.toolchain.cmake"
        [ -f "$tc" ] || fail "the Android NDK is missing at $ndk (Kyujo's Android build makes it)"
        if [ ! -f "$K2/.work/sdl-android/libSDL2.so" ]; then
            (cd "$K2" && quiet kyujo2-android-sdl-cfg cmake -GNinja -S .work/SDL2-2.32.10 -B .work/sdl-android -DCMAKE_TOOLCHAIN_FILE="$tc" \
                -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=24 -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON \
                -DCMAKE_SHARED_LINKER_FLAGS=-Wl,-z,max-page-size=16384 -DSDL_STATIC=OFF -DSDL_TEST=OFF -DCMAKE_BUILD_TYPE=Release)
            (cd "$K2" && quiet kyujo2-android-sdl cmake --build .work/sdl-android -j"$JOBS")
        fi
        (cd "$K2" && quiet kyujo2-android-cfg cmake -S . -B build/game-android -GNinja -DBUILD_RUNTIME_TRACE=ON -DKYUJO2_REVISION="Trilogy" \
            -DKYUJO_REFERENCE_ROM="$K2/other_projects/Pokemon Stadium (USA).z64" -DCMAKE_BUILD_TYPE=Debug -DKYUJO2_GPU=OFF \
            -DCMAKE_TOOLCHAIN_FILE="$tc" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=24 -DANDROID_STL=c++_static \
            -DSDL_HEADERS="$K2/.work/SDL2-2.32.10/include" -DSDL_LIB="$K2/.work/sdl-android/libSDL2.so")
        (cd "$K2" && quiet kyujo2-android cmake --build build/game-android --target Kyujo2 -j"$JOBS")
        # x86_64 as well (emulators, Chromebooks), with the SDL that Kyujo's Android build made for it
        sdlx="$G/Kyujo/build/android/sdl-x86_64"; [ -d "$sdlx" ] || sdlx="$G/Kyujo/build/android-app/sdl-x86_64"
        note "compiling for android (the library; x86_64)"
        (cd "$K2" && quiet kyujo2-android-x86_64-cfg cmake -S . -B build/game-android-x86_64 -GNinja -DBUILD_RUNTIME_TRACE=ON -DKYUJO2_REVISION="Trilogy" \
            -DKYUJO_REFERENCE_ROM="$K2/other_projects/Pokemon Stadium (USA).z64" -DCMAKE_BUILD_TYPE=Debug -DKYUJO2_GPU=OFF \
            -DCMAKE_TOOLCHAIN_FILE="$tc" -DANDROID_ABI=x86_64 -DANDROID_PLATFORM=24 -DANDROID_STL=c++_static \
            -DSDL_HEADERS="$K2/.work/SDL2-2.32.10/include" -DSDL_LIB="$sdlx/libSDL2.so")
        (cd "$K2" && quiet kyujo2-android-x86_64 cmake --build build/game-android-x86_64 --target Kyujo2 -j"$JOBS")
    fi
fi


if [ "$BUILD_KYUJO2" != 1 ] && [ -d "$K2/build/native-linux" -o -d "$K2/build/native-windows" ]; then
    note "WARNING: Pokemon Stadium 2 was not rebuilt (no game files given); the package carries its earlier build, without this version's changes."
fi

# ---- 7. one program per system: the menu and the three games ----------------------------------------------------
step "Linking the trilogy: the menu and the games in one program per system"
for t in "${TARGETS[@]}"; do
    case "$t" in
        linux)
            quiet modules-linux python3 -I tools/build_modules.py --root "$ROOT" --work "$WORK" linux
            quiet trilogy-linux-cfg cmake -S launcher -B build/trilogy-linux -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
                -DSDL2_ROOT="$SDL_ROOT" -DTRILOGY_MODULES="$ROOT/build/modules-linux" -DTRILOGY_GLES_HEADERS="$ROOT/launcher/third_party/khronos" -DTRILOGY_KYUJO_REV="$S1REV"
            quiet trilogy-linux cmake --build build/trilogy-linux
            note "Linux: build/trilogy-linux/KyujoTrilogy" ;;
        windows)
            quiet modules-windows python3 -I tools/build_modules.py --root "$ROOT" --work "$WORK" windows
            quiet trilogy-windows-cfg cmake -S launcher -B build/trilogy-windows -G Ninja -DCMAKE_TOOLCHAIN_FILE="$ROOT/tools/mingw-w64.cmake" \
                -DCMAKE_CXX_COMPILER="$MINGW_CXX" -DSDL2_ROOT="$K2/.work/sdl-windows/SDL2-2.32.10/x86_64-w64-mingw32" \
                -DTRILOGY_MODULES="$ROOT/build/modules-windows" -DTRILOGY_GLES_HEADERS="$ROOT/launcher/third_party/khronos" -DTRILOGY_KYUJO_REV="$S1REV"
            quiet trilogy-windows cmake --build build/trilogy-windows
            note "Windows: build/trilogy-windows/KyujoTrilogy.exe" ;;
        android)
            for abi in arm64-v8a x86_64; do quiet "modules-android-$abi" python3 -I tools/build_modules.py --root "$ROOT" --work "$WORK" "android-$abi"; done
            sdlbuild="$G/Kyujo/build/android"; [ -d "$sdlbuild/sdl-arm64-v8a" ] || sdlbuild="$G/Kyujo/build/android-app"    # where Kyujo's script built SDL
            quiet trilogy-android bash tools/build_launcher_android.sh "$KW/tools/android-sdk/ndk/27.3.13750724" "$KW/tools/src/SDL" "$sdlbuild/sdl-{abi}" \
                "$ROOT/build/modules-android-{abi}"
            note "Android: build/launcher-android/<abi>/libtrilogy.so" ;;
        switch)
            quiet modules-switch python3 -I tools/build_modules.py --root "$ROOT" --work "$WORK" switch
            quiet trilogy-switch bash tools/build_launcher_switch.sh "${DEVKITPRO:-/opt/devkitpro}" "$ROOT/build/modules-switch"
            note "Switch: build/launcher-switch/KyujoTrilogy.nro" ;;
    esac
done

# ---- 8. packages ------------------------------------------------------------------------------------------------
step "Packing"
pack_args=(--root "$ROOT" --work "$WORK")
[ -n "$ROMS" ] && pack_args+=(--roms "$ROMS")
[ "$BUILD_KYUJO2" = 1 ] && pack_args+=(--kyujo2)
for t in "${TARGETS[@]}"; do quiet "package-$t" python3 -I tools/package.py "${pack_args[@]}" "$t"; done
cat "$LOGS"/package-*.log

cat <<DONE

Done.
DONE
if [ "$BUILD_KYUJO2" = 1 ]; then
    echo "Games built in: Pokemon Stadium 0, Pokemon Stadium (USA Rev ${KYUJO_REVS[*]}), Pokemon Stadium 2"
else
    echo "=========================================================================="
    echo "NOTE: Pokemon Stadium 2 was NOT built into this package (ROMs missing)."
    echo "Games built in: Pokemon Stadium 0, Pokemon Stadium (USA Rev ${KYUJO_REVS[*]})"
    echo "To include Stadium 2, re-run with --roms /path/to/your/roms"
    echo "=========================================================================="
fi
cat <<DONE
To play:
  Linux:    dist/KyujoTrilogy-Linux/KyujoTrilogy      (or the single file dist/KyujoTrilogy-x86_64.AppImage)
  Windows:  copy dist/KyujoTrilogy-Windows to your PC (or unzip dist/KyujoTrilogy-Windows.zip into a short folder
            such as C:\\KyujoTrilogy) and start KyujoTrilogy.exe
  Android:  install dist/KyujoTrilogy-Android.apk, open Kyujo Trilogy and tap the panel to choose your game folder
  Switch:   copy the "switch" folder of dist/KyujoTrilogy-Switch to the SD card, put your game files into
            switch/kyujo_trilogy/roms, and start Kyujo Trilogy from the Homebrew Menu (hold R on a game for full memory)
The launcher finds your game files by itself; you can also drop them on its window.
These packages contain the games' code: they are for you. Do not share them (see NOTICE.md).
DONE
