# SCIV Online

Online play for **Soulcalibur IV** (Xbox 360) recompiled for Windows: matches
over the internet through our own matchmaking server, replacing the Xbox LIVE
service that was shut down.

The game runs **natively** on PC (recompiled, not emulated), thanks to
[FluffyQuack](https://github.com/FluffyQuack/rexglue-SoulCaliburIV)'s recomp made
with [ReXGlue](https://github.com/rexglue/rexglue-sdk). This project adds the
online part, plus fixes.

> **This repository contains no game files**: no executable and no recompiled
> code. You need **your own copy** of Soulcalibur IV for Xbox 360. The installer
> builds everything from it, on your PC.

## What works

- Xbox LIVE menu: online profile, create match, search match, join, lobby.
- Online fights between two PCs (the game's original delay-based netcode).
- Custom character fix (pink colour bug).
- Our own matchmaking server (`sciv-server.exe`), no database needed.
- **SCIV Online** launcher: play, online name and server, players online, open
  matches, and updates from GitHub.
- Solo testing: two games on the same PC (`online_instance = 1` on the second).
- **Tower of Lost Souls co-op, online**: press **F2** in the game (or L3 + R3) for the lobby.
  Open a room with the fighters in your team, or join somebody else's. The partner sees and
  hears the host's game and plays in it with their own controller; RB switches fighters and
  passes the control. Chat over the game with **F1** in every mode; the F2 window has
  options to hide or move it. Players never see each other's IP.
  The turn follows the fighter that is really on screen, so a refused switch or a knocked
  out fighter never leaves you out of step. The number by the blue gauge (bottom left) is how
  many switches the game still allows: at 0, wait for it to refill.
- **Tower co-op on one PC** with two controllers.

In development: **rollback netcode**, sharing
created characters, automatic port opening (UPnP), match details in the search
list (host name, mode).

## Installation

The easy way: download **`SCIV-Online-Setup.bat`** (posted on Discord, or in
the root of this repository) and double-click it. It shows what you need,
downloads this project and runs the installer. At the end, a **SCIV Online**
shortcut appears on your Desktop.

You need:

1. **Windows 10/11 64-bit**, ~15 GB of free space and internet.
2. **Your Soulcalibur IV (Xbox 360) disc** in a folder: the `.iso` image (the
   installer extracts it with [extract-xiso](https://github.com/XboxDev/extract-xiso))
   or the files already extracted.
3. **Title update 2**, copied from your Xbox 360: `default.xexp`, in the same
   folder. If your `default.xex` is not patched yet, put `xextool.exe` in the
   folder and the installer applies the patch for you.

Manual install:

1. Download this repository (**Code → Download ZIP**) and extract it.
2. Run `installer\INSTALL-SCIV-ONLINE.bat` and answer the questions:
   - pick the game folder;
   - enter the matchmaking server address (or press Enter for your own PC);
   - pick your online name.
3. The first install downloads the build tools (Git, CMake, Ninja, LLVM,
   Visual Studio Build Tools and the Visual C++ runtime) and builds the game:
   **30 min to 2 h**.
4. At the end it allows `sciv.exe` and `sciv-server.exe` through Windows
   Firewall (one permission prompt), so you can host matches.

The game folder must be outside OneDrive, on a path without accents, on a drive
with at least 12 GB free (the installer checks this).

Afterwards the game folder contains:

| File | What it is |
| --- | --- |
| `SCIV-Online.exe` | the launcher (shortcut on your Desktop) |
| `PLAY-ONLINE.bat` | starts the game directly |
| `START-SERVER.bat` | starts the matchmaking server (host only) |
| `sciv.toml` | settings (`online_server`, `online_gamertag`...) |
| `before-sciv-online\` | the `sciv.exe` you had before, if any |

The installer checks your `default.xex` version before building and refuses
other versions (the recomp only works with title update 2).

## Linux and Steam Deck

SCIV Online also builds natively on Linux (x86-64). Run:

```bash
curl -LO https://raw.githubusercontent.com/antonioassub-del/sciv-online/main/sciv-online-setup.sh
bash sciv-online-setup.sh
```

It installs the build tools it needs (Clang 20+, CMake, Ninja, GTK3, SDL2)
with your distro's package manager (apt, pacman or dnf), then does the same
as the Windows installer. Result: `SCIV-Online.sh` (launcher),
`play-online.sh` and `start-server.sh` in your game folder, plus a menu entry.

**Steam Deck:** see [STEAM-DECK.md](STEAM-DECK.md) (build inside distrobox,
then add the launcher to Steam as a Non-Steam game).

The F10 key (local co-op on/off during the game) is Windows-only for now: on Linux
start local co-op from the launcher's Tower Co-op tab.

## Playing online

1. One person hosts the server: tick **Host the matchmaking server on this PC**
   in the launcher (or run `START-SERVER.bat`). Players over the internet need
   that person to forward **TCP port 36000** on their router.
2. Everyone puts that address in the launcher's **Online** tab
   (e.g. `203.0.113.10:36000`).
3. To fight over the internet, whoever creates the match must forward the
   game's ports **1000 and 1001 (UDP and TCP)** (until UPnP is ready).
4. In the game: **Xbox LIVE → Player Match → create** or **search**.

Open sessions on the server: `http://SERVER-ADDRESS:36000/`.

### Testing alone (two games on one PC)

Copy the game folder and set `online_instance = 1` in the copy's `sciv.toml`.
That copy uses ports +10000, another identity (`<your name>-2`) and another MAC
address, and can join the first one's match.

## How it works

- `patches/sciv-online.patch`: all our changes on top of FluffyQuack's project,
  at the commit in `patches/BASE_COMMIT.txt`:
  - `src/kernel/xam/sciv_online.cpp`: sessions (create/search/join/leave),
    network addresses (XNADDR), online identity and the server HTTP client;
  - `src/system/xsocket.cpp`: byte-order fix for `sendto`/`recvfrom` and port
    translation for multiple instances;
  - `xam_user.cpp`, `xam_net.cpp`, `xgi_app.cpp`, `xlivebase_app.cpp`: Live
    sign-in, privileges, online XUID, network keys;
  - `sciv/src/sciv_hooks.cpp`, `sciv_fixups.toml`: custom character colour fix
    (disable with the environment variable `SCIV_NO_BODY_SNAP=1`).
- `installer/`: the installer (downloads the base project, applies the patch,
  recompiles your `default.xex`, builds everything).
- `launcher/`: the launcher (Dear ImGui + Direct3D 11).
- `server/sciv_server.cpp`: matchmaking server (HTTP + JSON), compatible with the
  [Xenia-WebServices](https://github.com/AdrianCassar/Xenia-WebServices) API.
- `tests/`: tests that simulate two games (sessions and UDP packets).

## Credits

- **FluffyQuack**: Soulcalibur IV PC recomp.
- **ReXGlue**: Xbox 360 static recompiler.
- **Xenia** and **Xenia Canary Netplay** (AdrianCassar): basis for the
  XNet/session logic; **Xenia-WebServices**: server API format.

The co-op picture uses [minih264](https://github.com/lieff/minih264) (CC0) and
[h264bsd](https://github.com/oneam/h264bsd) (Apache 2.0).

## Legal

Fan project, non-commercial, not affiliated with Bandai Namco or Microsoft.
Soulcalibur is a trademark of Bandai Namco. No game files, recompiled code or
game executables are distributed here; everyone uses their own original copy.
If the rights holders ask, the project will be taken down.
