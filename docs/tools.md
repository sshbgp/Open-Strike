# Developer tools

Headless command-line tools for testing gameplay systems without the client. Paths
below assume the `windows-gcc-debug` preset; run from the repository root.

## Movement lab

Prints CSV movement traces: `scenario,tick,time,x,y,z,vx,vy,vz,speed,grounded,ducking`.

```powershell
.\build\windows-gcc-debug\tools\movement_lab\movement_lab.exe
.\build\windows-gcc-debug\tools\movement_lab\movement_lab.exe --scenario jump --profile cs2
```

Profiles: `csgo`, `cs2`, `openstrike`. Use it to check that a movement change does what
you expect before playing it.

## Shooting lab

Weapon regression data (CSV / summaries).

```powershell
.\build\windows-gcc-debug\tools\shooting_lab\shooting_lab.exe --scenario spray
```

Scenarios: `spray`, `reload`, `hits`, `spread`.

## Network simulator

Runs the authoritative server and a predicting client over a deterministic simulated
link, then prints packet statistics, corrections, convergence and the interpolated pose.

```powershell
.\build\windows-gcc-debug\tools\network_simulator\network_simulator.exe `
  --latency-ms 50 --jitter-ms 10 --loss 0.02 --ticks 512 --seed 7
```

## Net client

Headless UDP client for server integration tests.

```powershell
openstrike_server.exe --port 27015
.\build\windows-gcc-debug\tools\net_client\net_client.exe --server 127.0.0.1:27015 --ticks 512 --simple
```

| Option | Effect |
|---|---|
| `--fire-tick N` | Fire one shot at tick N (two-client combat checks) |
| `--objective` | Walk toward the bombsite |
| `--buy-tick`, `--plant-tick`, `--defuse-tick` | Exercise the match flow |

## Content tools

| Tool | Use |
|---|---|
| `openstrike_bsp_compiler <in.wmap> <out.bsp>` | Compile a map package |
| `openstrike_map_compiler <in.map> <out.wmap>` | Convert a TrenchBroom map |
| `openstrike_asset_validator assets` | Validate maps, packages, models, skins, clips, materials, audio |
| `python3 scripts/gen_console_reference.py` | Regenerate [console-reference.md](console-reference.md) |
