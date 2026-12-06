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
| Live log (includes per-second stats) | `journalctl -u openstrike-server -f` |
| Stop / start | `sudo systemctl stop openstrike-server` / `start` |

The service restarts on failure and stops cleanly on SIGTERM. It runs unprivileged with a
read-only system, its own `/tmp` and no access to `/home`.

## Connecting

From a player's console: `connect <vps-ip>:27015`. To check the server from any machine with a
build, run `net_client --server <vps-ip>:27015 --ticks 384 --simple`.

## Verified

- On 2026-12-06 the server built under WSL (Debian, GCC 14) with warnings as errors and passed the
  server-side test suite.
- A Linux `net_client` and the Windows `net_client.exe` both connected, moved and had a shot
  accepted. That confirms the same weapon catalog hash and physics on both compilers.
- 2026-12-06: deployed to the OVH VPS (Debian 13) with `deploy/vps.sh deploy`. A client on the
  development PC connected over the internet and had all 384 inputs acknowledged.
