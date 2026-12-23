# SCIV Online on Steam Deck

SteamOS has a read-only system, so the game is **built inside a container**
(distrobox, already included in SteamOS 3.5+). You only do this once.
Everything happens in **Desktop Mode**; then you play in **Game Mode**.

You need: your own copy of Soulcalibur IV (Xbox 360) as an `.iso` or as an
extracted folder with `default.xex`, title update 2 (`default.xexp`), and
about 12 GB free. A keyboard helps (Steam + X opens the on-screen keyboard).

## 1. Copy the game

Put your game folder (or your `.iso`) in a simple path with no spaces or
accents, for example:

```
/home/deck/Games/SCIV
```

## 2. Create the build container (one time)

Press **Steam → Power → Switch to Desktop**, open **Konsole** and run:

```bash
distrobox create --name sciv --image ubuntu:24.04
distrobox enter sciv
```

## 3. Run the setup (inside the container)

```bash
curl -LO https://raw.githubusercontent.com/antonioassub-del/sciv-online/main/sciv-online-setup.sh
bash sciv-online-setup.sh
```

- When it asks for the build tools, answer **Y** (it may ask for the
  container password you created).
- When it asks for the game folder, type `/home/deck/Games/SCIV`.
- The first build takes 30 minutes to 2 hours. Keep the Deck plugged in.

When it finishes, **Soulcalibur IV Online** appears in the Desktop menu.
That menu entry starts the launcher *through the container*, so the game
always finds the libraries it was built with.

## 4. Add it to Steam (to play in Game Mode)

1. Open Steam in Desktop Mode → **Games → Add a Non-Steam Game to My Library**.
2. Pick **Soulcalibur IV Online** from the list. If it is not there, click
   Browse, pick `/usr/bin/distrobox` and set its launch options to
   `enter sciv -- /home/deck/Games/SCIV/SCIV-Online.sh`.
3. Return to **Game Mode**. The launcher works with the Deck's controls
   (D-pad / stick to move, A to press, B to go back).

Do **not** enable Proton for it: it is a native Linux program.

## Playing

- **Play** tab: starts the game.
- **Online** tab: matchmaking server and your online name.
- **Tower Co-op** tab: plug in (or pair over Bluetooth) a second
  controller, then press **PLAY TOWER CO-OP**. RB passes the fighter.

## Updating

Use the **Updates** tab in the launcher. If an update needs a rebuild, it
runs by itself (the launcher already runs inside the container).

## Problems

- **Build failed**: the end of `/home/deck/Games/SCIV/_sciv_online/install.log`
  says why. Post it in the Discord #help channel.
- **"title update is missing"**: on Linux the patch is applied with
  `xextool.exe` + wine. The easiest way is to patch `default.xex` once on a
  Windows PC and copy it to the Deck.
- **Launcher does not open in Game Mode**: try it in Desktop Mode first from
  Konsole: `~/Games/SCIV/SCIV-Online.sh` and look at the messages.
