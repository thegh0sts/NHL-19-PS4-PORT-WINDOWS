# UFC 3 native port — Windows

This archive runs **EA SPORTS UFC 3** (PlayStation 4, `CUSA06534`, update **1.14**) as a native
Windows x86-64 program. It was built on Linux from the source at the commit in `VERSION`
(https://github.com/GNSB/UFC-3-PS4-PORT-LINUX-WINDOWS) and **contains no game files**: you need
your own dump of the game and its 1.14 update.

## Requirements

- 64-bit Windows 10 (1903 or newer) or Windows 11.
- A GPU with a Vulkan 1.3 driver (tested: NVIDIA RTX 3060 Laptop; AMD fixes tested on an
  RX 9070). 6 GB of VRAM or more is recommended.
- A CPU with AVX.
- The game: the base folder `CUSA06534` and the 1.14 update next to it, e.g.
  `PS4\CUSA06534` and `PS4\CUSA06534-patch` (also `-PATCH`, `-update`, `_patch`). They are
  merged automatically into `CUSA06534-merged` with hard links (no extra space on NTFS).

## Playing

1. Extract the archive anywhere (not inside the game folder).
2. Run **`UFC3.exe`**, pick the `CUSA06534` folder with **Browse...**, press **Play**.
3. The first start prepares the game for a few seconds. Data, saves and logs live in
   `%LOCALAPPDATA%\UFC3Native`.

### Launcher settings

- **Player name** — the name the game shows (16 characters, ASCII).
- **Game language** — the PS4 system language the game reads (its text and menus): English (US),
  French, German, Italian, Spanish (Spain), Spanish (Latin America), Portuguese (Brazil),
  Portuguese (Portugal), Polish, Russian, Japanese, Chinese (Traditional). The game ships no
  European Portuguese text: for Portuguese pick **Portuguese (Brazil)**. A `BB_LANGUAGE` set
  before the launcher (e.g. `set BB_LANGUAGE=17` in a `.bat`) wins over this choice.
- **Online server** — the IP (or host name) of the PC that runs the online server, e.g.
  `192.168.1.20`. Empty (the default) plays offline. See *Online (experimental)* below.
- **Controls...** — keyboard keys (click, then press the key) and gamepad buttons for every PS4
  input. The keyboard and a gamepad work together.
- **Game resolution** — what the game draws: 900p (the PS4's size), 1080p (the PS4 Pro's), 1440p or
  4K. 1440p and 4K use a patch by Kravickas, need a strong graphics card and about 4 GB more memory.
- **Display resolution** — the window size: 1080p, 1440p (2K) or 4K. The game's 1080p frame is
  scaled to it; use **Upscaling = AMD FSR 1.0** and some **Sharpening** for a sharp image. In
  fullscreen the monitor's size is used.
- **Skip the intro videos** — the EA logo and the first-start video (on by default).
- **Present mode** — *Immediate* reaches the game's 240 FPS cap (may tear); *Mailbox* is capped
  at twice the refresh rate on NVIDIA; *VSync* follows the monitor.
- **FPS limit** — 60 / 90 / 120 / 144 / 240 / Unlimited.
- In game: **Insert**, or holding **L3+R3** for a second, opens the overlay menu.

## Online (experimental)

Off by default. To try it, type the address of the PC that runs the server (e.g.
`192.168.1.20`) in the launcher's **Online server** field and press **Play**; the launcher's log
shows `UFC 3: online server <address>`. Clearing the field goes back to offline. A `.bat` with
`set BB_ONLINE_SERVER=192.168.1.20` before starting `UFC3.exe` still works and wins over the
field. The host runs `python3 tools/ufc3_server.py --bind 0.0.0.0` on Linux and its own game
with `BB_ONLINE_SERVER=127.0.0.1`. Use a different player name on each PC. Login reaches the shared
server; **a fight between the two PCs does not work yet**, and FighterNet and inviting a friend
are not finished.

## Problems

If the game crashes, send the newest `.log` from `%LOCALAPPDATA%\UFC3Native\logs` (the
launcher's **Open logs folder**) with a short description; checking **Frame statistics** first
makes the log more useful.

Write windows (a faster memory path) are on by default since 0.1.5 (`BB_WRITE_WINDOW=1`,
`BB_WRITE_STEP=1`, `BB_PREUPLOAD=1`). If the game crashes loading a second fight or signing the
career contract, `set BB_WRITE_WINDOW=0` in a `.bat` before starting `UFC3.exe` and report it.

If the launcher's log says a program "could not start" (Windows error 0xC0000022, access
denied): allow the file in your antivirus (Windows Security > Protection history), extract the
archive outside OneDrive (e.g. `C:\Games\UFC3Native`), or unblock the zip (Properties >
Unblock) and extract it again.

This project is not affiliated with or endorsed by Electronic Arts, Sony Interactive
Entertainment or the UFC. GPL-2.0-or-later; third-party licences are in `licenses\`.

## Host or join a private online session

A private 1v1 between two PCs (**test feature**). One player hosts, the other joins. Both need the same version of this port, NHL 19 (CUSA11126) with update 1.60, and **different player names**.

**1. Connect the two PCs.** On the same home network there is nothing to do. Over the internet, install Tailscale (or another VPN) on both PCs first.

**2. Host:** in **Online play** choose **Host server**. Pick this PC's address (the Tailscale one for a friend outside your home) and send it to your friend. Press **Play**.

**3. Friend:** choose **Join server**, type in the host's address and press **Play**, after the host has.

**4. In the game, both:** open the same mode, pick a team and start the game. The second player has to do it within 60 seconds of the first. You then find each other.

- **Online Versus** and **Online Shootout**: that's all.
- **NHL Threes**, timed periods: once you've found each other, both pick players and press ready, one of you picks the arena, then both press ready again. Money pucks are on.
- **NHL Threes**, race to goals: set up, but nobody has played it yet. Tell us how it goes.

**Recent Games and Stats Central show an error** on a private server: it keeps no records. Close the message and carry on.

**Your own welcome text (optional):** the host can fill in **Welcome message** and **Welcome tip**. Both players see them on the game's "Connect with the NHL" screen when they sign in. Left empty, the standard text is shown.

If Windows Firewall asks about Python or the game, allow both. The match itself goes directly between the two PCs over UDP port 3659, so the firewall has to let the game through on **both**.

The server closes with the game. If a port it needs is in use, the launcher says so. An inherited `BB_ONLINE_SERVER` keeps priority; Host requires it to match the selected address.

**Reporting a problem:** say what you saw and send the newest logs of both players from the `logs` folder beside `NHL19.exe`, including the host's `server-*.log`. The logs contain your Windows user name, the player names and IP addresses, so look through them before posting them publicly.
