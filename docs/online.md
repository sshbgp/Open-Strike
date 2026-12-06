# Online play and matchmaking: plan

## How competitive shooters do it

- **Dedicated, authoritative servers.** The server runs the game. Clients only send inputs, and the server corrects any client that disagrees with it. Open-Strike already works this way: `server/` simulates at 128 Hz.
- **Lag compensation.** When a shot arrives, the server rewinds the other players to where the shooter saw them. CS2's "sub-tick" goes one step further: each input carries a timestamp inside its tick.
- **Matchmaking is a separate service.** A small backend groups players into a match, assigns them a free server process, and hands back its address. Large studios use Agones (Kubernetes) together with Open Match, or Nakama. These are made for many servers spread across regions.

## Recommendation for one VPS

Kubernetes, Agones and Open Match are too much machinery for a single test box. Grow in stages:

1. **Now:** build only the dedicated server for Linux. Run it on the VPS under systemd or Docker, then connect from the game's online tab using `ip:port`.
2. **Next:** add a small "master server" service. Game servers send it a heartbeat, and the game client lists them in a server browser.
3. **Later:** add matchmaking queues to that service. It starts a server process for each match, on its own port, and sends the address to the players. Move to Nakama or Agones only if you outgrow one machine.

Security: the server never trusts the client. Rate-limit packets, check every packet's size, and open only the game's UDP port.

## Sources
- [Valve: Source multiplayer networking](https://developer.valvesoftware.com/wiki/Source_Multiplayer_Networking)
- [Valve: latency compensation](https://developer.valvesoftware.com/wiki/Latency_Compensating_Methods_in_Client/Server_In-game_Protocol_Design_and_Optimization)
- [CS2 sub-tick explained (Dignitas)](https://dignitas.gg/articles/how-cs2-processes-your-shots-a-guide-to-sub-tick-and-server-refresh-rates)
- [Agones](https://github.com/agones-dev/agones), [Open Match](https://cloud.google.com/blog/products/open-source/open-match-flexible-and-extensible-matchmaking-for-games)
- [Nakama authoritative multiplayer](https://heroiclabs.com/docs/nakama/concepts/multiplayer/authoritative/)
