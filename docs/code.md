# Coding conventions

Derived from the existing code, `.clang-format`, `.clang-tidy` and `.editorconfig`. When this file and the code disagree, follow the code around the change and fix this file.

## Language and tooling
- C++26 on GCC (MSYS2 UCRT64) through CMake presets `windows-gcc-debug` / `windows-gcc-release`; see [building.md](building.md).
- Formatting: `.clang-format` (LLVM base, 4-space indent, 100 columns, attached braces, `int* p` / `int& r`). Run clang-format on changed files; CI checks it.
- Static analysis: `.clang-tidy` (bugprone, performance, a few modernize checks). Enable with `-DOS_ENABLE_CLANG_TIDY=ON`.
- Files: UTF-8, LF line endings, final newline, no trailing whitespace.

## Naming (as used in `engine/`, `game/`, `server/`)
| Kind | Style | Example |
|---|---|---|
| Namespace | lower case | `ose` |
| Types (struct/class/enum) | PascalCase | `CombatWorld`, `HitboxSet`, `HitGroup` |
| Functions and methods | snake_case | `ray_vs_aabb`, `make_player_hitboxes`, `active_weapon_id()` |
| Variables and fields | snake_case | `t_enter`, `shared_walls`, `last_client_tick` |
| Private members | snake_case + trailing `_` | `config_`, `history_`, `movement_` |
| Constants | `k` + PascalCase | `kMaxShotOriginError`, `kMaxShotLeadTicks` |
| Enum count sentinel | `count` | `HitGroup::count` |

## Style
- Headers start with `#pragma once`; include paths are rooted at the repo (`"engine/weapons/weapon.h"`), project includes before standard ones.
- Mark value-returning functions `[[nodiscard]]`.
- Default member initializers on structs (`float health = 100.0f;`).
- Comments explain *why* and the contract (units, ranges, who owns what), not what the next line does.
- Gameplay code is deterministic and headless: no rendering, platform or wall-clock time in `engine/movement`, `engine/weapons`, `game/rules`, `server/simulation`.
- No per-tick heap allocation or large copies in the server loop (see Stage 1 item 8 in the roadmap).

## Networking and security
- The server is authoritative. Never trust client values: check packet size, ranges, finiteness (`std::isfinite`), sequence and tick windows.
- Protocol changes bump the protocol version and add tests in `tests/networking`.

## Tests
- GoogleTest, one folder per module in `tests/` (binary `os_tests`).
- New logic gets a test; a bug fix gets a test that fails without the fix.
