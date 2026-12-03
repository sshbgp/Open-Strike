# Open-Strike Architecture

Open-Strike is an independent C++26 engine. It does not link Unreal, Unity or Godot.

## Layers

- `engine/simulation` equivalents (`movement`, `collision`, `weapons`): deterministic,
  headless, no rendering dependencies.
- `engine/networking`: versioned UDP protocol, authoritative server core, prediction,
  reconciliation, interpolation and lag-compensation history.
- `engine/renderer`: Direct3D 11 (Windows default) and Vulkan (Linux) backends with a shared renderer API, world chunks, shadows, sky, MSAA, GPU skinning and UI.
- `engine/platform`: SDL3 window/input and Vulkan surface bridge.
- `game`: client, runtime map loading, geometry generation, match rules and HUD.
- `server`: dedicated 128 Hz authoritative host.
- `editor/wrench`: separate editor executable and document/import/compiler modules.
- `tools`: movement lab, shooting lab, network simulator, net client, map compiler.

## Data flow

1. Platform samples input and mouse deltas.
2. Client builds timestamped movement commands and predicts locally.
3. UDP server simulates authoritative movement/combat at fixed 128 Hz.
4. Protocol-v3 snapshots reconcile the client, feed interpolation and carry player yaw.
5. The renderer uploads per-player skin palettes and draws remote humanoids with GPU skinning.
6. Renderer consumes presentation state; it never owns authoritative gameplay state.

## Invariants

- Simulation is independent from frame rate and rendering.
- Server is authoritative for position, damage and round state.
- Map collision is separate from render geometry.
- Production maps compile from Wrench `.wmap` sources into Open-Strike OSBSP1 `.bsp` packages.
- Wrench document/compiler code is separate from the runtime game.
- Third-party dependencies retain their licenses and are pinned.

See `README.md` and `BUILDING.txt` for build, run and usage documentation.
