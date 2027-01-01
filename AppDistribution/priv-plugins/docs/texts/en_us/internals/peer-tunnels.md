# Peer tunnels and NAT traversal
When someone hosts a game behind a normal home router without port forwarding, friends can't reach either the host's HTTPS `ServerEmulator` (TCP `53640`) or the game server's RakNet UDP port. Peer tunnels solve both at once using ICE/WebRTC DataChannels (`libdatachannel` + `libjuice`, already linked into `NoobWarrior.Core` for voice chat), with a master server acting as the signaling rendezvous and optional TURN or WebSocket relay.

Because the tunnel terminates in local loopback sockets on both ends, neither `Hook/` nor the Roblox binaries need to know anything about it. Every supported engine era (2016/463, 574, 749, RCCService, and Studio LocalRCC) works the same way as a direct join.

# Architecture
```
Signaling (before the tunnel opens):
  Host  <-- HTTPS -->  Master Server (rooms + SDP)  <-- HTTPS -->  Joiner

Once connected (DTLS over ICE, TURN, or WSS relay):
  Joiner Roblox client
    HTTP -> local ServerEmulator -> local TCP bridge --(emu-http)--> Host ServerEmulator
    UDP  -> local UDP bridge -------------------------(game-udp)---> Host game server
```

Connections try three transport tiers automatically:

1. **Direct P2P over ICE/UDP (STUN):** Best latency, zero relay bandwidth on the master server.
2. **TURN relay (built-in, Cloudflare Realtime TURN, or external `coturn`):** Used automatically by ICE when configured on the master server and direct P2P is blocked. Supports `turn:` and `turns:` (TLS 443) URIs.
3. **WebSocket relay fallback (`wss://.../v1/tunnel/relay`):** When ICE fails or times out (for example, on a master behind Cloudflare Tunnel with no TURN server, or a network blocking all UDP), `PeerTunnelClient` requests a one-time relay ticket and both sides open outbound binary WebSockets (`rtc::WebSocket`) to the master's `TunnelRelayHub`.

Both ICE and WebSocket modes carry the exact same two logical channels through `TunnelBridge` (`Core/Source/Net/TunnelBridge.cpp`):

- **`emu-http` (reliable, ordered):** Multiplexes raw TCP streams from the joiner's `EmulatorProxy` to the host's `ServerEmulator` HTTPS port. Each message starts with a 5-byte big-endian header (`[StreamId: uint32][FrameType: uint8]`, where `FrameType` is `1 = Open`, `2 = Data`, `3 = Close`, `4 = Reset`) and up to 16 KiB of payload. Because TLS rides directly through the stream, headers, cookies, Range requests, and asset streaming behave identically to a direct connection.
- **`game-udp` (unreliable, unordered, `maxRetransmits = 0` on ICE):** Carries raw RakNet UDP datagrams prefixed with a 1-byte `PortIndex` (`0` for the active game server). On the host side, every connected peer gets its own ephemeral loopback UDP socket (`127.0.0.1:0`) talking to the game server so RCCService/LocalRCC sees a distinct source port per player.

Over WebSocket relay, both channels share one binary WebSocket prefixed with a 1-byte outer tag (`0x00 = Paired/Ready`, `0x01 = emu-http`, `0x02 = game-udp`). `TunnelRelayHub` (`Core/Source/Net/TunnelRelayHub.cpp`) pairs the host and joiner sockets in C++ via libevent's `evws_*`, drops `0x02` UDP frames first if a peer's send queue hits 2 MiB, and closes stalled pairs at 4 MiB. Clients send RFC 6455 WebSocket pings every 25 seconds so reverse proxies and Cloudflare Tunnel don't drop quiet rooms on idle timeout.

`TunnelBridge` is fully event-driven on `Core`'s libevent loop: TCP streams use `bufferevent` read/write/event callbacks with proper half-close (`shutdown(..., SHUT_WR/SD_SEND)`), the UDP bridge attaches an `EV_READ` libevent watch, and `libdatachannel` background threads coalesce wakeups into `Core::RunOnEventLoop()`. Incoming `emu-http` frames are never gated on the outbound buffer, avoiding bidirectional deadlocks.

# Master server signaling and rooms
Room state lives in memory in `AppDistribution/priv-plugins/master-server/lua/tunnel.lua` (`_G.TUNNEL_ROOMS` and `_G.TUNNEL_SESSIONS`) and is swept every 5 seconds by `HttpServer:OnMaintenance` as well as on every request. Because Lua handlers run on the event loop, signaling never blocks: hosts poll on a short interval via a reusable background `TunnelHttpQueue` worker (`Core/Source/Net/TunnelHttp.h`), Cloudflare Realtime TURN credentials are refreshed asynchronously via `NetClient:PostAsync`, and offers/answers carry complete gathered SDPs so a handshake takes a single round trip.

| Endpoint | Method | Purpose |
| --- | --- | --- |
| `/v1/tunnel/rooms/create` | `POST` | Registers a room (`Visibility`: `private`, `friends`, or `public`), returns `RoomId`, `JoinCode` (`NW-XXXX-XXXX`), `HostSecret`, `IceServers`, and `WsRelayEnabled`. The client and `/room/:code` qualify displayed join codes with `@<master-host>` (e.g. `NW-XXXX-XXXX@play.example.org`) so Direct Connect can route codes across federated masters automatically. |
| `/v1/tunnel/rooms/resolve` | `GET` | Checks visibility/friendship for `?code=` or `?roomId=` and returns room metadata, fresh `IceServers`, and `WsRelayEnabled`. |
| `/v1/tunnel/offer` | `POST` | Submits the joiner's gathered `OfferSdp` and returns a `SessionId`. |
| `/v1/tunnel/host-poll` | `POST` | Authenticated by `HostSecret`. Refreshes the room heartbeat (30s TTL), updates player counts, returns queued `Offers` and `RelayRequests`, and periodically refreshes host ICE credentials. |
| `/v1/tunnel/answer` | `POST` | Host submits `AnswerSdp` (or `Error`) for a queued `SessionId`. |
| `/v1/tunnel/session` | `GET` | Joiner polls `?sessionId=` until `State == "answered"` and consumes the answer. |
| `/v1/tunnel/relay-request` | `POST` | Allocates a single-use 256-bit `RelayToken` (20s TTL), queues the host's `RelayUrl` on the room, and returns the joiner's `RelayUrl`. |
| `/v1/tunnel/relay` | `GET` (WS) | Consumes `?token=...&role=host|joiner` and upgrades the request into `TunnelRelayHub` via `open_tunnel_relay`. |
| `/v1/tunnel/rooms/close` | `POST` | Closes the room and tears down any active WebSocket relays for it (`PeerTunnelHost::StopRoom` fires this detached so shutdown never blocks). |
| `/v1/tunnel/visit` | `POST` | Exchanges a single-use federated join voucher (from `/v1/join/mint-voucher` on the joiner's home master) for a 60-second `visitor.` signaling token so friends across federated masters can join without sharing session cookies. |
| `/room/:code` | `GET` | Web landing page (`src/room.lhp`) with `Referrer-Policy: no-referrer` and a `noobwarrior://join?v=3&...` button. |

Public rooms are mirrored into `_G.EMU_SERVERS["room:<RoomId>"]` with `Transport = "tunnel"` and stay marked `Reachable = true` while their room heartbeat is alive, skipping `/emu/v1/auth-info` TCP probing. Private rooms never appear on `/servers`, `/v1/servers`, or presence. Friends-only rooms check local `Friendship` and federated `RemoteFriendship` via `friends.lua` and show up in `friends.PresenceOf`.

# Loopback security boundary
On the host machine, `TunnelBridge` connects to the host's own `ServerEmulator` over `127.0.0.1`. Without extra care, `evhttp_connection_get_peer` would report `127.0.0.1`, letting a remote joiner hit local-only endpoints like `/emu/v1/server-console` (arbitrary Luau execution on the server) or `/emu/v1/rcc-place`.

To prevent that:

1. Before `bufferevent_socket_connect` runs for an inbound `emu-http` stream, `TunnelBridge` binds the socket to `127.0.0.1:0`, reads its ephemeral local port, and calls `ServerEmulator::RegisterTunneledPeerPort(port)`.
2. When the stream closes, `UnregisterTunneledPeerPort(port)` keeps the port marked untrusted for a 2-second grace window in case an `evhttp` request on that socket is already queued.
3. Every local-only check in `ServerEmulator` and its handlers (`ServerConsoleHandler`, `RccPlaceHandler`, `ProcessPingHandler`, `EmuDbGamesHandler`, `VoiceChatHandler`, `AssetHandler`, `NegotiateHandler`, `GameJoinHandler`, `JoinScriptJsonHandler`, `RunningGameServersHandler`, and `ServerEmulator::TryProxyRequest`) calls `ServerEmulator::IsTrustedLoopback(req)`, which returns `false` whenever the peer port is registered as tunneled.

# Joiner address rewriting and voice chat
Once `PeerTunnelClient` connects (via ICE or WebSocket relay), it binds `127.0.0.1:<localTcpPort>` and `127.0.0.1:<localUdpPort>`. The app pushes `127.0.0.1:<localTcpPort>` onto `EmulatorProxy` (`Core::EnterRemoteHost` preserves the active tunnel instead of tearing it down).

When the Roblox client requests a join script:

- `GameJoinHandler` (`/v1/join-game`) and `JoinScriptJsonHandler` (`/Game/Join.ashx`, re-signed with `ScriptSigning::Sign` for 2016 clients) detect `ServerEmulator::GetActiveTunnelUdpPort()` and run `RewriteTunnelAddress`, setting `MachineAddress = "127.0.0.1"`, `ServerPort = localUdpPort`, and `ServerConnections[0]` to `127.0.0.1:<localUdpPort>`. This rewrite runs regardless of whether `emu.auth.enabled` is on or off.
- `Core::QueryGameServers` and `Core::PrepareJoin` also recognize the active tunnel port so connecting to `127.0.0.1:<localTcpPort>` is treated as a remote host rather than localhost.
- On the host side, `VoiceChatHandler::IssueTurnCredentials()` prefers `PeerTunnelHost::GetVoiceCredentials()` when a room is open with master-issued TURN credentials, so voice chat works without opening the host's local UDP `3478` or `49160-49200` ports.

# Shared STUN/TURN, rate limiting, and LAN discovery
- **`StunTurnServer`** (`Core/Include/NoobWarrior/Net/StunTurnServer.h`) wraps `libjuice`'s `juice_server_t` so both `VoiceChatHandler` and the master server plugin (`StunTurnServer` Luau class) share one implementation.
- **External TURN:** `tunnel.lua` supports Cloudflare Realtime TURN (async-refreshed via `NetClient:PostAsync`) and standard RFC 5766 / `coturn` TURN servers (time-limited HMAC-SHA1 credentials via `crypto.HmacSha1Base64`, or static username/password).
- **Master TLS certificates:** `HttpServer::SetTlsCertificatePaths` lets the master server load a PEM certificate chain (`SSL_CTX_use_certificate_chain_file`) and key from `master.ssl.cert` / `master.ssl.key` independently of the emulator's self-signed cert.
- **Rate limiting:** `AppDistribution/priv-plugins/http-base/lua/rate_limit.lua` provides a bounded (8192-bucket) fixed-window limiter shared by account pages and master server endpoints (`/v1/login`, `/v1/create-account`, `/v1/emu-ping`, `/v1/tunnel/*`, `/v1/workshop/start-upload`, `/fed/v1/*`, `/room/*`), returning `429 Too Many Requests` with `Retry-After`.
- **LAN discovery:** `LanDiscovery` (`Core/Source/Net/LanDiscovery.cpp`) listens on UDP port `53649` and broadcasts a 3-second JSON beacon (`noobWarrior-LAN-1`) only when `emu.hosting.connectivity == "direct"` and no tunnel room is open. Entries expire after 10 seconds.

# Registry keys
| Key | Default | Meaning |
| --- | --- | --- |
| `emu.hosting.connectivity` | `"auto"` | `"auto"` (tunnel via master when selected), `"tunnel"`, or `"direct"` (LAN / port-forwarded). |
| `emu.hosting.visibility` | `"friends"` | Default Host Server visibility: `"private"`, `"friends"`, or `"public"`. |
| `master.ssl.cert` | `""` | Path to PEM certificate chain for the master server. Blank falls back to `ssl/cert.pem`. |
| `master.ssl.key` | `""` | Path to PEM private key matching `master.ssl.cert`. |
| `master.tunnel.enabled` | `true` | Enables room codes and ICE signaling on the master server. |
| `master.tunnel.ws_relay_enabled` | `true` | Enables built-in binary WebSocket relay fallback over HTTPS when ICE fails. |
| `master.tunnel.max_ws_relays` | `32` | Maximum concurrent WebSocket-relayed peer connections (capped at 256). |
| `master.tunnel.turn_enabled` | `false` | Runs the built-in `StunTurnServer` STUN/TURN relay on the master server. |
| `master.tunnel.turn_host` | `""` | Public hostname or IP advertised in ICE URIs (defaults to `master.domain`). |
| `master.tunnel.turn_port` | `3478` | UDP listening port for the master STUN/TURN server. |
| `master.tunnel.relay_port_begin` | `49201` | First UDP port allocated for master TURN relays. |
| `master.tunnel.relay_port_end` | `49400` | Last UDP port allocated for master TURN relays. |
| `master.tunnel.max_allocations` | `128` | Maximum concurrent TURN allocations. |
| `master.tunnel.cloudflare_turn_token_id` | `""` | Cloudflare Realtime TURN key ID (paired with `cloudflare_turn_api_token`). |
| `master.tunnel.cloudflare_turn_api_token` | `""` | Cloudflare Realtime TURN API token. |
| `master.tunnel.external_turn_urls` | `{}` | List of external `turn:` / `turns:` server URIs. |
| `master.tunnel.external_turn_secret` | `""` | Shared secret for RFC 5766 / `coturn` HMAC-SHA1 credentials. |
| `master.tunnel.external_turn_username` | `""` | Static username for external TURN servers without HMAC secrets. |
| `master.tunnel.external_turn_password` | `""` | Static password for external TURN servers without HMAC secrets. |
| `master.tunnel.external_stun_urls` | Google + Cloudflare STUN | Fallback public STUN servers used for direct P2P hole punching. |
| `master.tunnel.max_rooms_per_user` | `4` | Concurrent rooms allowed per account or anonymous IP. |
| `master.tunnel.max_pending_offers_per_room` | `16` | Maximum unanswered signaling offers queued per room. |
