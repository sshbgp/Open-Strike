# Third-Party Asset Provenance

Open-Strike does not use Valve/CS maps, models, textures, sounds or animation assets.

## Characters, weapons and animation

All original, built from code by `tools/blender/build_defaults.py`: the default mannequin
(`assets/models/characters/default.glb`: skeleton, body and every animation clip), the world
weapons (`assets/models/weapons/*.glb`) and the animated first-person rigs
(`assets/models/viewmodels/*.glb`). No third-party models or animation clips are used; the
Quaternius CC0 body and animation library used earlier were removed on 2026-12-05.

Earlier weapon packs, characters and maps were moved out of the repository on 2026-12-05
(archived outside the repo) and are no longer distributed.

## Textures

| Files | Source | Licence |
|---|---|---|
| `assets/materials/*.jpg` | [ambientCG](https://ambientcg.com/) | CC0 1.0 Universal |

## Fonts

| Files | Source | Licence |
|---|---|---|
| `assets/fonts/BarlowSemiCondensed-{Medium,Bold}.ttf` | [Barlow](https://github.com/jpt/barlow) via [Google Fonts](https://github.com/google/fonts/tree/main/ofl/barlowsemicondensed) | SIL Open Font License 1.1 (`assets/fonts/OFL.txt`) |
| `assets/fonts/Inter-{Regular,SemiBold}.ttf` | [Inter 4.1](https://github.com/rsms/inter) by Rasmus Andersson | SIL Open Font License 1.1 (`assets/fonts/Inter-OFL.txt`) |
| `assets/fonts/lucide.ttf` | [Lucide icons 1.88.0](https://lucide.dev) icon font | ISC licence (`assets/fonts/lucide-LICENSE.txt`) |

## Audio

No audio assets are currently shipped. The prior generated placeholder WAVs were
removed; runtime playback is disabled until original/licensed production audio is
added.

## Original/procedural content

- Blockout player skeleton/mesh: `game/maps/player_model.cpp`.
- Blockout props: `assets/models/blockout/*.glb`, `assets/props/crate.gltf`.
- Maps: `assets/maps/*.wmap`, compiled to original OSBSP1 `.bsp`.

## Engine/tool dependencies

SDL3, Dear ImGui, glm, nlohmann/json, cgltf, stb and GoogleTest retain their upstream
licences. See `NOTICE`, `LICENSE` and dependency source headers.

## Range material textures (ambientCG, CC0 1.0)

assets/materials/{gravel,dirt,grass,corrugated,plywood,rubber,painted_metal,range_concrete,sandbag,diamond_plate,rust,ground}.jpg
from ambientCG.com (Gravel043, Ground109, Grass004, CorrugatedSteel005, Wood089, Rubber004,
PaintedMetal004, Concrete047A, Fabric030, DiamondPlate008A, Metal041B, Ground037), resized to 512 px. CC0 1.0.
assets/materials/{rock,asphalt,stone_block,cast_concrete}.jpg from ambientCG.com (Rock030, Asphalt026C,
Bricks076C, Concrete034), resized to 512 px. CC0 1.0.
assets/materials/{foliage,conifer}.png are composited from ambientCG LeafSet024 and LeafSet019 (CC0 1.0)
by tools/blender/build_foliage_textures.py; grass_blades.png is procedural (original).

Material library (2026-12-05), ambientCG, Lennart Demes, CC0 1.0, 1K colour maps and DirectX normal maps (`<name>_normal.jpg`):

| File | Source | URL | Licence |
|---|---|---|---|
| `assets/materials/brick_red.jpg` | ambientCG Bricks105 (1K colour map) | https://ambientcg.com/a/Bricks105 | CC0 1.0 |
| `assets/materials/paving.jpg` | ambientCG PavingStones138 (1K colour map) | https://ambientcg.com/a/PavingStones138 | CC0 1.0 |
| `assets/materials/tiles_white.jpg` | ambientCG Tiles101 (1K colour map) | https://ambientcg.com/a/Tiles101 | CC0 1.0 |
| `assets/materials/planks.jpg` | ambientCG Planks037A (1K colour map) | https://ambientcg.com/a/Planks037A | CC0 1.0 |
| `assets/materials/metal_brushed.jpg` | ambientCG Metal046B (1K colour map) | https://ambientcg.com/a/Metal046B | CC0 1.0 |
| `assets/materials/concrete_smooth.jpg` | ambientCG Concrete044C (1K colour map) | https://ambientcg.com/a/Concrete044C | CC0 1.0 |
| `assets/materials/plaster.jpg` | ambientCG Plaster001 (1K colour map) | https://ambientcg.com/a/Plaster001 | CC0 1.0 |
| `assets/materials/metal_plates.jpg` | ambientCG MetalPlates013 (1K colour map) | https://ambientcg.com/a/MetalPlates013 | CC0 1.0 |
| `assets/materials/tiles_floor.jpg` | ambientCG Tiles074 (1K colour map) | https://ambientcg.com/a/Tiles074 | CC0 1.0 |
| `assets/materials/wood_floor.jpg` | ambientCG WoodFloor051 (1K colour map) | https://ambientcg.com/a/WoodFloor051 | CC0 1.0 |

## AK-47 model
Used in assets/models/viewmodels/ak47.glb, assets/models/weapons/ak47.glb, assets/models/weapons/ak47_dropped.glb and assets/materials/ak47_*.png. Source and licence: assets_src/weapons/rifles/ak47/source/wburton_cc_by/.
Changes: rescaled to 880 mm, re-oriented, split into receiver/magazine/bolt, re-rigged with Open-Strike arms and animations; spare magazine and loose cartridges removed; textures resized to 512 px engine layers.
This work is based on "Ak47" (https://sketchfab.com/3d-models/ak47-831519a097d84e079fd8bc4b15e5b57d) by wburton (https://sketchfab.com/wburton95) licensed under CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)

## First-person arms
The AK-47 viewmodel arms are original geometry. `tools/blender/build_fp_arm.py` builds them from `assets/source/arms/hand.json` (proportions traced from a CC BY 4.0 glove photo; the photo is not shipped). They are not an MPFB body.
Other viewmodels still start from an MPFB human (MakeHuman for Blender, extensions.blender.org; that output is CC0) in `tools/blender/fp_arms.py`, then replace the hand skin with the same traced hand.
