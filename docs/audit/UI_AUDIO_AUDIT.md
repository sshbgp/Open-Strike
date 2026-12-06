# UI and audio audit

Commit `9e085c0`, 2026-12-06.

## 1. Audio (`engine/audio/*`, `game/client/game_audio.*`)

| Item | Status | Evidence |
|---|---|---|
| Engine | SDL3 float stream with its own mixer callback | `audio.cpp:17-45` |
| Sounds | **All synthesized in code** (`sound_synth.cpp`): gunshots with reverb and action clack, footsteps, land and others; an optional WAV override by name | `game_audio.cpp:28-31`; **0 `.wav` files** in `assets/` |
| 3D | Distance falloff, stereo pan, low-pass for distance and behind the listener | `spatial.h:11-33` |
| HRTF, elevation cues, occlusion and obstruction through walls, reverb zones | COMPLETELY MISSING | Competitive audio needs occlusion and up/down cues most |
| Footsteps | IMPLEMENTED, remote players included (`main.cpp:3229`) | Not surface-dependent |
| Weapon sounds per weapon | PARTIAL (per category) | |
| Reload, grenade and explosion sounds | Synthesized | |
| Voice chat | COMPLETELY MISSING | |
| Mixer buses and volume groups | PARTIAL (master and gain) | |
| Tests | 4 [TEST] | |

## 2. UI (Dear ImGui on D3D11, `game/ui`, `game/client/*screen*`)

| Screen | Status | Notes |
|---|---|---|
| Main menu | IMPLEMENTED (rebuilt 2026-12-06) | `main_menu.cpp`. The Start button path was **not clicked during automated tests** (it uses the same start code as `start_mode`, which was verified). |
| HUD: health, armour, money, ammo, weapon list, round timer, score | IMPLEMENTED AND VERIFIED | [RUN screenshots]; `hud_layout` [TEST 5] |
| Crosshair with preview | IMPLEMENTED | commit `b34f18f` |
| Radar | IMPLEMENTED (minimap) | [RUN] top-left |
| Kill feed, scoreboard | IMPLEMENTED | |
| Buy menu | IMPLEMENTED | Restyle pending (roadmap M6.2) |
| Settings | IMPLEMENTED (old style) | |
| Pause menu | IMPLEMENTED (old style) | |
| Console with suggestions | IMPLEMENTED | [TEST 15] |
| Match results screen | COMPLETELY MISSING | |
| Spectator UI | COMPLETELY MISSING | |
| Inventory / skins | COMPLETELY MISSING | |
| Plant and defuse progress bars | Blocked (instant plant and defuse) | |
| Grenade HUD | PARTIAL (offline) | |
