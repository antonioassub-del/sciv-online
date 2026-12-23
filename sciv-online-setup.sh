#!/usr/bin/env bash
# Soulcalibur IV Online - setup for Linux and Steam Deck.
# Downloads the SCIV Online kit and runs the installer. No game files are
# downloaded: the game is rebuilt from YOUR own copy (disc / ISO).
REPO="antonioassub-del/sciv-online"
DEST="$HOME/SCIV-Online-installer"
clear 2>/dev/null
cat <<'TXT'

 =========================================================
        SOULCALIBUR IV ONLINE  -  Linux / Steam Deck
 =========================================================
  This will:
   1. Download the SCIV Online kit from GitHub
   2. Rebuild the game from YOUR copy (default.xex or .iso
      + title update 2) - 30 min to 2 h the first time
   3. Install the launcher, the game and the server

  You need: your own copy of Soulcalibur IV (Xbox 360),
  about 12 GB free and an internet connection.
  Steam Deck: run this inside a distrobox (see STEAM-DECK.md).
 =========================================================
TXT
read -r -p "Type Y and press Enter to start: " a
case "$a" in y|Y) ;; *) echo "Cancelled."; exit 0;; esac
mkdir -p "$DEST" || exit 1
echo "Downloading the kit..."
curl -L --fail -s -S -o "$DEST/sciv-online.zip" "https://codeload.github.com/$REPO/zip/refs/heads/main" || { echo "ERROR: download failed."; exit 1; }
rm -rf "$DEST/kit" && mkdir -p "$DEST/kit"
if command -v unzip >/dev/null; then unzip -q -o "$DEST/sciv-online.zip" -d "$DEST/kit"
elif command -v bsdtar >/dev/null; then bsdtar -xf "$DEST/sciv-online.zip" -C "$DEST/kit"
else python3 -m zipfile -e "$DEST/sciv-online.zip" "$DEST/kit"; fi || { echo "ERROR: could not extract."; exit 1; }
KIT="$(find "$DEST/kit" -mindepth 1 -maxdepth 1 -type d | head -n1)"
exec bash "$KIT/installer/install-sciv-online.sh"
