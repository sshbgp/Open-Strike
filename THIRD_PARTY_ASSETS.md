# Third-Party Asset Provenance

Open-Strike does not use Valve/CS maps, models, textures, sounds or animation assets.

## Weapons

| File | Source | Author | Licence |
|---|---|---|---|
| `assets/models/external/ak47_quaternius_cc0.glb` | [Poly Pizza AK47](https://poly.pizza/m/em1Hi9GuCv) | Quaternius | CC0 / public domain |
| `assets/models/external/m9_bayonet_cc0.glb` | [Poly Pizza M9 Bayonet](https://poly.pizza/m/bmQwC8leii) | AdamKokrito | CC0 / public domain |

These are used as the current first-person weapon and, after runtime normalisation,
as third-person world weapon meshes. No fake arms, hands or knife are shipped.

## Textures

| Files | Source | Licence |
|---|---|---|
| `assets/materials/*.jpg` | [ambientCG](https://ambientcg.com/) | CC0 1.0 Universal |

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
