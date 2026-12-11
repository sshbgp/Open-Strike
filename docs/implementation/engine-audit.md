# Engine audit checkpoint

2026-12-11. Phase 1 is in progress. The initial Phase 0 inventory is below. The base revision is
`cf36095ded07d313eade2bb99fc439c039f73b66` on `main`. Both the local tracking ref and GitHub's
`main` matched it when checked. The starting working tree had 252 status entries, mostly assets and
Blender tools. All art inspection used those working-tree exports. No asset was regenerated or saved
to the source tree. No commit, push or deployment has been made.

## Working environment and evidence

- WSL2 Debian ran CMake 3.31.6, GCC 14.2.0 and Clang 19.1.7. Windows ran MSYS2 UCRT64 GCC 16.2.0,
  Direct3D 11 on the RTX 5070 and Blender 5.3.0. The installed `ai-test` builds in
  `C:\Users\siR\OpenStrikeBuild\src`. The workspace's Linux build directories already contained the
  pinned dependencies.
- Linux Release baseline passed 470/470 with local UDP access. The restricted sandbox caused 12
  socket tests to fail at baseline. The unrestricted rerun passed all 12.
- The final Linux Release and ASan/UBSan/LeakSanitizer suites each passed 473 tests. Windows
  Release `ai-test` passed 518 tests. The existing protocol parser fuzzer completed 10,000
  iterations with ASan and LeakSanitizer enabled.
- Evidence is under `C:\Users\siR\OpenStrikeBuild\audit-cf36095`. Wrench's loopback inspector
  on port 27901 loaded both current GLBs and reported their active clips and socket positions.
  The screenshot captures were opened and reviewed. Blender imported both GLBs, rendered each rig,
  and opened the editable AK-47 source at `assets_src/weapons/rifles/ak47/source/ak47.blend`.
- The character export contains 60 joints and 41 clips. Wrench displayed the segmented mannequin
  in idle, walk, run, crouch and jump poses. The character is development art.
- The AK-47 viewmodel contains 50 joints, 12 clips and five socket joints. The live D3D11 client
  displayed the settled idle pose at 1024×768 and 1920×1080 with the weapon and sleeves visible.
  At 1920×1080, a gameplay smoke test fired two rounds, sampled `ak47_fire` at 28 rounds,
  saw `ak47_reload` while the magazine still held 28 rounds and observed `ak47_idle` with
  30 rounds and 88 reserve after about 2.53 seconds (configured reload 2.45 seconds). The
  Wrench reload at clip time 0.400 s and game's reload at 0.413 s are available as screenshots.
  Wrench's lower preview retained different muzzle positions at 0 s and past the last frame.
  Animation event synchronization, gameplay empty reload and full grip/clipping acceptance remain open.
- A real Windows game client connected over local UDP to the WSL Linux dedicated server
  configured at 128 Hz. It received 201 snapshots, moved and disconnected cleanly. The server
  logged motion and sampled 1.073–1.095 ms tick scheduling lateness p99 in the two connected
  one-second reports. The connection was short and local to this machine.
- Asset validator smoke checked 767 files with zero errors and one warning for the benchmark
  map's lack of buy zones.

## Subsystem inventory

This is an initial inventory. Verification covers the behaviors listed in the evidence column.

| Subsystem | Classification | Evidence and remaining work |
|---|---|---|
| Build and CI | Partially working | Linux Release and Windows Release builds and tests ran locally. CI defines Windows Debug, Linux Release, sanitizer, parser fuzzing, formatting and static analysis. A clean dependency fetch and Windows Debug still need fresh verification. |
| glTF skinning import | Partially working | Game and Wrench share `game/maps/skinned_gltf.cpp`. Regression tests cover mesh/joint space, nested static ancestors, bind matrices, weight normalization and malformed influences. Import still supports a single skin and four influences, and currently handles joint TRS animation with linear sampling. |
| Character art | Placeholder | Blender and Wrench renders show the segmented mannequin. The export and gameplay clips are available for pipeline tests. Finished body geometry, deformation topology, textured art and editable character source still need delivery. |
| Animation and bones | Partially working | Tests cover gaits, skeletal layering, procedural aim, foot planting, ragdoll and sockets. Palette matrix interpolation can change apparent bone lengths during transitions. Direction changes and action timing still need runtime comparison. |
| First-person arms and weapons | Partially working | Current AK-47 import, idle placements, viewport coverage and named clips are verified. Final hand contact, bolt and magazine motion, actual reload timing and all other weapon assets remain open. |
| Wrench and Blender tools | Partially working | Wrench ran animation preview and control commands. Blender 5.3 loaded source and runtime files. Reimport, default materials and weapon editing require an end-to-end pass. |
| D3D11 renderer and performance | Partially working | Real Windows captures and fixed-scene GPU timer reports. Lighting is predominantly sun/sky and shadows. Representative combat, low settings, long-session frame times and memory sampling are open. |
| Movement and collision | Partially working | Linux tests exercise steering, slopes, stairs, acceleration and prediction. Player feel and consistency during actual play need measurements. |
| Combat and authoritative simulation | Partially working | Local simulation and UDP tests exercise weapons, shots, grenades and round rules. A live offline AK-47 fire/reload check passed. Networked combat, empty reloads and full match acceptance remain open. |
| Networking and telemetry | Partially working | Version 22, real loopback UDP tests, in-process 5v5 timing tests and a short Windows client to Linux 128 Hz connection. Cross-machine play, sustained sessions, representative scheduling lateness and throughput acceptance are open. |
| Server security | Partially working | Defensive validation and regression coverage exist for authoritative shots, message parsing, sessions and rate limits. Production hardening and extended sanitizer coverage remain open. |
| Map compiler, collision and visibility | Partially working | OSBSP version 1 loads in tests, collision has a runtime BVH and Wrench builds map documents. Compiled PVS is missing. Runtime server visibility is a separate system. |
| Bots and navigation | Partially working | Client navigation graph and simulated AI exist. Server simulation exposes bots internally and the client listen-server can add them. Dedicated CLI has no equivalent bot option. Full objective play and navigation baking remain open. |
| Match loop | Implemented but unverified end to end | Rules/tests cover match and round transitions. A complete MR12 match, spectating, reconnects and side switching need gameplay acceptance. |
| Audio and input | Partially working | Client initialized SDL audio and exited in the captured sessions. Four sound files loaded with synthesized fallbacks. Focus, raw mouse, concurrent playback and device/shutdown edge cases remain open. |
| UI and configuration | Partially working | HUD appeared in both resolutions, and the isolated config path passed the Windows profile hash check. Menu flows, settings parity and telemetry need dedicated tests. |
| Deployment | Implemented but unverified | Linux installer, systemd service and VPS script are present. No staging, remote server operation or production changes in this checkpoint. |

## Repairs and design decisions

- **Skin transform and weights.** The loader used to pretransform vertices by the mesh node while
  evaluating joints with non-joint ancestors stripped out. It now applies only the axis conversion
  to input geometry and preserves static ancestor transforms in the joint's parent chain. Matrix
  joints retain the authored transform. The palette applies the inverse bind in joint space,
  preserving the same engine-space output for CPU, GPU and sockets. Unsupported animated ancestors,
  invalid inverse binds, extra influence sets and malformed weights are rejected. Valid weights are
  normalized once for both CPU and GPU. [Khronos glTF 2.0 skinning and joint hierarchy](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#skins)
- **Clip endpoint sampling.** The sampler previously wrapped every time value, including exact
  endpoints used by one-shots and Wrench's non-looping preview. Their palettes and sockets now
  sample the final frame. Existing looping callers keep their playback mode. A departing viewmodel
  clip advances at its own rate during the crossfade.
- **Wrench first-person parity.** Game and Wrench use the same Classic FOV conversion, weapon
  origin and offset transform. Wrench uploads the CT sleeve variant for a viewmodel so its preview
  has one visible sleeve set. The muzzle projection test samples the named idle clip and includes
  a 4:3 viewport bound.
- **Capture configuration.** Windows SDL resolves the account's normal known-folder location.
  The first capture attempt rewrote the normal player config despite a process-level environment
  override. No verified pre-run copy was available. Later captures used the new `--config-dir`
  option, with the normal config's hash checked before and after.

## Performance sample

Fixed `render_bench.wmap` scene, Windows Release, RTX 5070, 4x MSAA, 120 warm-up frames and 1,200
sampled frames. Captured after the importer changes, before the clip-endpoint and Wrench parity
changes. Both runs averaged 41 draws and 109,347 triangles.

| Resolution | Avg FPS | 1% low FPS | Frame p99 | CPU avg | GPU avg | Estimated texture allocation |
|---|---:|---:|---:|---:|---:|---:|
| 1024×768 | 2319.25 | 1386.19 | 0.721 ms | 0.086 ms | 0.270 ms | 461.7 MiB |
| 1920×1080 | 1506.55 | 1168.09 | 0.856 ms | 0.100 ms | 0.501 ms | 505.9 MiB |

The 505.9 MiB figure is the renderer's total texture allocation estimate. Its 64 MiB configured
cap applies to hero texture arrays. The report schema currently has no 0.1% low or OS-measured
VRAM field. These are fixed-scene captures. A fully simulated 5v5 match remains unmeasured.

## Prioritized backlog

| Severity | Dependency | Files or area | Work and acceptance |
|---|---|---|---|
| High | Verified importer | `game/maps/skinned_gltf.cpp`, `game/client/meshes.cpp`, Wrench preview | Compare CPU and GPU at sampled keyframes. Finish STEP/CUBICSPLINE handling, quaternion validation and local-space crossfades. Assert finite palettes, final-frame equality, preserved bone lengths and socket alignment. |
| High | Verified bind and animation pipeline | `assets_src`, `tools/blender/build_defaults.py`, character GLB | Create a finished original character with editable Blender source, deformation-friendly mesh, UVs and original textures. Review rig and deformation in Blender, Wrench and a live match. |
| High | Verified importer and Wrench parity | AK-47 GLB, authored holds, `game/client/main.cpp`, `game/maps/viewmodel_animator.cpp` | Verify both grips, equipment transitions, receiver/bolt/magazine animations and muzzle attachment in both aspect ratios. Extend the live ammunition/animation check to empty reload, timing under a nondefault animation rate, and authoritative multiplayer. |
| High | Character and AK-47 reference accepted | `animation_state_machine.cpp`, client remote player presentation | Connect and verify movement, jump/land, fire/reload, weapon switch, objectives and death on a remote rendered player. Check weapon sockets and server collision stay consistent. |
| High | Playable reference pipeline | `server/dedicated`, `server/simulation`, `engine/networking`, `tools/net_client` | Run Linux dedicated and independent clients, then Windows game clients with RTT/loss/jitter/reorder and reconnect. Record 30-minute 5v5 soak, p99 tick scheduling lateness and simulation cost against the 7.8125 ms budget. |
| High | Full match and bot inputs | `game/rules`, `game/bots`, `server/dedicated` | Test MR12, bomb objectives, side switching and spectator/reconnect behavior. Expose configurable dedicated bots as needed for a reproducible 5v5 scene. |
| Medium | Representative replayable scenes | `game/client/benchmark.h`, `engine/renderer`, shaders | Measure 0.1% low, CPU/GPU timings, animation, memory and stalls on empty, populated and active combat scenes. Profile before changing texture budgets or rendering passes. |
| Medium | Representative map scenes and measurements | `game/maps/bsp.cpp`, Wrench compiler, renderer | Validate map semantics and baseline BVH performance. Pursue conservative visibility only once a measurable bottleneck and no false culling can be demonstrated. |
| Medium | AK-47 reference accepted | `tools/blender`, Wrench asset tools, remaining viewmodel assets | Build the per-weapon manifest and use the accepted reference to verify hold, clips, materials and validation per weapon. |
| Medium | Stable Windows gameplay | `engine/audio`, `engine/input`, `game/ui`, config | Reproduce audio shutdown and focus transitions, verify settings persist and test HUD legibility in both aspect ratios. |
| Medium | Representative local gameplay stable | `deploy`, CI | Reproduce clean platform builds and run targeted sanitizers. Use an isolated staging service for Internet verification when authorized. |

## Reproduce

From the repository root, build Linux with
`cmake --build --preset linux-server-release --parallel 6` and run
`ctest --test-dir build/linux-server-release --output-on-failure`. For ASan/UBSan, build
`cmake --build --preset linux-server-sanitize --parallel 6` and run
`build/linux-server-sanitize/tests/os_tests --gtest_brief=1`. Test discovery and execution need
permission for LeakSanitizer and the local socket tests need UDP access. Run `ai-test` for Windows
Release and `openstrike_asset_validator.exe assets` from the build mirror.

For a settled AK-47 capture on Windows, run from the source mirror and use a separate config
directory for each QA session.

```powershell
.\build\windows-gcc-release\game\client\openstrike.exe --config-dir build\capture-profile --windowed --width 1024 --height 768 --frames 150 --map assets/maps/default.wmap --exec "fps_max 120" --exec "give ak47" --exec "viewmodel_play idle" --screenshot build\ak47-4x3.png
.\build\windows-gcc-release\game\client\openstrike.exe --config-dir build\capture-profile --windowed --width 1920 --height 1080 --benchmark --benchmark-warmup 120 --frames 1320 --benchmark-out build\renderer-baseline.json
.\build\windows-gcc-release\editor\wrench\wrench.exe --inspect assets/models/viewmodels/ak47.glb
```

Set Wrench's inspector pose via loopback port 27901 using `clip ak47_reload`, then `time 0.4`.
Use `state` to record the clip and sockets. Complete Phase 1 by verifying sampled joint/attachment
poses against Blender, including crossfade endpoints, then proceed to the original reference
character and gameplay-linked AK-47 acceptance.
