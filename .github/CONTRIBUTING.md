# Contributing to Open-Strike

Thanks for helping. This guide covers what a good change looks like.

## Ground rules

- **Original content only.** Code and assets must be yours or permissively licensed
  (CC0, CC-BY, MIT, OFL…). Never submit Valve or other proprietary assets, and do not
  recreate existing maps. Record every third-party asset in
  [third-party-assets.md](../docs/third-party-assets.md).
- **Keep changes focused.** One feature or fix per pull request; no unrelated refactors.
- **Never commit** build output, local configs, credentials or personal paths
  (see [SECURITY.md](SECURITY.md)).

## Workflow

1. Build and run the tests ([docs/building.md](../docs/building.md)):
   `powershell -ExecutionPolicy Bypass -File scripts/build_windows.ps1`
2. Add or update tests in `tests/<module>/` for any new logic.
3. Format changed files: `clang-format -i <files>` (style in `.clang-format`).
4. If you touched console commands or cvars, run `python3 scripts/gen_console_reference.py`.
5. If you touched `assets/`, run `openstrike_asset_validator assets`.
6. Update the docs in `docs/` when behaviour changes.

CI (`.github/workflows/ci.yml`) builds Windows MSYS2 GCC with warnings as errors and runs the tests and format checks.

## Code style

- C++26, 4-space indentation, 100-column limit, warnings clean (`-Wall -Wextra -Wpedantic -Wshadow`).
- `snake_case` for functions and variables, `PascalCase` for types, `kPascalCase` for constants.
- Prefer small functions, value types and explicit ownership; no raw `new`/`delete`.
- The server is authoritative: validate every value that arrives from the network.
- Comments explain *why*, not what the next line does. Don't leave stubs that claim a
  feature exists.

## Commit messages

`area: short imperative summary` — for example `wrench: add clip tool` or
`renderer: fix z-fighting on decals`. Explain the reason in the body when it is not obvious.
