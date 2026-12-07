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

## Baseline

From the repository root, after a release build:

```powershell
.\build\windows-gcc-release\game\client\openstrike.exe --frames 600 --exec "r_perf_overlay 1"
```

`--frames N` renders N frames on `assets/maps/default.wmap` and exits. The exit line prints
the wall-clock average, p99, and 1% low FPS. Add `--map assets\maps\default.bsp` to load a
compiled map. For an uncapped run set `fps_max 0` in the `--exec` string and leave `vsync` at
`0`. `fps_max` otherwise defaults to 400, which caps the result.
