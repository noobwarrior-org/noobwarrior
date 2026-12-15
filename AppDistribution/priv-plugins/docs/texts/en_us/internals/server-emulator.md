# Server emulator
The server emulator answers the web requests a Roblox engine makes, in place of Roblox's own servers. The hook sends every request on ports 80 and 443 to it (see [Engines](/internals/engines)). It lives in `Core/Source/HttpServer/`.

# HttpServer
`HttpServer` (`HttpServer/Base/`) wraps libevent's `evhttp`. One object can serve plain HTTP and HTTPS at once, on separate ports. HTTPS uses `<userdata>/ssl/cert.pem` and `key.pem`, which the core creates on first run, and the TLS setup only offers HTTP/1.1 because `evhttp` can't speak HTTP/2.

Every server in the program shares one libevent event base owned by `Core`. Nothing happens unless the host program keeps calling `Core::ProcessEvents()`: the desktop app does it from a `QTimer`, and the command-line app from its console loop.

## Threads
Handlers run on the thread that calls `ProcessEvents`, which also owns the SQLite connections and the Luau state. A handler that has to wait on the network hands that wait to a worker thread, and the worker hands its result back with `Core::RunOnEventLoop()` so the reply is sent from the right thread. Workers should do the network call and nothing else.

Blocking the event loop stalls every server in the process. It can also deadlock: if a handler waits on a request to a master server hosted by the same program, that master can't answer until the handler returns.

## Routing
`SetRequestHandler(nullptr, ...)` sets the root handler, which libevent calls for every request. `RootHandler` strips the query string, collapses repeated slashes and compares the path against each registered handler in registration order:

- A pattern without `:` must match the path exactly, including case.
- A pattern with `:name` segments matches paths with the same number of segments. Each `:name` segment captures a non-empty value, which the handler reads with `GetRouteParam("name")`.

The first match handles the request. When nothing matches, `RootHandler` builds the request table that Luau plugins see and fires `OnRequest`. If no listener replies, the server sends an empty `200 OK`.

Because matching is exact, legacy paths need every spelling the engine uses. `/Asset`, `/asset` and `/asset/` are three separate registrations, and so are both casings of `.ashx` paths.

# ServerEmulator
`ServerEmulator` (`HttpServer/Emulator/`) is the `HttpServer` that plays Roblox. Each endpoint is a `Handler` subclass with one method, `OnRequest(evhttp_request*, void*)`. Handlers are members of `ServerEmulator`, held by value, and `ServerEmulator::SetupHandlers()` binds them to paths. There are about 160 bindings.

Paths under `/emu/` are noobWarrior's own and not part of Roblox's API, such as `/emu/v1/process-ping` and `/emu/v1/running-game-servers`.

## Adding an endpoint
1. Create `MyThingHandler.h` and `.cpp` under `HttpServer/Emulator/`, with a class that inherits `Handler` and overrides `OnRequest`.
2. In `ServerEmulator.h`, include the header and add a `MyThingHandler mMyThingHandler;` member.
3. In `SetupHandlers()`, add `SetRequestHandler("/v1/my-thing", &mMyThingHandler);`, plus any other spelling the engine uses.
4. Add the `.cpp` to `Core/CMakeLists.txt`. Sources are listed by name, not found by globbing.

## What belongs in C++
Anything an engine calls has to be a native handler: login, asset delivery, game join, avatar fetch and so on. Those must keep working with no plugins loaded. Pages meant for people, such as the website, forums and control panel, belong in the `emu-frontend` Luau plugin, which receives them through `OnRequest`.

## Assets from Roblox
`AssetHandler` serves assets from the mounted databases. One it doesn't have is fetched from assetdelivery.roblox.com by a pool of 8 worker threads, and the request stays open until the fetch finishes.

An engine that waits too long asks again. If each retry queued a fetch of its own, the queue would fill with copies of the same few assets, every wait would grow, and the engine would retry even more. A request for something already being fetched (same URL, `Accept` header and cookie) waits for that fetch, and a successful result is kept in memory for 5 minutes, up to 64 MB, to answer the retries that follow. Both live on the event-loop thread. Assets fetched with Asset Grab Mode on are also saved to the chosen database, which makes later requests local.

# Joining other servers
When a player joins a server hosted by someone else, their engine still talks to their own emulator, because the hook sends everything there. The local emulator forwards what it can't answer to the host.

That is the job of `EmulatorProxy`, a stack of remote emulators called layers. `Core::LaunchEngine()` pushes a layer for the host being joined. Handlers that may need the host call `ServerEmulator::TryProxyRequest()`:

- With no layers, it returns `false` and the handler answers locally.
- Otherwise it takes over the request and forwards it to the top layer from a worker thread. The first layer to answer with a 2xx status wins. A layer that answers 404 or can't be reached is skipped in favor of the next one down, and the handler's local fallback runs if every layer misses.
- A response transform can change the winning body before it is sent, for example to put the local player's identity into a join script fetched from the host.

Only `Accept` and `Content-Type` are forwarded, plus the joiner's `.ROBLOSECURITY` cookie for that host when the layer has one. Each emulator has a random instance id for the run, and a request whose proxy chain already includes this emulator is answered locally to stop routing loops.

## Avatars across servers
A joining player's appearance lives on their own machine or their home master server, not on the host. Two mechanisms carry it over:

- Before launching, the joiner posts their appearance to the host's `/emu/v1/avatar-override`. The host keeps it by user id, and `AvatarFetchHandler` serves it when the host's game server asks for that user.
- For federated players, the host records where their home master keeps their avatar. `GetFederatedAvatar()` fetches and caches it. It blocks, so code on the event loop calls `PeekFederatedAvatar()` first and passes a miss to a worker thread. Assets the player wears are fetched from the home master on demand and cached in the scratch database.

The block comments in `ServerEmulator.h` cover the details, and are worth reading before changing any of this.

# Tracking engines
The hook in each engine posts Hello, a heartbeat every 5 seconds and Goodbye to `/emu/v1/process-ping`, handled by `ProcessPingHandler`. The emulator keeps a `RunningInstance` per process id. A process can die without saying Goodbye, so `SweepStaleInstances()` drops any process not heard from in 30 seconds (`kStaleInstanceThresholdSecs`).

# Announcing to a master server
With `emu.master.announce` on, a background thread talks to the master at `emu.auth.master` every 10 seconds. While at least one game server is running it posts to `/v1/emu-ping`, which puts those servers in the master's server list, and it says Goodbye once none are left. If `emu.public_url` is set, `ServerEmulator::ParsePublicEndpoint()` extracts its host and port and sends them as `PublicHost` and `PublicPort` in both `/v1/emu-ping` and `/v1/emu-games`, so emulators behind a reverse proxy or tunnel advertise their public URL instead of their observed IP and `emu.https_port`.

The same thread publishes every mounted game to `/v1/emu-games` once a minute, whether or not a server is running. Universe IDs in `emu.master.unlisted_games` are left out. Each entry has the universe and root place IDs, the name, the creator, the player count and the SHA-256 of the game's icon. When a running server's player count changes, the thread publishes on its next pass instead of waiting out the minute. The master replies with the hashes it doesn't have, and the emulator uploads only those to `/v1/emu-game-icon`. Icons are pushed because the master can't safely connect back to an emulator: that fails behind NAT and on the emulator's self-signed certificate, and it deadlocks when the master runs in the same program.

The master forgets an emulator's games three minutes after its last publish and drops icons that no listed game uses. It serves its own directory at `/fed/v1/games`, and `/v1/games` adds every peer's, each tagged with `PeerDomain`. `/fed/v1/game-icon?hash=` returns an icon. With `&domain=` it fetches a missing one from that peer, but only if that peer's directory lists the hash.

## Games from a primary server
Set `emu.primary_server` to a server's URL and the app shows that server's games next to your own. The primary can be a master or another emulator. Every 30 seconds the announcer thread asks the primary for `/emu/v1/auth-info`. An emulator answers it and a master doesn't, so that tells the two apart. From a master it then fetches the game directory at `/v1/games` and icons from `/fed/v1/game-icon`. From an emulator it fetches `/emu/v1/directory` and `/emu/v1/directory-icon`, which list that emulator's own games in the same shape (minus `emu.master.unlisted_games`). An emulator leaves `EmulatorIp` blank, so the caller fills in the host it reached it at, and `auth-info` gives the HTTPS port that joins and sign-ins use. Games and icons are kept in memory. From a master, games this emulator published itself are skipped. An emulator primary that turns out to be this same emulator (its `instanceId` matches ours) lists nothing. The home feed gets one row per remote emulator, and the games, place details, place-to-universe and icon endpoints answer for remote games from that cache.

Universe and place IDs from different emulators collide, so each remote game gets IDs of its own: `kRemoteIdBase` (2^52) plus a hash of where the game lives and its original ID. They stay the same across restarts and below 2^53, so the app can hold them as Luau numbers. `ServerEmulator::IsRemoteId()` tells them apart from local IDs.

The app's search, `/search-api/omni-search`, covers the same games as the home feed: ours and the primary server's. The app only shows its search bar when the guac app policy has `SearchBar` on, and it sends the query as `SearchQuery`. The app puts braces in some URLs, which `evhttp_parse_query` rejects, so handlers read parameters with `Handler::ParseQuery()`, which parses only the query string.

The game details page is laid out by the server in protobuf when `FFlagLuaAppSduiEdpEnabled2` is on. The emulator serves that flag off, so the app builds the older page from `/v1/games`, `/v1/games/votes` and a few small endpoints instead.

## Joining a game from the primary server
Only this emulator knows what a remote place ID means, so `GameJoinHandler::HandleRemoteJoin()` translates it. The first `join-game` poll for a remote place answers status 0 and starts a worker thread that reads the host's `/emu/v1/auth-info`. The thread picks a session the way the desktop join does:

- none, if the host has auth off;
- a voucher from our master, if the host trusts a master;
- a cached login for the host;
- otherwise a guest, if the host allows guests.

The client keeps polling. Once the session is ready, `Core::EnterRemoteHost()` replaces the proxy layers with the host and sends it our avatar, and each poll is forwarded with `placeId` rewritten to the host's own ID. Joining a local game afterwards clears the layers again.

## Your name with a primary server
When nobody is signed in to this emulator, the player is the offline identity in `user.*`. With a primary set, `AuthUtil::LocalPlayer()` swaps in the name and display name of your account there:

- a master primary: the Master keychain account for that URL, without the `@domain`;
- an emulator primary with its own accounts: the account behind your saved login to it (Emu keychain, keyed by host and HTTPS port), which each refresh checks against its `/emu/v1/session-check`;
- an emulator primary that trusts a master: your Master keychain account on that master, since that's who you join as.

An emulator primary with auth off has no accounts, so you stay the offline player. The app, Studio's login, profiles and the local join script all take the name from `LocalPlayer()`, as does the creator name on your games. The user ID stays the local one, because the avatar and game ownership are keyed on it. With auth on, a signed-in account still wins.

`Core::LoginToPrimary()` signs in to whichever kind the primary is, and the Primary server box in Settings > Accounts calls it. A sign-in asks the announcer for an early refresh, so the new name shows up within seconds.

## Friends with a primary server
With a primary set, the offline player's friends come from wherever their primary account lives, even when that list is empty. The local `UserFriends` table only answers for other user IDs. The same refresh that checks the account fetches the list:

- from a master, `/v1/friends` with the saved session. Friends carry their `OnlineUserId`, the ID game servers see them by;
- from an emulator with its own accounts, its `/v1/users/<id>/friends` for your account's ID there.

The master-server plugin keeps friendships in its own database. `Friendship` (migration v9) is between accounts on that master, and a row is a request until the other side accepts it. `RemoteFriendship` (v10) holds friends on other masters by their `name@domain`, in state `outgoing`, `incoming` or `friends`. Players send, accept, decline and remove requests from the website's home page and profile pages, which post to `/v1/friends/request`, `/accept` and `/remove` with a username or a `name@domain`.

A request, acceptance or removal for someone on another master is a signed action delivered to that master's `/fed/v1/friends`. The signature covers the action, the recipient and the sender's display name. The receiver never calls the sender back while the sender waits, because synchronous federation HTTP blocks the event loop. The reply says what the friendship became, so two people who ask each other at the same time both end up as friends. Every signed action also offers the sender's public key. A receiver with automatic federation on takes it only on first contact with that domain, when the address it would fetch the key from came from the same sender anyway. Fetching it instead would call back a sender that is still waiting. Online IDs are a hash of the exact `name@domain`, so a remote friend is stored as their home master spells them.

Peer feeds, servers, games, forums, catalog listings, peer gossip and remote presence refresh in the background through [NetClient](/api/luau/classes/NetClient)'s async methods and return cached data right away, so an offline peer doesn't stall page loads. Banned peers and loopback URLs pointing back at the same process are skipped, and failing peers back off from 60 seconds up to 5 minutes until they answer again or are re-added.

## Presence
Friends show as offline, online, or in a game. On a master, `friends.PresenceOf()` decides in this order:

- in a game, if their `OnlineUserId` is in the `PlayerIds` of a game some emulator publishes there. An emulator publishes every game's player IDs with its directory, and swaps its offline player's local ID for their account ID on `emu.auth.master`;
- otherwise online, or in the game it names, if their emulator sent `/v1/presence` in the last 90 seconds. The refresh sends one for the signed-in account, naming a game of ours the offline player is in;
- for a friend on another master, otherwise what their home master says. It's asked in the background at `/fed/v1/presence`, signed as the viewer, answers only for accounts that are friends with that viewer, and is cached for 30 seconds;
- otherwise offline.

The friends list from `/v1/friends` carries each friend's presence. The emulator turns a listed game into our own remote IDs for it, hashed from where it lives, so it matches the game's tile in the app and joining a friend goes through the remote join. An emulator primary answers `/v1/presence/users` the same way for its own accounts, from its game servers' player lists and the heartbeats posted to its `/emu/v1/presence`. `/v1/presence/users`, `/v1/users/<id>/friends` and `/friends/online` all report it to the app.

## Avatar from the primary
The refresh also fetches the primary account's avatar: from a master, `/fed/v1/avatar?handle=`; from an emulator, its `/v1.1/avatar-fetch` for your account there. `AvatarFetchHandler` serves it for the offline player, so your character in game wears your primary account's avatar. Your primary also becomes an asset source for the federated asset proxy (`/fed/v1/asset?id=` on a master, `/asset?id=` on an emulator), so the items it wears load.

Headshots for you and your friends come from the primary too (a master's `/fed/v1/headshot`, an emulator's `/emu-thumbnail`), each asked for once. When an account has no stored headshot and `emu.auth.enable_custom_pfp` is off, both endpoints render one on demand off the event loop.

`/user-profile-api/v1/user/profiles/get-profiles` names those friends from the cached list and anyone else from the `User` table of the mounted databases. Before this, every ID but the player's own came back without a name.

# Starting servers on demand
With `emu.servers.on_demand` on, a `join-game` for an installed place with no server starts one if the joiner's rank meets `emu.permissions.remote_start_server`. Guests and players from other masters count as rank 0; a signed-in player keeps their rank even with auth off. The joiner gets status 0 and keeps polling until the new server is ready, and anyone else who joins meanwhile waits on the same launch. A refused joiner gets status 22.

For an RCC server, ready means its Hello ping has arrived. A Studio-hosted server waits longer, until its first player report (see below). Studio sends Hello as soon as the process starts and opens its port a few seconds before the game runs. A player who got in during that gap had no default player scripts, so their camera and controls didn't work until they rejoined. `ProcessPingHandler` marks a server as `StudioHosted` when its engine hash belongs to an installed Studio. If no report arrives within 45 seconds, for example because the `overlay` plugin is off, the server is handed out anyway.

`ServerEmulator::EnsureGameServer()` launches the server, for teleports as well as joins. It keeps one pending launch per place for up to two minutes and picks a free port from 53640 up. It also picks an engine the client can play on: Studio 0.749 for the Android app and Studio 0.574 for desktop `join-game` clients. Preparing the server's place can take more than a minute for a large one. `Core::PrepareServerPlaceAsync()` reads the place on the event-loop thread, builds the prepared copy into the cache on a worker thread, and calls `LaunchEngine` once it is done, so the launch finds a cache hit and the emulator keeps answering meanwhile. The pending launch's two minutes start over when the engine launches. While a place is being prepared, `join-game`'s waiting reply says so in its `message`, the desktop app shows a notification, and a headless server's status window opens straight away with the status "Preparing place". `emu.servers.max_running` caps running and starting servers together, and `emu.servers.start_cooldown` stops one player from starting servers back to back. 0.463 clients use the legacy PlaceLauncher path, which never waits for a server, so they can't start one.

## Player counts and idle servers
Game servers report who is in them from the `overlay` plugin's server script. It posts `{ Event = "Players", PlaceId, Players }` to `/emu/v1/process-ping` when someone joins or leaves, and at least every 30 seconds. HttpService works because every prepared server place has `HttpEnabled` forced on, but it refuses roblox.com URLs, so the script uses `http://noobwarrior.org/`. The hook resolves that name to the emulator like the Roblox domains. `ProcessPingHandler` passes the list to `ServerEmulator::ReportGameServerPlayers()`.

The count appears as `Players` in `/emu/v1/running-game-servers`, in the master announce and the master's server list, in the game directory, and as `playerCount` in the home feed and `playing` in `/v1/games`. Remote games show the count their host published, so it can lag a minute behind. A server that hasn't reported yet has no count, and neither does one on an engine the script can't run on.

Each report also checks whether to stop the server. A server that `join-game` started on demand is ended once it has been empty for `emu.servers.idle_shutdown_secs` (300 by default). Before ending it, the emulator confirms the process start time matches the one that registered, so a reused PID is never hit. Servers started any other way are left alone.

A player whose client crashes only leaves once the server times the connection out. Studio sets that timeout to 0x7fffffff ms at the start of every test session so a breakpoint never drops anyone, and LocalRcc's `PatchDisconnectTimeout()` rewrites it to 30 seconds. Without the patch, a crashed player counted as present indefinitely and the server never went idle.
