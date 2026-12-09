# Performance

`r_perf_overlay 1` draws a small readout at the top left. It does not change gameplay.
Leave it at `0` (the default) when you are not measuring: the renderer then issues no
GPU timestamp queries.

The readout shows:

- current FPS and the 1% low, from the wall-clock gap between frames
- average and p99 CPU milliseconds
- average and p99 GPU milliseconds, or `gpu n/a` until a timestamp query completes

CPU time is the work from the end of the frame limiter to the `Present` call. The limiter
sleep and the wait inside `Present` are not included. GPU time is a D3D11 timestamp pair
around that frame's GPU commands, divided by the disjoint-query frequency. A disjoint
result is dropped, and `GetData` is called with `D3D11_ASYNC_GETDATA_DONOTFLUSH` so a late
query does not stall the CPU. The window title and the exit log still use the wall-clock
samples, which `FrameStats` records on every frame.

World chunks are frustum culled on the camera pass. A chunk is skipped only when
its bounds sit entirely outside the view, so a box that touches the screen is
still drawn. The same path is the Wrench 3D viewport. The shadow pass still
draws every chunk, so a brush outside the view can cast a shadow into it. The
test is six plane checks per chunk and does not change gameplay.

## Material textures

The client keeps every layer in `assets/materials/` resident, including while the
default map is loaded. There are 133 material-image layers (162 runtime layers including the
29 built-ins). Each map is 512 px with a full mip chain.

| | One map | Colour + normal + ORM |
|---|---:|---:|
| Before, RGBA8 | 1,398,100 bytes | 557,841,900 bytes (532.0 MiB) |
| After | BC7 or BC5 is 349,552 bytes; ORM stays RGBA8 | 278,928,132 bytes (266.0 MiB) |

Colour is `DXGI_FORMAT_BC7_UNORM_SRGB` (stored sRGB, sampled linear). Normals are
`DXGI_FORMAT_BC5_UNORM` (linear; the shader rebuilds Z). ORM stays linear RGBA8.
That is the `CreateTexture2D` allocation, not a GPU profiler capture. The two
compressed arrays are a quarter of their old size, so the three maps together
drop from 532.0 MiB to 266.0 MiB.

## Server tick allocations

The warmed authoritative tick uses bounded reusable storage:

- Input commands use a fixed ring with a 64-command effective limit; pending actions are fixed
  at 32. Scope and client/server tick histories are fixed 256-entry rings.
- Lag-compensation history allocates its per-player ring when a session is registered. The map is
  reserved for `max_clients`; recording, lookup, and expiry do not grow storage.
- Temporary player collision boxes and combat targets are reserved for the configured client
  limit. Grenades and dropped weapons are capped at 32 and reserve that capacity before play.
- Bot smoke centres use a stack array. Server shotgun pellets are visited one at a time instead of
  building a temporary direction vector. Dropped-weapon floor and pickup callbacks use non-owning
  function pointers.
- Snapshot building reuses one snapshot and 16 KiB serialization buffer per recipient, pre-reserved
  for the protocol limits. Dedicated and listen servers send borrowed packet views rather than
  copying a vector for every recipient. A view is valid only until the next snapshot build or a
  session change. Snapshot views now run recipient-specific enemy visibility checks against map
  walls and active smoke; this path uses stack-only ray tests and remains covered by the zero-allocation
  test. The additional scratch buffers use 16 KiB per configured client, and the ray-query CPU cost
  has not yet been benchmarked.

`GameServer.WarmTickActionsAndSnapshotViewsDoNotAllocate` replaces the global C++ allocation
operators in the test executable and measures a warmed, two-client run: an input command, a
successful body shot, smoke and decoy throws through detonation, a dropped-weapon pickup, bot
smoke-sight checks, 360 further ticks, and snapshot views. It observed zero `operator new` and
`operator new[]` allocations during the measured section. Run `ai-test` to repeat the check
alongside the behavior suite.

This is a steady-state guarantee, not a claim that every server operation is allocation-free.
Connection/bot creation and history registration allocate outside the tick loop. Socket receive
and input-batch parsing, handshake/time-sync replies, `build_time_sync_packets()`, and the owning
convenience APIs `build_snapshot()`, `build_snapshot_for()`, and `build_snapshot_packets()` can
allocate. Runtime snapshot loops use `build_snapshot_packet_views()` instead. Diagnostic formatting
on movement rejection or timeout, and allocations performed by a configured log sink, are also
outside the measured normal path; disconnect/expiry may deallocate retained storage.

## Baseline

From the repository root, after a release build:

```powershell
.\build\windows-gcc-release\game\client\openstrike.exe --frames 600 --exec "r_perf_overlay 1"
```

`--frames N` renders N frames on `assets/maps/default.wmap` and exits. The exit line prints
the wall-clock average, p99, and 1% low FPS. Add `--map assets\maps\default.bsp` to load a
compiled map. For an uncapped run set `fps_max 0` in the `--exec` string and leave `vsync` at
`0`. `fps_max` otherwise defaults to 400, which caps the result.
## Renderer benchmark

`--benchmark` runs `assets/maps/render_bench.wmap` with frozen input and writes a JSON report.
It is a deterministic renderer smoke test, not a substitute for a production map capture:

```powershell
.\build\windows-gcc-release\game\client\openstrike.exe --benchmark `
  --frames 240 --benchmark-warmup 60 `
  --benchmark-out C:\Users\siR\OpenStrikeBuild\render_bench_verified.json
```

The default without `--frames` measures 1200 frames after warm-up. Warm-up defaults to 60.
`--map` overrides the scene when testing another map. The JSON includes wall-clock FPS/frame
times, CPU/GPU averages and p99 values, per-pass GPU timings, draw and triangle counts, texture
and mesh bytes, GPU name, resolution, actual MSAA sample count, shadow size, hero settings, and
material/hero layer counts. Unavailable GPU timestamps are `null`, never zero.

Benchmark mode pins the workload after the user config and `autoexec.cfg`: VSync and the frame
cap are off, native resolution and FSR are off, MSAA is 4x, the shadow map is 4096, filtering is
8x, HDR/high shader detail are on, and the hero budget is 64 MiB. An explicit `--exec` runs last
and can override them for an experiment. The renderer reports the actual MSAA count, not the
requested cvar value.

### RTX 5070 smoke baseline, 2026-12-08

Windows, `windows-gcc-release`, 1920×1080 fullscreen-windowed, 240 frames with 60 warm-up frames:

| Metric | Result |
|---|---:|
| Average / 1% low FPS | 1650.68 / 1400.95 |
| Wall-clock frame average / p99 | 0.606 / 0.714 ms |
| CPU average / p99 | 0.090 / 0.140 ms |
| GPU average / p99 | 0.448 / 0.508 ms |
| Draw calls / triangles | 41 / 110,183 |
| Texture memory | 526,245,608 bytes (501.9 MiB) |
| Mesh memory | 47,255,488 bytes (45.1 MiB) |
| Material / hero layers | 162 / 24 colour + 8 normal |

Per-pass GPU average: shadow 0.065 ms, world 0.321 ms, characters 0.025 ms, viewmodel 0.013 ms,
post 0.013 ms, UI 0.011 ms. The hero path uses 42.7 MiB of its 64 MiB budget. The texture total
is 501.9 MiB, so the existing 320 MB material-memory budget is currently exceeded even though the
hero budget passes. The scene is 13 brushes, 16 culling chunks, three props and four targets:
useful for regression detection, but not a representative competitive-map budget.

`--screenshot <path>` stages the swap chain back buffer just before `Present()` on the final
frame and writes an uncompressed RGBA8 PNG via `engine/renderer/png_writer.h`. On-GPU capture
still awaits a Windows D3D11 verification run before using `--benchmark` + `--screenshot` as a
visual-regression gate.

## Server tick benchmark

Run the 128 Hz authoritative-server workloads with:

```sh
build/linux-server-release/tests/os_tests --gtest_filter="GameServerPerf.*"
```

- `GameServerPerf.TenPlayerTickCost` connects 10 clients to a 2,000-box collision world,
  excludes 64 warm-up ticks, measures 512 ticks, and builds every recipient's visibility-filtered
  snapshot on every tick.
- `GameServerPerf.TenPlayerOccludedMapTickCost` adds 2,000 `combat_walls` with a central dividing
  wall so all 5v5 opponent pairs fail all 11 visibility ray samples per tick.

Measured on the Linux release host (`linux-server-release`, 2026-12-09) before and after adding
`AabbBvh` (`CollisionWorld` static box/slope/convex BVH + `WallBvh` for `combat_walls`, plus
checking active smoke spheres before wall rays in `bot_can_see`):

| Scenario | Before | After | 128 Hz budget |
|---|---|---|---|
| `TenPlayerTickCost` (2,000 boxes) | sim 28.8 µs, snap 6.4 µs, p99 62.3 µs, max 86.8 µs | sim 2.7 µs, snap 6.2 µs, p99 19.2 µs, max 45.0 µs | 7,812.5 µs |
| `TenPlayerOccludedMapTickCost` (2,000 occluded walls) | sim 34.4 µs, snap 3,474.8 µs, p99 4,428.6 µs, max 8,486.9 µs | sim 3.3 µs, snap 39.4 µs, p99 69.4 µs, max 101.1 µs | 7,812.5 µs |

- `GameServerPerf.FiveVsFiveActiveCombatTickCost` runs 5v5 active combat (2 human clients receiving per-recipient visibility snapshots + 8 combat bots steering around pillars, firing bursts, killing, and resetting rounds across 512 measured ticks on 2,000 boxes). Measured on `linux-server-release`: **simulation 4.3 µs, snapshots 5.8 µs (avg 2,070 B/tick), total p99 101.9 µs, max 227.4 µs** against the 7,812.5 µs budget (`< 3%` of one tick at max; numbers vary slightly between runs with bot engagement RNG).

These benchmarks assert that simulation and total p99 stay below one 128 Hz tick in memory. They do not measure socket send/receive over real UDP links, production `.wmap` art density, or the dedicated server's OS scheduler jitter. The production server already records tick lateness with `TickHistogram` and logs p99/max in its periodic stats.
