# Performance audit

Commit `9e085c0`, 2026-12-06. **No benchmark was run for this audit.** All numbers below are either cited or labelled as estimates.

## 1. Known measurements

| What | Value | Source |
|---|---|---|
| Client FPS, dev machine, 1600×900, after PBR | about 1,780 FPS | [DOC `core-game-roadmap.md` M4.1] |
| Server tick, idle | 128–130 ticks per logged second | [RUN 2026-12-06] |
| Server tick time per tick, with players | **not measured** | |
| Bandwidth | **not measured** (estimate about 190 KB/s per client with 10 players; see the networking audit) | |
| 1% lows, frame pacing, input latency | **not measured** | |

## 2. Code-level risks (ranked)

| # | Risk | Location | Effect | Fix |
|---|---|---|---|---|
| P-1 | Full `CollisionWorld` copied per player per tick | `game_server.cpp:844` | Heap allocation and copying proportional to map size × players × 128 Hz. Grows with real maps. | Keep the static world, pass dynamic player boxes separately |
| P-2 | Server sleep granularity (no high-resolution timer) | `server/dedicated/main.cpp:301` | Tick bursts; uneven snapshot spacing, which shows up as jitter | `timeBeginPeriod(1)` or a high-resolution waitable timer; log the tick-time histogram |
| P-3 | Full snapshots at 128 Hz to every client | `build_snapshot_packets` | Bandwidth grows with players² | Delta compression and per-client relevance (M7.5) |
| P-4 | No instancing, occlusion culling or LOD | renderer | Draw calls scale with props | M4.7 |
| P-5 | All material layers resident and uncompressed | `material_layers.h` | VRAM, load time; older GPUs | BC7/BC5 (M4.2), streaming later |
| P-6 | HLSL compiled at every startup | renderer init | Load time | Cache compiled bytecode |
| P-7 | 3,904-line client loop | `main.cpp` | Hard to profile; allocations hidden in per-frame vectors | Split and add scoped CPU timers |
| P-8 | Viewmodel hot reload polls file time | `main.cpp` | Small per-frame `stat` | Poll every 0.5 s or only in development builds |

## 3. Instrumentation to add before optimising

1. **CPU frame timers**: scoped timers for simulate, animation, render submit and UI, shown in the overlay and reported through `state` on the control port.
2. **GPU timestamps** (`D3D11_QUERY_TIMESTAMP`) per pass: shadow, opaque, viewmodel, UI (roadmap mentions `r_gpu_timing`).
3. **Frame-time log**: `--benchmark <seconds>` writes frame times, then reports average, p1 lows, p99 and maximum.
4. **Server tick histogram**: tick duration p50, p99 and maximum, plus late-tick count, in the stats line.
5. **Bandwidth counters**: bytes in and out per client per second.
6. **Bot load test**: `network_simulator` with 10 headless clients for 5 minutes; CI asserts a tick p99 under 2 ms (M8.2).
7. **Latency probe**: click-to-photon is not measurable in software. Measure input-sample-to-present time instead.
