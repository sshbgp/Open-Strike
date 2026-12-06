# Stage 1 test report

## Follow-up, later 2026-12-06 (uncommitted)

Protocol v12 map fingerprint, prediction against other players, input hold/catch-up, tick-lateness histogram, fuzz test.

| Check | Command | Result |
|---|---|---|
| Linux server suite | `cmake --preset linux-server-release` then `./build/linux-server-release/tests/os_tests` (Debian GCC 14.2, warnings as errors) | **319/319 passed** |
| Windows client suite | `ai-test` | **Not run** for this follow-up |

The section below is the earlier `c298553` record. It is not a result for the protocol v12 follow-up.

Date: 2026-12-06. Code: commit `c298553` on `main`.

## Verification levels

| Level | Status |
|---|---|
| Locally verified | Yes: `windows-gcc-release`, MSYS2 GCC 16.2, `-Werror`; results in §1 |
| Verified by GitHub CI | Yes: run 47622806140 on `c298553`: `format`, `windows-msys2` (debug build + `ctest`), `cppcheck` all succeeded |
| Scripted runtime tests | Yes, localhost only: §1 process-level runs 1 and 2 (scripted clients and the game driven through the control port) |
| Real human multiplayer | **No** |
| Not yet verified | At `c298553`: latency, loss and jitter against the real server; five-minute stability; tick lateness; map mismatch; fuzzing; bandwidth. The follow-up above covers map mismatch, fuzzing, and latency/loss prediction on Linux. Still open: ±10 ms reorder, the five-minute run, tick-lateness p99 on a live server, bandwidth, and Windows `ai-test`. See [STAGE_1_SHOT_SECURITY.md §9](STAGE_1_SHOT_SECURITY.md) |

## 1. Results

| Check | Command | Result |
|---|---|---|
| Unit and integration tests | `ai-test` | **300/300 passed** (274 before `shot_security_tests.cpp` was added; that file holds 27) |
| Formatting | `git ls-files '*.cpp' '*.h' \| xargs clang-format --dry-run --Werror` (19.1.7, as CI) | 0 violations |
| Static analysis | the CI `cppcheck --enable=warning,portability …` command | 0 errors or warnings |
| Asset validator | `openstrike_asset_validator.exe assets` | 177 files, 0 errors, 0 warnings |
| Build | client, dedicated server, Wrench, tools, tests | OK |
| Dedicated server tick | 12 s idle run plus two loaded runs | 128–130 ticks per logged second (same as the audit baseline) |
| Process-level run 1 | `openstrike_server` + 2 × `net_client` (attacker fires at tick 500) | Server log: `player 1 hit player 2 head for 120.0`; round won 1:0; attacker money $4,350 |
| Process-level run 2 | `openstrike_server` + **game client** (`--control --connect`) + `net_client` defender; `setang 0 0`, `+attack` 0.5 s | Game reports `glock17`, ammo 20 → 16. Server `shots4/1/3`: the first shot was accepted and killed (`head for 120.0`); the other 3 were rejected because the round had ended. The dropped USP-S reached the game. The user config was backed up and restored. |
| CI (GitHub Actions) | run 47622806140 on `c298553` | format, windows-msys2, cppcheck: success |

## 2. Proof that the tests reproduce the original vulnerabilities

The v9 behaviour was temporarily put back into `game_server.cpp`:
- seed = `shot.sequence`;
- bullet origin = client origin;
- `scoped = true`.

Then `ShotSecurity.*` was run, and the file was restored from a copy afterwards. **8 tests failed**, as intended:
- `ClientSequenceDoesNotChangeSpread`, `ServerSecretDecidesSpreadReproducibly` (seed);
- `ForgedOriginBehindWallStillHitsTheWall`, `ForgedOriginCannotShootAroundCorner` (origin);
- `UnscopedAwpShotGetsNoScopePenalty`, `ScopeNeedsSettleTime`, `ScopeDropsAfterShotUntilZoomReleased`, `ZoomIgnoredWithoutScopeAndDuringReloadAndAfterSwitch` (scope).

The tick-rate test was checked the same way:
- with `predictor_.set_tick_seconds` disabled, `ClientPredictsAtServerTickRate` failed (prediction error 1.87 units);
- with the fix it passes (0.03 units);
- before the pre-welcome input fix it also failed, with a server queue depth of 1 and an error of 3.84 units.

## 3. New tests (`tests/networking/shot_security_tests.cpp`)

| Area | Tests |
|---|---|
| Shot authority | `ClientSequenceDoesNotChangeSpread`, `ServerSecretDecidesSpreadReproducibly`, `ValidShotHitsWithServerResolution` |
| Scope authority | `UnscopedAwpShotGetsNoScopePenalty`, `ScopeNeedsSettleTime`, `ScopeDropsAfterShotUntilZoomReleased`, `ZoomIgnoredWithoutScopeAndDuringReloadAndAfterSwitch`, `ScopeRuleIsSharedByClientAndServer` |
| Origin and direction | `NonFiniteShotPacketsAreDropped`, `InvalidDirectionsAreRejected`, `ImpossibleOriginIsRejected`, `ForgedOriginBehindWallStillHitsTheWall`, `ForgedOriginCannotShootAroundCorner`, `LegitimateShotPastWallEdgeHits` |
| Weapon state and timing | `FireRateIsEnforcedPerTick`, `EmptyMagazineAndReloadBlockShots`, `DeadPlayerCannotShoot`, `WrongWeaponAndInvalidSwitchAreRejected`, `ShotThenSwitchKeepsClientOrder` |
| Networking | `ReplayedAndFutureShotsAreRejected`, `MalformedAndOldVersionShotsAreIgnored`, `StaleShotWithoutInputTimesOut`, `WelcomeReportsTickRateAndCatalogHash` |
| Information | `EnemyMoneyIsHiddenPerTeam` |
| Real client ↔ server over localhost UDP | `ShotSecurityLoopback.ClientPredictsAtServerTickRate` (64 Hz server; also asserts an empty input queue), `ClientRefusesServerWithDifferentWeapons` |
| Performance | `GameServerPerf.TenPlayerTickCost` (asserts < 1 tick; prints µs) |

`protocol_tests.cpp` adds:
- `WelcomeCarriesTickRateAndCatalogHash`;
- `ShotRejectsNonFiniteVectors`;
- `InputCommandCarriesZoomAndRejectsUnknownFlags`;
- `OldProtocolVersionIsRejected`;
- the old scope-byte test now asserts that the v9 trailing byte is rejected.

## 4. Existing tests changed, and why

The behaviour changed on purpose:
- shots resolve in the tick after their input tick;
- shots must name the held weapon;
- select, reload and drop run in the tick.

No assertion was removed or weakened. The tests now send input and the weapon id and advance one tick, as a real client does:
- `ServerShotAppliesDamageWithRewind`, `ShotStopsAtAuthoritativeMapWall` (now also asserts the shot was not rejected);
- `ServerAppliesSpreadToAirborneShots`: it would otherwise have passed without resolving the shot. It now asserts `shots_accepted == 1`.
- `RejectsSpoofedShotOrigin`, `BuyRifleFireAndReload`, `BuyRulesSwitchingAndShotgunPellets`, `DropRequestThrowsHeldGunButNotKnife`.

## 5. Not verified

- A match with several human players.
- Behaviour on a real network with loss and reordering (only localhost).
- Bandwidth.
- The menu's Connect button path; the game was started with `--connect`.

**Unit tests do not prove online competitive security.** They prove the server rejects the specific manipulations above.
