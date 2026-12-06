# Steamworks integration: readiness audit and plan

Status: **audit and plan only. No Steam code exists yet.** Labels used below: *existing*, *partial*, *missing*, *planned*.

## 1. Current architecture (audited 2026-12-05)

| Area | Finding | Status |
|---|---|---|
| Build | CMake + GCC 16 (MSYS2 UCRT64), C++26, `-Werror`. Dependencies are fetched and pinned (SDL3, ImGui, cgltf, nlohmann_json, GoogleTest). The top-level `CMakeLists.txt` stops with an error on non-Windows. | existing |
| Client | `game/client/` uses SDL3 for windowing and input, D3D11 for rendering, and an SDL3 audio mixer. | existing |
| Dedicated server | `server/dedicated/main.cpp` runs on top of `server/simulation/game_server.cpp`. It runs a fixed tick (default **128 Hz**, settable from 16 to 512), up to 64 clients, and a rate limit per client. It links only `os_server os_net os_mapdoc os_sim os_core`: no SDL, D3D or ImGui, so the code itself is portable. | existing |
| Transport | `engine/networking/udp_socket.*` is raw UDP with Winsock and POSIX branches already written. A peer is identified by its `Endpoint` (IP string + port). | existing |
| Protocol | `protocol.*` defines a binary packet format (version 5) with 13 packet types: hello/welcome, input commands and batches, snapshots, shot/buy/plant/defuse/reload/select requests, and time ping/pong. Packets that fail to decode are dropped, and their size is capped. | existing |
| Authority | The server simulates movement, shooting with lag compensation (`lag_compensation.*`), buying and the bomb. The client predicts its own movement (`predicting_client.*`) and interpolates other players (`snapshot_interpolation.*`). | existing |
| Identity | `ClientHello` carries only `client_nonce` and a free-text `name` (cut to 10 characters). The server has no idea **who** a player is; a session is just an IP and port. | missing |
| Connection handshake | Fixed 2026-12-05: a challenge cookie is required before a slot is given (protocol v6); input from unknown addresses is ignored. Originally any valid input packet from an unknown address created a session. | existing |
| Matchmaking, lobbies, server browser | None. The player types `ip:port` in the main menu (`start_network`). `docs/online.md` holds the plan for a master server. | missing |
| Persistence (stats, achievements, cloud) | None. The only per-user file is `openstrike.cfg` in the SDL pref path. | missing |
| Platform layer | `engine/platform/` wraps SDL (window, input, clipboard). There is no platform-services interface yet. | partial |

## 2. Target architecture

The rule: **Steam is a service provider plugged in at the edges, never a dependency of gameplay.** Game rules, the simulation, the protocol and the server tick do not know Steam exists.

```
engine/online/                       (new, platform-neutral interfaces)
  online_services.h    IOnlineServices: identity(), friends(), presence(), stats(), cloud(), lobbies()
  identity.h           PlayerId {provider, uint64}, AuthTicket {bytes}
  transport.h          ITransport: send(peer, bytes), receive(), peer = opaque handle
  null_services.cpp    offline / LAN implementation (the default, always built)
platform/steam/                      (new, built only when OS_WITH_STEAM=ON)
  steam_services.cpp   ISteamUser, ISteamFriends, ISteamMatchmaking, ISteamUserStats, ISteamRemoteStorage
  steam_transport.cpp  ISteamNetworkingSockets / ISteamNetworkingMessages (SDR)
  steam_game_server.cpp SteamGameServer_Init, BeginAuthSession, server browser listing
```

| Feature | Where it plugs in | Notes |
|---|---|---|
| Authentication (SteamID) | The client sends a ticket from `GetAuthTicketForWebApi`/`GetAuthSessionTicket` inside a new `client_auth` packet. The dedicated server calls `BeginAuthSession` and only creates the session once Steam has validated it. | The server gets `PlayerId` from the result, never from the client's say-so. The name comes from Steam, not from `ClientHello`. |
| Transport / SDR | `ITransport` gets a second implementation on top of `ISteamNetworkingSockets`, so `GameServer` takes "peer + bytes" instead of `Endpoint`. Raw UDP stays for LAN, dev builds and CI. | SDR hides server IPs (DDoS protection) and adds about 0–10 ms. The 128-tick loop stays the same; only the socket below changes. |
| Lobbies, friends, invites | Client only: `ISteamMatchmaking` lobby → once the party is ready, the lobby owner gets a server assigned → `SetLobbyGameServer` → members connect. Invites use `GameLobbyJoinRequested_t` and `+connect_lobby` on the command line. | No lobby code on the dedicated server. |
| Matchmaking | Phase 1: the Steam server browser (`ISteamMatchmakingServers`) lists dedicated servers, each set up with `SteamGameServer_Init` and `SetKeyValue`. Phase 2: skill queues run by our own matchmaker (see `docs/online.md`), which hands out servers and receives match results from the servers. | Steam has no skill-based matchmaker, so ranked queues will always be our own backend. |
| Achievements / stats | `IStats` interface. Competitive stats (kills, wins) are reported by the **dedicated server** through `ISteamGameServerStats`, which the client cannot fake. Cosmetic or achievement unlocks driven by those stats. | Stats are never written from client-side gameplay events. |
| Rich Presence | `IPresence::set("status", "Competitive – de_x 7:5")` called from the client's session state. | Cosmetic only. |
| Steam Cloud | Auto-Cloud set up in the Steamworks partner site for `openstrike.cfg` (no code needed), or `ISteamRemoteStorage` behind `ICloud`. | Sync settings and binds only, never anything that affects matches. |
| Playtest | A separate Playtest app ID with the same build. The app ID comes from `steam_appid.txt` and a CMake option. | No code differences. |
| Dedicated server distribution | Ship a separate "Dedicated Server" tool app on Steam (anonymous `steamcmd` login), in Windows and Linux builds. Use `steam_api` in GameServer mode, or run without Steam using `--insecure` for LAN. | Linux needs the server-only CMake build (roadmap step 1). |

## 3. Missing systems and dependencies

- **Steamworks SDK.** It is proprietary and can't be fetched publicly. It needs a Steamworks partner account, and the SDK goes in `third_party/steamworks/`, git-ignored. The redistributable `steam_api64.dll` / `libsteam_api.so` ship with the game. The build must still work without the SDK (`OS_WITH_STEAM=OFF`, the default).
- **Steam app ID** and a Steamworks partner account (the Steam Direct fee), plus a separate app ID for the dedicated server.
- **GCC / MinGW compatibility.** `steam_api` exposes a C++ ABI built for MSVC. The flat C API (`steam_api_flat.h`) works from GCC, or you can use clang-cl/MSVC for the Steam module only. This is the **biggest technical risk** and needs a proof of concept first.
- A **connection handshake with a challenge** (needed anyway, Steam or not).
- An **`ITransport` abstraction**: `GameServer` currently uses `net::Endpoint` directly.
- A **Linux server-only build path** in CMake.
- An **online services interface plus an offline implementation**.

## 4. Roadmap (in priority order)

| # | Work | Why first | Size |
|---|---|---|---|
| 1 | **Done 2026-12-05: challenge handshake.** Only `client_hello` → `server_challenge(cookie)` → `client_hello(cookie)` creates a session, and input from unknown addresses is ignored. Add tests. | Fixes a real exploit now, and gives the place where Steam auth plugs in later. | S |
| 2 | **Linux dedicated server build.** Let CMake build the server, net, sim, core, game rules and mapdoc libraries on Linux. Add a Dockerfile and systemd unit. | Needed for the VPS and for the Steam Linux server. | M |
| 3 | **`engine/online` interfaces plus a null implementation.** Wire the client to `IOnlineServices` (name, presence, stats calls), all doing nothing. | Lets later Steam work add files rather than edit gameplay code. | S |
| 4 | **`ITransport` refactor.** `GameServer` takes an opaque `PeerId`; UDP becomes one implementation. | Needed before SDR. Pure refactor, covered by the existing network tests. | M |
| 5 | **Steam proof of concept** (`OS_WITH_STEAM=ON`). `SteamAPI_Init`, persona name, Rich Presence, using the flat API with GCC. | Proves the toolchain works before investing more. | S |
| 6 | **Steam auth** on the dedicated server (GameServer API, `BeginAuthSession`, VAC flag). The server's `PlayerId` comes from Steam. | Real identity, bans and stats depend on it. | M |
| 7 | **Server browser** (master server listing via the GameServer API) plus the menu's server list. | First online discovery. | M |
| 8 | **Lobbies, friends and invites.** | Playing with friends. | M |
| 9 | **SDR transport** (`ISteamNetworkingSockets`). | IP hiding and better routing. | M |
| 10 | **Stats and achievements reported by the server**, plus Cloud for config. | Retention features. | S–M |
| 11 | **Our own matchmaker** (queues and server allocation on the VPS). | Ranked play. | L |

## 5. Source-code changes required (by step)

- **Step 1:**
  - `protocol.h/.cpp`: new `server_challenge` packet, a cookie field in `ClientHello`, and `kProtocolVersion` → 6.
  - `game_server.cpp`: only a hello carrying a valid cookie calls `find_or_create_session`; input packets use `find_session`.
  - `network_client.cpp`: answer the challenge.
  - `tests/networking/*`: cover spoofed input and a bad cookie.
- **Step 2:** root `CMakeLists.txt` (replace the hard `FATAL_ERROR` with `OS_SERVER_ONLY` on non-Windows), `engine/CMakeLists.txt` (skip the renderer, audio and platform libraries), `game/`, `tools/`, `editor/`, `tests/` (only the server-side subset), and new `deploy/` files.
- **Step 3:** new `engine/online/`; the client's `main.cpp` calls `online.presence()` and similar at session changes.
- **Step 4:** `server/simulation/game_server.*` (`Endpoint` → `PeerId`), `server/dedicated/main.cpp`, `network_client.*`.
- **Steps 5–10:** new `platform/steam/` folder behind `if(OS_WITH_STEAM)`. Gameplay code is untouched.

## 6. Build and testing strategy

- The default build has **no Steam** and stays exactly as it is today; CI keeps building it.
- `OS_WITH_STEAM=ON` is a second preset, built locally or on CI runners that hold the SDK as a secret.
- **Unit tests** run against the null services and a fake `ITransport` (an in-memory pipe), so networking tests never need Steam running.
- **Integration testing:** two Steam accounts, the Playtest app ID, and a dedicated server on the VPS in Steam GameServer mode. Check the auth-reject path with a forged ticket.
- **Performance:** the existing `network_simulator` and `net_client` tools measure tick timing; the 128 Hz budget is re-checked after the transport refactor.

## 7. Security considerations

- **The server is the only authority.** Steam auth answers "who is this", never "what happened". Kills, damage, economy and stats are computed on the server.
- **Challenge cookies** (step 1) stop spoofed-address slot exhaustion. Steam auth tickets are checked with `BeginAuthSession`, and the session is dropped on `ValidateAuthTicketResponse` failure or a VAC ban.
- **Never trust the client's SteamID or name fields.** Take them from the server-side auth result.
- **Keep the existing hard limits:** packet size limits, the per-client packet rate limit, and decode-or-drop.
- **SDR** hides the dedicated server's IP. Raw-UDP servers on the VPS still need a firewall allowing only the game port, and rate limiting.
- **Secrets:** the Steam Web API publisher key and the server login tokens (GSLT) stay out of the repository, held in environment variables or a server config outside git.
- **VAC** needs Steam's integration plus a server flag. Plan for an anti-cheat strategy of our own (server-side checks, demos and reviews); VAC alone is not enough.
