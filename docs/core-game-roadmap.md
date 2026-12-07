# Development roadmap

This is the project's single active roadmap. It lists confirmed gaps and points to the
subsystem docs that own their details. Completed work belongs in source control history,
not in a second dated audit. Updated 2026-12-07.

## Current baseline

- Briscard is the C++26 engine; the client and Wrench editor target Windows/D3D11, while the
  dedicated server also supports Linux. See [architecture](architecture.md) and
  [building](building.md).
- The server owns the 128 Hz simulation, combat, match state and grenade decisions.
  Recipient-specific snapshots now redact opponents hidden by static walls or active smoke.
  This runtime filter is **not** compiled PVS or renderer occlusion; see
  [map formats](map-format.md) and [technical decisions](technical-decisions.md).
- The weapon roster and viewmodels are present, but not every weapon has received the same
  reference-traced modelling pass. Use the [weapon gold standard](weapon-gold-standard.md)
  and [weapon references](weapon-references.md) as the production criteria.
- First-person arms and hands have a separate, still-open
  [worklist](TODO-viewmodel-arms.md). Keep it as the detailed checklist rather than
  duplicating those tasks here.

## Active gaps

### Map visibility and rendering

Build actual visibility data into the map pipeline and use it for renderer culling. The
current OSBSP1 brush-centre tree is not a PVS. Preserve the existing server-side wall/smoke
filter while developing and measuring compiled PVS and renderer occlusion.

### Weapon and character content

Continue the reference-based modelling and asset-validation workflow. Track per-weapon
requirements in the weapon documents; keep generated or blockout-quality assets clearly
labelled until their reference, silhouette, materials and in-game checks pass.

### Runtime performance evidence

Measure server tick and per-recipient visibility cost at representative player/map sizes
before adding more optimization. Record reproducible commands and results in
[performance](performance.md); do not infer performance from FPS or unit tests alone.

### Source maintainability

The top-level source layout is already divided by engine, game, server, editor, tools and
tests. Prefer extracting cohesive responsibilities inside those modules over moving files
between folders. In particular, keep future work on the large client and Wrench entry-point
translation units incremental and behavior-preserving.

## Deferred plans

- [Online play](online.md): hosted online-play and matchmaking options.
- [Steam integration](steam-integration.md): a separate plan; not a current implementation
  commitment.

## Keeping this roadmap useful

- Add only work that is still open; delete or update an item as soon as its state changes.
- Keep detailed steps, format contracts and test procedures in the relevant subsystem guide.
- Do not add a competing roadmap, asset-status matrix or point-in-time audit.
