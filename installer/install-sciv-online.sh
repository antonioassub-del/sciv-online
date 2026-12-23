#!/usr/bin/env bash
# =========================================================================
#  SCIV Online - installer for Linux and Steam Deck
#
#  Builds Soulcalibur IV Online on this machine from YOUR copy of the game.
#  This repository has no game files: the installer downloads the base
#  recompilation project (FluffyQuack/rexglue-SoulCaliburIV), applies the
#  SCIV Online patch (patches/sciv-online.patch), recompiles your
#  default.xex and builds the game, the matchmaking server and the launcher.
#
#  Steam Deck: run this inside a distrobox container (see STEAM-DECK.md).
#
#  Environment (optional, used by the launcher's "Update" button):
#    SCIV_GAME      game folder        SCIV_SERVER    matchmaking server
#    SCIV_GAMERTAG  online name        SCIV_NOPAUSE=1 never ask anything
# =========================================================================
set -u
BASE_URL="https://github.com/FluffyQuack/rexglue-SoulCaliburIV.git"
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ASK=1; [ "${SCIV_NOPAUSE:-}" = "1" ] && ASK=0

die() { echo; echo "ERROR: $*"; exit 1; }
say() { echo; echo "$*"; }

[ -f "$REPO/patches/BASE_COMMIT.txt" ] || die "patches/BASE_COMMIT.txt not found. Download the full repository."
[ -f "$REPO/patches/sciv-online.patch" ] || die "patches/sciv-online.patch not found."
BASE_COMMIT="$(tr -d ' \r\n' < "$REPO/patches/BASE_COMMIT.txt")"
XEX_SHA1="$(tr -d ' \r\n' < "$REPO/installer/default.xex.sha1" 2>/dev/null || true)"

cat <<'EOF'

 =========================================================
   SOULCALIBUR IV ONLINE  -  installer (Linux / Steam Deck)
 =========================================================
   1. Checks the build tools
   2. Checks your copy of the game
   3. Builds everything (30 minutes to 2 hours the first time)
   4. Installs into your game folder
 =========================================================
EOF

# ---------------------------------------------------------------- 1. tools
say "[1/4] Checking build tools..."
CLANG=""; CLANGXX=""
for v in 22 21 20; do
  if command -v "clang-$v" >/dev/null && command -v "clang++-$v" >/dev/null; then CLANG="clang-$v"; CLANGXX="clang++-$v"; break; fi
done
if [ -z "$CLANG" ] && command -v clang++ >/dev/null; then
  major="$(clang++ -dumpversion | cut -d. -f1)"
  [ "${major:-0}" -ge 20 ] && { CLANG=clang; CLANGXX=clang++; }
fi
missing=""
for t in git cmake ninja curl pkg-config; do command -v "$t" >/dev/null || missing="$missing $t"; done
[ -z "$CLANG" ] && missing="$missing clang-20"
pkg-config --exists gtk+-3.0 2>/dev/null || missing="$missing gtk3-dev"
pkg-config --exists sdl2 2>/dev/null || missing="$missing sdl2-dev"
if [ -n "$missing" ]; then
  echo "    Missing:$missing"
  if command -v apt-get >/dev/null; then
    CMD="sudo apt-get update && sudo apt-get install -y git cmake ninja-build curl pkg-config libgtk-3-dev libsdl2-dev libgl-dev unzip"
    # Clang 20 is not in older Ubuntu/Debian: use the official LLVM script.
    if [ -z "$CLANG" ]; then CMD="$CMD && (sudo apt-get install -y clang-20 lld-20 || (curl -fsSL https://apt.llvm.org/llvm.sh -o /tmp/llvm.sh && sudo bash /tmp/llvm.sh 20))"; fi
  elif command -v pacman >/dev/null; then
    CMD="sudo pacman -S --needed --noconfirm git cmake ninja curl pkgconf clang lld gtk3 sdl2 unzip"
  elif command -v dnf >/dev/null; then
    CMD="sudo dnf install -y git cmake ninja-build curl pkgconf clang lld gtk3-devel SDL2-devel mesa-libGL-devel unzip"
  else
    die "install these yourself and run again:$missing (Clang must be version 20 or newer)"
  fi
  echo "    They will be installed with:"
  echo "      $CMD"
  if [ $ASK = 1 ]; then read -r -p "    Install now? [Y/n] " a; case "$a" in n|N) die "the build tools are needed.";; esac; fi
  bash -c "$CMD" || die "could not install the build tools."
  for v in 22 21 20; do
    if command -v "clang-$v" >/dev/null; then CLANG="clang-$v"; CLANGXX="clang++-$v"; break; fi
  done
  if [ -z "$CLANG" ] && command -v clang++ >/dev/null && [ "$(clang++ -dumpversion | cut -d. -f1)" -ge 20 ]; then CLANG=clang; CLANGXX=clang++; fi
  [ -n "$CLANG" ] || die "Clang 20 or newer is required (found: $(clang++ -dumpversion 2>/dev/null || echo none))."
fi
echo "    Compiler: $CLANGXX ($($CLANGXX -dumpversion))"

# ---------------------------------------------------------------- 2. game
say "[2/4] Game folder (the one with default.xex, or with your .iso)"
GAME="${SCIV_GAME:-}"
if [ -z "$GAME" ]; then
  if command -v zenity >/dev/null && [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ]; then
    GAME="$(zenity --file-selection --directory --title='Soulcalibur IV folder (with default.xex or your .iso)' 2>/dev/null || true)"
  fi
  [ -z "$GAME" ] && read -r -p "    Folder path: " GAME
fi
GAME="${GAME%/}"; GAME="${GAME/#\~/$HOME}"
[ -d "$GAME" ] || die "folder not found: $GAME"
printf '%s' "$GAME" | LC_ALL=C grep -q '[^ -~]' && echo "    Warning: the path has accents/special characters. If the build fails, move the game to a simple path like ~/Games/SCIV"
free_kb="$(df -Pk "$GAME" | awk 'NR==2{print $4}')"
[ "${free_kb:-0}" -ge $((12*1024*1024)) ] || die "less than 12 GB free on the disk of $GAME."

if [ ! -f "$GAME/default.xex" ]; then
  iso="$(ls "$GAME"/*.iso 2>/dev/null | head -n1 || true)"
  [ -n "$iso" ] || die "no default.xex or .iso in $GAME"
  echo "    Extracting $(basename "$iso") (one time)..."
  if ! command -v extract-xiso >/dev/null; then
    tmp="$GAME/_sciv_tools"; mkdir -p "$tmp"
    if [ ! -x "$tmp/extract-xiso" ]; then
      echo "    Building extract-xiso..."
      git clone --depth 1 https://github.com/XboxDev/extract-xiso.git "$tmp/src" >/dev/null 2>&1 || die "could not download extract-xiso."
      cmake -S "$tmp/src" -B "$tmp/build" -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null && cmake --build "$tmp/build" >/dev/null || die "could not build extract-xiso."
      cp "$tmp/build/extract-xiso" "$tmp/extract-xiso"
    fi
    XISO="$tmp/extract-xiso"
  else
    XISO="extract-xiso"
  fi
  (cd "$GAME" && "$XISO" -d "$GAME/_sciv_iso" -x "$iso") || die "could not extract the ISO."
  cp -an "$GAME/_sciv_iso/." "$GAME/" && rm -rf "$GAME/_sciv_iso"
  [ -f "$GAME/default.xex" ] || die "default.xex not found inside the ISO."
fi

if [ -n "$XEX_SHA1" ]; then
  H="$(sha1sum "$GAME/default.xex" | cut -d' ' -f1)"
  if [ "${H,,}" != "${XEX_SHA1,,}" ]; then
    echo "    default.xex is not patched. Applying title update 2..."
    [ -f "$GAME/default.xexp" ] || die "title update 2 (default.xexp) is missing. Copy it next to default.xex."
    [ -f "$GAME/default.xex.original" ] || cp "$GAME/default.xex" "$GAME/default.xex.original"
    if [ -f "$GAME/xextool.exe" ] && command -v wine >/dev/null; then
      (cd "$GAME" && wine xextool.exe -p default.xexp default.xex) || die "xextool failed."
    else
      die "to apply the title update on Linux, put xextool.exe in the game folder and install wine
       (or patch default.xex once on a Windows PC and copy it here)."
    fi
    H="$(sha1sum "$GAME/default.xex" | cut -d' ' -f1)"
    [ "${H,,}" = "${XEX_SHA1,,}" ] || die "your default.xex is a different version (sha1 $H)."
  fi
fi
echo "    Game copy verified."

SERVER="${SCIV_SERVER:-127.0.0.1:36000}"
GAMERTAG="${SCIV_GAMERTAG:-}"
if [ $ASK = 1 ] && [ -z "${SCIV_SERVER:-}" ]; then
  echo
  echo "Matchmaking server address."
  read -r -p "Press Enter to use $SERVER, or type another one: " s; [ -n "$s" ] && SERVER="$s"
  read -r -p "Your online name (Enter = your user name): " GAMERTAG
fi
[ -z "$GAMERTAG" ] && GAMERTAG="${USER:-Player}"

# ---------------------------------------------------------------- 3. build
W="$GAME/_sciv_online"; LOG="$W/install.log"; mkdir -p "$W"
say "[3/4] Building. Progress is written to:
    $LOG
    (30 minutes to 2 hours the first time)"

build() {
  set -e
  export CC="$CLANG" CXX="$CLANGXX"
  echo "=== base project $BASE_COMMIT"
  [ -d "$W/src/.git" ] || git clone "$BASE_URL" "$W/src"
  cd "$W/src"
  git fetch origin
  git checkout -f "$BASE_COMMIT"
  git clean -fdq -- src include sciv/src
  git submodule update --init --recursive

  echo "=== SCIV Online patch"
  git apply --whitespace=nowarn "$REPO/patches/sciv-online.patch"

  echo "=== your copy of the game"
  mkdir -p Assets/SCIV
  cp -f "$GAME/default.xex" Assets/SCIV/default.xex

  # The presets ask for clang-20 by name: point them at the compiler we found.
  COMP="-DCMAKE_C_COMPILER=$CLANG -DCMAKE_CXX_COMPILER=$CLANGXX"

  echo "=== ReXGlue runtime"
  cmake --preset linux-amd64 $COMP -DCMAKE_INSTALL_PREFIX="$W/sdk"
  cmake --build out/build/linux-amd64 --target install

  echo "=== recompiling default.xex"
  cd sciv
  "$W/sdk/bin/rexglue" -f codegen sciv_manifest.toml < /dev/null
  echo "=== building the game"
  cmake --preset linux-amd64-release $COMP -DCMAKE_PREFIX_PATH="$W/sdk"
  cmake --build --preset linux-amd64-release
  cd ..

  echo "=== matchmaking server"
  "$CLANGXX" -std=c++17 -O2 -I "$W/src/thirdparty/inja/third_party/include/nlohmann" \
    "$REPO/server/sciv_server.cpp" -o "$W/sciv-server" -lpthread

  echo "=== launcher"
  IMG="$W/src/thirdparty/imgui"
  "$CLANGXX" -std=c++17 -O2 -I "$IMG" -I "$IMG/backends" -I "$REPO/launcher" \
    -I "$W/src/thirdparty/inja/third_party/include/nlohmann" $(pkg-config --cflags sdl2) \
    "$REPO/launcher/launcher.cpp" "$REPO/launcher/platform_linux.cpp" \
    "$IMG/imgui.cpp" "$IMG/imgui_draw.cpp" "$IMG/imgui_tables.cpp" "$IMG/imgui_widgets.cpp" \
    "$IMG/backends/imgui_impl_sdl2.cpp" "$IMG/backends/imgui_impl_opengl3.cpp" \
    -o "$W/SCIV-Online" $(pkg-config --libs sdl2) -lGL -ldl -lpthread
  echo "=== BUILD OK"
}
( build ) > "$LOG" 2>&1 || { echo; echo "BUILD FAILED. Last lines of $LOG:"; tail -n 25 "$LOG"; exit 1; }

# ---------------------------------------------------------------- 4. install
say "[4/4] Installing into the game folder..."
if [ -f "$GAME/sciv" ] && [ ! -f "$GAME/before-sciv-online/sciv" ]; then
  mkdir -p "$GAME/before-sciv-online"; cp -f "$GAME/sciv" "$GAME/before-sciv-online/"
fi
GAMEBIN="$(find "$W/src/sciv/out/build/linux-amd64-release" -maxdepth 3 -type f -name sciv -perm -u+x | head -n1)"
[ -n "$GAMEBIN" ] || die "the game binary was not found after the build."
cp -f "$GAMEBIN" "$GAME/sciv" || die "could not copy the game. Close it and run again."
# runtime libraries (librexruntime.so and friends)
find "$W/sdk" \( -name '*.so' -o -name '*.so.*' \) -exec cp -fP {} "$GAME/" \; 2>/dev/null
cp -f "$W/sciv-server" "$W/SCIV-Online" "$GAME/" || die "could not copy the launcher/server."
cp -f "$REPO/launcher/sciv-online.png" "$GAME/" 2>/dev/null || true
[ -f "$REPO/VERSION.txt" ] && cp -f "$REPO/VERSION.txt" "$W/installed-version.txt"
[ -f "$REPO/repo-url.txt" ] && cp -f "$REPO/repo-url.txt" "$W/repo-url.txt"

# online settings (keeps the rest of sciv.toml)
touch "$GAME/sciv.toml"
grep -viE '^(online_server|online_gamertag|online_instance|# SCIV Online)' "$GAME/sciv.toml" > "$W/sciv.toml.tmp" || true
{ echo "# SCIV Online"; echo "online_server = \"$SERVER\""; echo "online_gamertag = \"$GAMERTAG\""; } >> "$W/sciv.toml.tmp"
mv -f "$W/sciv.toml.tmp" "$GAME/sciv.toml"

cat > "$GAME/play-online.sh" <<'EOF'
#!/usr/bin/env bash
cd "$(dirname "$0")" && LD_LIBRARY_PATH="$PWD${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" exec ./sciv "$@"
EOF
cat > "$GAME/start-server.sh" <<'EOF'
#!/usr/bin/env bash
# SCIV Online matchmaking server. Keep it open while playing.
# Open sessions: http://127.0.0.1:36000/
cd "$(dirname "$0")" && exec ./sciv-server 36000
EOF
cat > "$GAME/SCIV-Online.sh" <<'EOF'
#!/usr/bin/env bash
cd "$(dirname "$0")" && LD_LIBRARY_PATH="$PWD${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" exec ./SCIV-Online "$@"
EOF
chmod +x "$GAME/sciv" "$GAME/sciv-server" "$GAME/SCIV-Online" "$GAME/"*.sh

# menu entry (also what you add to Steam as a Non-Steam game)
APPS="$HOME/.local/share/applications"; mkdir -p "$APPS"
cat > "$APPS/sciv-online.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=Soulcalibur IV Online
Comment=SCIV Online launcher
Exec="$GAME/SCIV-Online.sh"
Path=$GAME
Icon=$GAME/sciv-online.png
Terminal=false
Categories=Game;
EOF
chmod +x "$APPS/sciv-online.desktop"
# inside distrobox, also export it to the Steam Deck / host menu
command -v distrobox-export >/dev/null && distrobox-export --app sciv-online >/dev/null 2>&1 || true

cat <<EOF

 =========================================================
   DONE!  Soulcalibur IV Online is installed.
 =========================================================
   - Launcher:  $GAME/SCIV-Online.sh   (also in your app menu)
   - Play:      $GAME/play-online.sh
   - Server:    $GAME/start-server.sh
   Steam Deck: add "Soulcalibur IV Online" to Steam as a
   Non-Steam game (see STEAM-DECK.md).
 =========================================================
EOF
