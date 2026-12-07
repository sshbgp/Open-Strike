# Blender → Wrench → engine pipeline audit

Commit `9e085c0`, 2026-12-06.

> Correction (2026-12-07): the AK viewmodel arms are built by `tools/blender/build_fp_arm.py`
> from the traced parts. `fp_arms.py` remains the builder for the other viewmodels. The table
> below is the 2026-12-06 audit.

## 1. What exists

| Piece | File | What it does | Verified |
|---|---|---|---|
| Procedural weapon and viewmodel builder | `tools/blender/build_defaults.py` | Builds 10 world models and 11 viewmodel rigs from code. Box/cylinder parts, generated PBR textures, generated arms (`fp_arms.py`), per-weapon grips, keyframed clips. CLI: `-- weapons`, `-- viewmodel <id>`. | [RUN] headless Blender 5.3, 2026-12-06 |
| AK-47 builder | `tools/blender/build_ak47.py` | Imports the CC-BY scanned AK, cleans it, rigs it, writes 12 clips; `-- viewmodel` rebuilds the rig only | [RUN] |
| Exporter add-on | `tools/blender/openstrike_addon.py` | Exports GLB plus `<mat>`, `<mat>_normal`, `<mat>_orm` PNGs; checks names and clips | Used by the scripts |
| Live bridge | `tools/blender/blender_bridge.py`, `live_build.py` | Drives a running Blender (Blender Lab MCP extension, port 9876) | [RUN, earlier sessions] |
| Foliage textures | `build_foliage_textures.py` | Texture generation | not checked |
| Validator | `game/maps/asset_validation.*`, `openstrike_asset_validator.exe` | Required clips, sockets, skinning, budgets, melee detection | [RUN] 177 files, 0 errors, 0 warnings |
| Wrench Model Inspector | `editor/wrench/model_inspector.*` | Preview, first-person view, checks, textures, grip editor, "Open in Blender", auto-reload on export | [RUN] via control port |
| Wrench interop | `editor/wrench/interop.*` | Finds Blender, maps an asset to its `.blend` source | [TEST `WrenchInterop`] |
| Game hot reload | `main.cpp` viewmodel reload | Re-reads the GLB when its file time changes | [RUN] |

**Conventions** [SRC, plus `docs/3d-production-architecture.md`]:
- Weapon model space is barrel +X, top +Z (glTF converted to Z-up).
- 1 unit = 1 inch in game; Blender works in metres, scaled on import.
- Materials are named layers in `assets/materials/`.

## 2. Does Blender → Wrench → game work without manual steps?

**For weapons: yes.**
1. Run the script (or "Open in Blender", then edit and export).
2. Files land in `assets/`.
3. Wrench and the game reload automatically.
4. The validator checks them.

**For maps:** Wrench authors brushes and places glTF props, and the compiler writes `.bsp`. Props have **no collision** unless brushes are added by hand (roadmap M5.2).

**For characters:** there is only one character and no script that rebuilds it. Adding a new character means exporting a GLB on the same 50-joint skeleton by hand.

## 3. Problems

| # | Problem | Impact |
|---|---|---|
| A-1 | The Windows build mirror (`C:\Users\siR\OpenStrikeBuild\src`) and the WSL repo are separate copies. Blender and Wrench write into the mirror; files must be copied back by hand. | Lost or resurrected files (it already happened once). Make one folder the single source, or add a sync-back step for `assets/` only. |
| A-2 | Clips are procedural keyframes in Python | Fine as placeholders; production animation needs a hand-animation path (an action library per weapon class) |
| A-3 | No texture compression; PNG only | Memory and load time (engine audit) |
| A-4 | No collision export (`UCX_` hulls) | Props are walk-through |
| A-5 | No LOD export | Performance at scale |
| A-6 | Orphan generated assets (`pistol`, `sniper`, `knife`) | Confusion; wasted build time |
| A-7 | The AK GLB carries 9 unused source clips | Size; confusing clip lists |
| A-8 | Character pipeline not scripted | Blocks several team models |
| A-9 | No asset manifest or hash | Client/server/content mismatches go undetected |

## 4. Recommended pipeline architecture

```
Blender source (.blend, or a procedural script)  ── one per asset in assets_src/<type>/<id>/
   │  openstrike_addon: export profile per type (weapon_world, viewmodel_rig, character, prop, map_piece)
   ▼
Validation (asset_validation, the same code in Blender CI, Wrench and the game)
   │  names, scale, axes, clips per category, sockets, UVs, texel density, triangle budgets, UCX_ hulls, LODs
   ▼
Export: GLB + PBR PNGs → BC7/BC5 DDS (offline compressor) → assets/
   ▼
Wrench: Model Inspector (preview, checks), Weapon Maker (bind model/clips/sounds), map placement
   ▼
Manifest: assets/manifest.json (id → files, hash) — the server and client compare hashes at connect
   ▼
Engine: loads by id; hot-reloads in development
```

Automation that is possible:
- **Weapon families** from parameterised part libraries. `build_defaults.py` already does this for 10 guns; extend it with receiver, barrel, stock and magazine modules.
- **Props:** a modular kit (crates, barrels, walls, doors, pipes) from parameterised generators, plus trim-sheet materials.
- **Materials:** procedural PBR textures, already done for weapons; extend with a material graph per surface type (concrete, metal, wood, plaster).
- **Viewmodel grips:** already automated (hold JSON → IK in Blender).

Still needs a human:
- character sculpting and hand animation quality;
- final art direction.
