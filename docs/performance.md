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
default map is loaded. There are 133 layers. Each map is 512 px with a full mip
chain.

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
