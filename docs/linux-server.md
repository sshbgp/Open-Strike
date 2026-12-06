# Linux dedicated server (VPS hosting)

The game and Wrench are Windows-only. The dedicated server alone also builds on Linux, so it can
run on a VPS as a systemd service (decision 14 in `docs/technical-decisions.md`).

## Requirements

- x86-64 Linux with systemd (Debian 13 / Ubuntu 24.04 tested with GCC 14).
- `g++` 14 or newer, `cmake` 3.30 or newer, `ninja`, `git`.
  Ubuntu 24.04: `sudo apt install g++-14 ninja-build cmake git`, then install with
  `sudo CXX=g++-14 deploy/linux/install.sh`.
- One open UDP port (default 27015).

## Install or update

```sh
git clone <your repository> open-strike && cd open-strike
sudo deploy/linux/install.sh
sudo ufw allow 27015/udp      # or your provider's firewall
```

`install.sh` builds the `linux-server-release` preset, **runs the test suite and stops if it
fails**, then installs to `/opt/openstrike`:

- `openstrike_server`
- `assets/maps/` (`.bsp`, `.wmap`)
- `assets/weapons/*.osweapon`

It also creates a system user `openstrike`, installs `openstrike-server.service`, and enables and
starts it. Re-run it after `git pull` to update.

Weapon files are part of the weapon-catalog hash checked at connect. The server's
`assets/weapons` must match the players' copies, or the server refuses their clients.

## Deploy pipeline from the development PC (`deploy/vps.sh`)

Day-to-day updates do not build on the VPS. From WSL (Debian 13, same glibc as the VPS):

| Command | What it does |
|---|---|
| `deploy/vps.sh deploy` | build `linux-server-release`, run the tests (stop on failure), package binary + maps + weapon files, upload as a new release, switch `current` to it, restart, then connect a scripted client over the internet and check its inputs are acknowledged |
| `deploy/vps.sh status` | service state, live release, options, last stats line |
| `deploy/vps.sh logs [N]` / `follow` | recent / live log |
| `deploy/vps.sh releases` / `rollback` | list the last 5 releases / switch back to the previous one |
| `deploy/vps.sh args "--port 27015 --map assets/maps/default.bsp --freeze-time 15"` | change options and restart |
| `deploy/vps.sh verify` | the connection check alone |

Settings are in `deploy/vps.env`. It holds `VPS`, `VPS_KEY` and `VPS_PORT`, and it is
git-ignored: the repository is public, so the server address must never be committed.
`ssh.exe`/`scp.exe` from Windows do the transfer with the Windows key.

Layout on the server: `/opt/openstrike/releases/<date>-<commit>/` and the symlink
`/opt/openstrike/current`, used by the unit. Options are in `/etc/default/openstrike-server`.

## Match rules: cfg files (like CS)

Match rules are cvars in `cfg/`, loaded at startup in this order (later wins):

1. `cfg/gamemode_competitive.cfg`: CS2 competitive (MR12): `mp_maxrounds 24`, `mp_freezetime 15`,
   `mp_roundtime 1.92` (minutes), `mp_buytime 20`, `mp_c4timer 40`, `mp_round_restart_delay 5`,
   `mp_startmoney 800`, `mp_maxmoney 16000`.
2. `cfg/server.cfg`, or another file given with `--cfg PATH`: this server's own changes and
   `hostname`.
3. Launch options: `--freeze-time 0`, or any cvar as `+mp_freezetime 0`.

Values are clamped to sane ranges. Unknown names are logged and ignored. The first log line
prints the rules in force. To change rules on the VPS, edit `cfg/` and run `deploy/vps.sh deploy`.

## Configure

Edit `/etc/default/openstrike-server`, then run `sudo systemctl restart openstrike-server`. For
example:

```sh
OPENSTRIKE_ARGS=--port 27015 --map assets/maps/default.bsp --max-clients 10 --freeze-time 15
```

Every option: `/opt/openstrike/openstrike_server --help`.

## Operate

| Task | Command |
|---|---|
| Status | `systemctl status openstrike-server` |
| Live log (per-second stats, including tick lateness p99 and max) | `journalctl -u openstrike-server -f` |
| Stop / start | `sudo systemctl stop openstrike-server` / `start` |

The service restarts on failure and stops cleanly on SIGTERM. It runs unprivileged with a
read-only system, its own `/tmp` and no access to `/home`.

## Connecting

From a player's console: `connect <vps-ip>:27015`. To check the server from any machine with a
build, run `net_client --server <vps-ip>:27015 --ticks 384 --simple`.

## Verified

- On 2026-12-06 the server built under WSL (Debian, GCC 14) with warnings as errors and passed the
  server-side test suite.
- Later the same day, protocol v12 (map fingerprint on the welcome), prediction against other
  players, input hold/catch-up, and the tick-lateness histogram: `linux-server-release` again,
  `os_tests` **319/319 passed**. That is the headless server suite. The Windows client suite
  (`ai-test`) was not run for this change.
- Later still, protocol v13 (bomb carrier and dropped bomb): `os_tests` **324/324 passed** on
  `linux-server-release`. Windows `ai-test` was not run. The game client was not compiled here.
- Protocol v14 (3.125 s plant hold): `os_tests` **325/325 passed** on `linux-server-release`.
  Windows `ai-test` was not run. The game client was not compiled here.
- Protocol v15 (10 s defuse, 5 s with a kit): `os_tests` **327/327 passed** on `linux-server-release`.
  Windows `ai-test` was not run. The game client was not compiled here.
- Protocol v16 (kevlar versus kevlar + helmet): `os_tests` **329/329 passed** on
  `linux-server-release`. Windows `ai-test` was not run. The game client was not compiled here.
- Protocol v17 (team and spectate): `os_tests` **330/330 passed** on `linux-server-release`.
  Windows `ai-test` was not run. The game client was not compiled here.
- Protocol v18 (disconnect packet, local competitive server with objective bots): `os_tests`
  **333/333 passed** on `linux-server-release`. Windows `ai-test` was not run. The game client
  was not compiled here.
- Server smoke blocks bot sight and flashbangs (no protocol change): `os_tests` **335/335 passed**
  on `linux-server-release`. Windows `ai-test` was not run. The game client was not compiled here.
- Protocol v19 (molotov, incendiary and decoy): `os_tests` **341/341 passed** on
  `linux-server-release`. Windows `ai-test` was not run. The game client was not compiled here.
- Reordered commands within 4 ticks are kept, moving inaccuracy starts at 34% of max speed,
  landing inaccuracy fades over 0.25 s, a delayed grenade throw is tested, and 100 forged-field
  shots are rejected: `os_tests` **347/347 passed** on `linux-server-release`. Windows `ai-test`
  was not run. The game client was not compiled here.
- Attacker rifle versus defender rifle, plus an SMG and a machine-gun template: `os_tests`
  **348/348 passed** on `linux-server-release`. Windows `ai-test` was not run. The game client
  was not compiled here. The per-weapon shot synth is not in this suite.
- Protocol v20 (Zeus equipment slot): `os_tests` **349/349 passed** on `linux-server-release`.
  Windows `ai-test` was not run. The game client was not compiled here.
- Compact SMG and Squad Gun world meshes, viewmodel rigs, and shot wavs: `os_tests`
  **350/350 passed** on `linux-server-release`. Windows `ai-test` was not run. The game client
  was not compiled here, so those wavs were not played.
- Zeus world mesh, viewmodel rig, and `shot_zeus.wav`. `ctest` runs from the source tree so
  `assets/weapons` loads. Linux `os_tests` **350/350 passed**. Windows `windows-gcc-release`
  **393/393 passed** and `openstrike.exe` linked. The new wavs were not played.
- Generic `pistol`, `sniper` and `knife` glbs are removed. Catalog meshes are `usp_s`, `glock17`,
  `awp`, `m9_bayonet` and `butterfly`. Character hold clips still use those type names.
  Linux `os_tests` **352/352 passed**. Windows `windows-gcc-release` **395/395 passed**.
- Competitive side split is in the catalog (decision 27). New guns are `.osweapon` files with original Blender blockouts. Linux `os_tests` **353/353 passed**. Windows `windows-gcc-release` **396/396 passed** and `openstrike.exe` linked. The new meshes were not looked at in a running frame.
- The buy menu is one screen: equipment, pistols, mid-tier, rifles, grenades. Health and ammo use the team colour. Linux `WeaponCatalog.SideOwnsTheMatchingGuns` passed. Windows `windows-gcc-release` **399/399 passed** and `openstrike.exe` linked. The screens were not looked at in a running frame.
- Advanced video settings drive the renderer (decision 29). Linux `os_tests` **356/356 passed**. Windows `windows-gcc-release` **401/401 passed**, `openstrike.exe` linked, and `D3DCompile` accepted every mesh-shader entry including `UpscalePS`. The settings were not looked at in a running frame.
- Each catalog gun has its own spray (decision 13). Linux `os_tests` **357/357 passed**. Windows `windows-gcc-release` **402/402 passed** and `openstrike.exe` linked. The sprays were not watched in a running frame.
- The armory sells one gun from each exclusive pair. Change loadout is on the buy menu. Linux
  `os_tests` **354/354 passed**. The Windows client compiled; `openstrike.exe` was locked, so
  the new exe was not written. The inventory was not looked at in a running frame.
- `cl_showfps` is the top-left Source line (`299 fps on maps/name.bsp`). `net_graph` sits on
  the bottom edge (`net_graphpos` / `net_graphheight`). Linux `os_tests` **352/352 passed**.
  Windows `windows-gcc-release` **395/395 passed** and `openstrike.exe` linked. The overlay
  was not looked at in a running frame.
- A Linux `net_client` and the Windows `net_client.exe` both connected, moved and had a shot
  accepted. That confirms the same weapon catalog hash and physics on both compilers.
- 2026-12-06: deployed to the OVH VPS (Debian 13) with `deploy/vps.sh deploy`. A client on the
  development PC connected over the internet and had all 384 inputs acknowledged.
