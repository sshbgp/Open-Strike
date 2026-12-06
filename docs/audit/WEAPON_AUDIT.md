# Weapon system audit

Commit `9e085c0`, 2026-12-06.

## 1. Architecture

| Part | Where | Status |
|---|---|---|
| Definition | `engine/weapons/weapon_def.h` `WeaponDef` | Implemented. Holds damage, RPM, magazine, reserve, reload, armour penetration, range, 4 hit multipliers, spread model, recoil list, pellets, wall penetration, zoom FOV, move speed, team, price, kill reward, model and skin metadata. |
| Built-in catalog | `weapon_catalog.cpp:118-147` `kSpecs` (7 rows) | Implemented |
| File weapons | `assets/weapons/*.osweapon` JSON, loaded after the built-ins and sorted by name (`weapon_catalog.cpp:151-175`) | Implemented |
| **Weapon ids** | Index into the catalog (`WeaponId` = `uint8_t`) | **Risk (P1):** ids are positional. If a client and a server have different `.osweapon` files, the same id means different weapons. The handshake has no catalog hash (0 hits in `protocol.h`). |
| Runtime | `weapon.cpp` `Weapon::try_fire`, `start_reload`, `tick`, `pellet_directions` | Implemented, server-authoritative |
| Inventory | Server: `ClientSession::loadout[3]`. Client: `game/client/loadout.h` (mirror). | 3 slots (primary, secondary, melee); grenades outside the inventory |
| Switching | `select_weapon` packet | Instant, with no deploy time |
| Drops and pickups | `engine/weapons/dropped_weapons.*`, server `drop_weapon`, `tick_dropped_weapons` | IMPLEMENTED AND VERIFIED (online and offline) [TEST + RUN] |
| Sounds | `engine/audio/sound_synth.cpp`: synthesized per category; an optional WAV override with the same name | No per-weapon sound; **0 `.wav` files** in `assets/` |
| Skins | `skin_name` and `skin_texture` strings | PLACEHOLDER: metadata only, never rendered differently |
| Attachments (suppressor on/off, scopes) | | COMPLETELY MISSING (the USP-S suppressor is modelled, not functional) |

## 2. Current catalog

| id | Team | Catalog | Config | Gameplay | Recoil | 1P viewmodel (clips) | World model | 3P anim set | Sound | PBR textures | Usable online |
|---|---|---|---|---|---|---|---|---|---|---|---|
| usp_s | Defenders | built-in | code | yes | generic | yes (6) | yes | `pistol` | synth (pistol) | yes | yes |
| glock17 | Attackers | built-in | code | yes | generic | yes (6) | yes | `pistol` | synth | yes | yes |
| ak47 | Both | file | `ak47.osweapon` | yes | generated, stored | yes (12 + 9 leftover source clips) | yes + `_dropped` | `rifle` | synth | yes (CC-BY scan) | yes |
| rifle ("Default Rifle") | Both | built-in | code | yes, **same stats as ak47** | generic | yes (6) | yes | `rifle` | synth | basic | yes |
| shotgun | Both | built-in | code | yes, 9 pellets | not applicable | yes (5, no `reload_empty`) | yes | `shotgun` | synth | basic | yes |
| awp | Both | built-in | code | yes, 40° zoom | not applicable | yes (6) | yes | `sniper` | synth | yes | yes (scope flag trusted, see gameplay audit) |
| m9_bayonet | Defenders | built-in | code | melee 40 damage, 64 range | — | yes (4) | yes | `knife` | synth | yes | yes |
| butterfly | Attackers | built-in | code | melee | — | yes (4) | yes | `knife` | synth | yes | yes |

Orphans:
- `assets/models/{viewmodels,weapons}/{pistol,sniper,knife}.glb` have no catalog entry, so they are never loaded.
- They are still rebuilt by `tools/blender/build_defaults.py:688-739`.

The AK-47's GLB contains 9 `Armature.003|…` clips from its source model, which are unused.

The knife has no secondary (heavy) attack and no backstab rule. Melee uses the hitscan path with a 64-unit range.

## 3. Coverage against a full competitive roster

The project uses original names where it chose to (for example Glock-17). The table maps roles, not trademarks.

Columns:
- **Cat.** = catalog entry exists.
- **Cfg** = weapon configuration exists.
- **Rcl** = individually authored recoil.
- **1P** = first-person model.
- **3P** = third-person / world model.
- **Anim** = animation clips.
- **Snd** = dedicated sound.
- **Tex** = material and textures.
- **Match** = usable in an online match.

A dash (–) means none of the columns exists.

| Role | Cat. | Cfg | Rcl | 1P | 3P | Anim | Snd | Tex | Match |
|---|---|---|---|---|---|---|---|---|---|
| **Pistols** | | | | | | | | | |
| Starting pistol, attackers (Glock role) | ✓ glock17 | ✓ | ✗ | ✓ | ✓ | ✓ | ✗ | ✓ | ✓ |
| Starting pistol, defenders (USP-S) | ✓ usp_s | ✓ | ✗ | ✓ | ✓ | ✓ | ✗ | ✓ | ✓ |
| Alternative starting pistol, defenders (P2000 role) | – | | | | | | | | |
| P250 role | – | | | | | | | | |
| Five-SeveN role / Tec-9 role / CZ75 role | – | | | | | | | | |
| Dual pistols | – | | | | | | | | |
| Heavy pistol (Desert Eagle role), revolver | – | | | | | | | | |
| **SMGs** (MAC-10, MP9, MP7, MP5, UMP-45, P90, Bizon roles) | – (category enum exists) | | | | | | | | |
| **Rifles** | | | | | | | | | |
| AK-47 | ✓ | ✓ file | ✗ | ✓ | ✓ | ✓ | ✗ | ✓ | ✓ (both teams; normally attackers only) |
| Default Rifle (no real counterpart) | ✓ | ✓ | ✗ | ✓ | ✓ | ✓ | ✗ | basic | ✓ |
| M4A4 / M4A1-S roles (defender rifles) | – | | | | | | | | |
| Galil / FAMAS roles (budget rifles) | – | | | | | | | | |
| SG 553 / AUG roles (scoped rifles) | – | | | | | | | | |
| **Snipers** | | | | | | | | | |
| AWP | ✓ | ✓ | n/a | ✓ | ✓ | ✓ | ✗ | ✓ | ✓ |
| SSG 08 role, auto-snipers | – | | | | | | | | |
| **Shotguns** | | | | | | | | | |
| Pump (Nova role) | ✓ shotgun | ✓ | n/a | ✓ | ✓ | ✓ | ✗ | basic | ✓ |
| XM1014 / Sawed-Off / MAG-7 roles | – | | | | | | | | |
| **Machine guns** (M249, Negev roles) | – | | | | | | | | |
| **Melee** | ✓ m9_bayonet, butterfly | ✓ | n/a | ✓ | ✓ | ✓ (4) | ✗ | ✓ | ✓ |
| **Grenades** HE / Flash / Smoke | client-only `GrenadeType` | code | n/a | ✗ (drawn as spheres) | ✗ | ✗ | synth | ✗ | ✗ online |
| Molotov / Incendiary / Decoy | – | | | | | | | | |
| **Equipment** | | | | | | | | | |
| Kevlar + helmet | ✓ `kBuyBodyArmor` (always includes a helmet) | | | | | | | | ✓ |
| Kevlar only | – | | | | | | | | |
| Defuse kit | – | | | | | | | | |
| Zeus (taser) | – | | | | | | | | |
| Bomb (C4) model and entity | – (a flag only) | | | | | | | | |

**Summary:** 8 of about 40 competitive roster roles have a catalog entry. None has an individually authored spray pattern or a dedicated sound.

## 4. Weapon Maker (`editor/wrench/weapon_maker.cpp`, `draw_weapon_maker`)

What it does [SRC, plus `docs/wrench.md`]:
- edits every `WeaponDef` field;
- shows the spray pattern;
- saves to `assets/weapons/<id>.osweapon` (the format is documented in `weapon_file.*`).

The Model Inspector (`model_inspector.cpp`) previews GLBs:
- clips, sockets and the first-person view;
- validator results and textures;
- grip editing with a Blender rebuild;
- "Open in Blender" and auto-reload.

Missing for professional use:
1. A recoil **pattern editor** that lets you drag points, plus a spray simulator against a wall with a recovery preview.
2. Model, animation and sound **assignment** with a picker per clip and event.
3. **Validation** of the weapon file against its model: required clips per category, sockets (`muzzle`, `magazine`, `eject`), a reload time that matches the clip.
4. A **balance table** comparing weapons: TTK by range, armour, price-to-damage.
5. Catalog **hashing**, so servers and clients refuse mismatched weapon sets.
6. One-click "create weapon from template", which writes the Blender source, viewmodel rig, world model and `.osweapon` together.
