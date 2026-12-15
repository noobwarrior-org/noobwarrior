# Master server federation
Master servers talk to each other over HTTP(S) under `/fed/v1/*`. The protocol lives in `AppDistribution/priv-plugins/master-server/lua/federation.lua` and stores its state in `data://master/master.nwdb`, alongside the workshop and social tables.

Every online user has a handle of the form `username@domain`. A master only vouches for accounts on its own `master.domain`, and every outbound action is signed with that master's Ed25519 keypair, persisted in `data://master/federation.priv` and `federation.pub`.

# Signing and replay protection
Signed actions use the `nwfed2` envelope:

```
nwfed2
<actionId>
<timestamp>
<fromIdentity>
<targetDomain>
<body>
```

Binding `actionId`, `timestamp`, `fromIdentity`, and `targetDomain` stops an action signed for one peer from being replayed against another or reused later. Each action kind also prefixes `body` with its own tag (`dm`, `friend`, `thread`, `reply`, `status-reply`, `workshop-comment`, `presence`, `join`), and direct messages include the recipient's username so a signed message cannot be readdressed or replayed at a different endpoint.

Timestamps must be within 60 seconds of the future and within the action's age window:

| Action | Default max age | Registry key |
| --- | --- | --- |
| Join vouchers | 120 seconds | `master.federation.voucher_ttl_secs` |
| Presence queries | 60 seconds | `master.federation.presence_max_age_secs` |
| Messages, friends, forums, statuses, comments | 300 seconds | `master.federation.action_max_age_secs` |

Accepted `ActionId` values are recorded in `ReceivedAction` so duplicates are rejected. `fed.MaintenanceSweep()` clears rows from `ReceivedAction`, `OutboundMessage`, and `OutboundQueue` once they are past their age window plus an hour of grace, and prunes unreachable non-banned peers older than `master.federation.prune_dead_days` (14 days by default).

# Peer keys and rotation
Peers are pinned on first contact (TOFU). When an unknown peer contacts a server with `master.federation.auto` on, the server does not trust a key carried in the request body. It records the peer, fetches `GET /fed/v1/info` from the peer's own domain asynchronously, checks that the response's `Domain` matches, and pins `PublicKey` in the `Peer` table. Until that fetch finishes, endpoints answer HTTP `503` with `Retry-After: 2`.

To rotate a key without asking every peer admin to re-add the server, `master rotate-key` calls `fed.RotateOwnKey()`. It generates a new Ed25519 keypair, signs a `nwfed2-rotate` payload with the old private key, posts it to `/fed/v1/rotate-key` on active peers, and writes the new keypair to disk. Peers verify the signature against the old pinned key and update `Peer.PublicKey`.

# Outbound queue and caches
Because every HTTP server in noobWarrior shares one libevent thread, outbound federation writes are queued in the `OutboundQueue` table and sent asynchronously by `fed.DrainOutbound()`. Each attempt signs with a fresh timestamp. Network failures and `5xx` responses back off exponentially up to 10 attempts; permanent `4xx` rejections (other than `408` and `429`) are dropped immediately so one bad request does not penalize the whole peer.

Read aggregation for feeds, forums, servers, games, catalogs, and workshop listings uses `refreshPeerCache`, which polls peers asynchronously and serves the cached list while a refresh is in flight.

# SSRF guards and gossip limits
`fed.IsUrlAllowed(url, expectedDomain)` checks outbound peer URLs before connecting. It only permits `http` and `https` URLs with no credentials and no extra path, checks that the host matches `expectedDomain` when one is given, and blocks loopback, RFC1918, link-local, CGNAT, multicast, and alternate IP encodings unless `master.federation.allow_private_peers` is turned on for local testing.

Peer discovery over `/fed/v1/peers` is capped by `master.federation.max_peers` (500) and `master.federation.max_gossip_per_peer` (25).

# Moderation and peer policies
Defederation works at two levels:

- Banning a domain (`master.federation.banned` and `Peer.Status = 'banned'`) blocks all traffic to and from that master.
- Per-peer policy flags on `Peer` (`AllowFeed`, `AllowForums`, `AllowWorkshop`, `AllowServers`, `AllowVouchers`, `AllowMessaging`) let an operator silence individual surfaces in the control panel's Federation tab through `/v1/federation/set-policy`.

Individual accounts can also block specific `user@domain` handles through the `UserBlock` table, which filters messages, friend requests, status replies, and workshop comments.

# Server announcements and reachability
Emulators announce running servers to `POST /v1/emu-ping` and publish their game list to `POST /v1/emu-games`. When the master sits behind a reverse proxy, add the proxy's IP to `master.trusted_proxies`; `/v1/emu-ping`, `/v1/emu-games`, `/v1/emu-game-icon`, and `/v1/volunteer/register` walk `X-Forwarded-For` from right to left and use the first address that is not a trusted proxy.

If an emulator has `emu.public_url` set, it includes `PublicHost` and `PublicPort` in its announcements so the master lists and probes that public endpoint instead of the observed IP and local port.

When `master.servers.verify_reachable` is on (the default), the master probes `https://<ip>:<port>/emu/v1/auth-info` asynchronously on first contact (and at most once a minute) after checking the address against `fed.IsUrlAllowed`. Certificate checks are turned off for this probe so self-signed emulator certificates still pass, and if HTTPS fails on a non-80 port it falls back to `http://` (port `80` tries `http://` directly). If the probe answers with a matching `InstanceId`, `Reachable` stays true across heartbeats until the endpoint changes. `Goodbye` only removes a server entry when the caller matches its host account and `InstanceId`.
