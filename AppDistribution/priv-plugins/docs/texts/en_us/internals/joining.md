# Joining from the website
Play and Join buttons on the emulator's website open the desktop app with a `noobwarrior://join` link. The app joins the place, and if no server is running for it, the emulator starts one when the Player asks to join, as long as `emu.servers.on_demand` is on and the player's rank has `remote_start_server`.

# Links
```
noobwarrior://join?v=2&host=play.example.com&port=53640&place=1818&ticket=6d81...
```

| Part | Meaning |
| --- | --- |
| `host` | The emulator. The website uses the host name the page was opened at. |
| `port` | The emulator's HTTPS port, `emu.https_port`, since the app talks to it over HTTPS whatever port the page came from. |
| `place` | The place to join. |
| `ticket` | Optional. A one-time launch ticket that signs the app in as the player. |
| `server` | Optional. The game port of one running server for the place, from a server card's Join button on the game page's Servers tab. The app joins that server, or any server for the place if it has gone. |

Who joins is decided by the ticket or by signing in, so a link holds no name or user id. Older links with a JSON `descriptor` still open, but the app takes only the emulator and the place from them and ignores the player id and name they carry, since anybody could edit those.

## Room links (v3)
```
noobwarrior://join?v=3&master=https%3A%2F%2Fplay.example.org&code=NW-K7P4-M9X2
noobwarrior://join?v=3&master=https%3A%2F%2Fplay.example.org&room=<32-hex-id>
```

Version 3 links join a NAT-traversed room hosted through a master server (`code` for private/shared invites, `room` for public or friends-only rooms). `Application::JoinRoom` connects `PeerTunnelClient` through `master`, binds local loopback TCP/UDP bridges, and then hands off to the normal `ConnectToServer` flow. See [Peer tunnels and NAT traversal](/internals/peer-tunnels).

# Launch tickets
Buttons post to `/play` (`http-base/src/play.lhp`). A server card's Join button also posts `server`, which goes into the link. For a signed-in player on an emulator with `emu.auth.enabled`, it asks for a ticket with `emu:MintLaunchTicket(userId, placeId)`, then sends the browser to the link. Only a POST makes a ticket, and the login cookie is `SameSite=Lax`, so a button on another site can't make one for a visitor. A GET to `/play` shows the button instead.

The app trades the ticket at `POST /emu/v1/launch/redeem` (`LaunchTicketHandler`) for a new login session as that player, made with `AuthUtil::CreateLoginSession`, and joins with it, so the player isn't asked for their password again. Tickets are random, 256 bits, kept in memory, work once and expire after two minutes. An account can have at most five unused ones. Redeeming one checks for a ban first.

Without a ticket, because the player isn't signed in or the emulator doesn't use accounts, the app connects the way it does from the Online window: it asks the emulator's `/emu/v1/auth-info`, then uses a saved login, shows a login prompt, or joins as a guest.

# In the app
`Application::HandleLaunchUrl` reads the link, redeems the ticket if there is one, and calls `Core::PrepareJoin`. That fetches the emulator's running game servers and joins the one running the place. If there isn't one, it launches the installed Player closest to 0.574 for the place, since 0.574 is the era the emulator starts on-demand servers in for desktop players. The Player's join request is what starts the server, and the Player waits on the join screen until it's up.

If no compatible Player is installed for the server's era and the host allows engine downloads (`emu.auto_download_engines`), `Core::PrepareJoin` puts the host's download URL in the launch parameters. `Application::LaunchEngine` downloads it first, showing a `LoadingDialog` you can cancel. See [Engines](/internals/engines#downloading-an-engine-from-a-host).

The app registers itself for `noobwarrior://` links for the current user each time it starts: under `HKEY_CURRENT_USER\Software\Classes\noobwarrior` on Windows, and with a `.desktop` file and `xdg-mime` on Linux. Portable copies don't, and `gui.handle_join_links` turns it off. macOS needs the scheme in the app bundle's `Info.plist`, which isn't set up yet.

Only one app runs per data folder. The first one listens on a local socket named after a hash of the data folder; a later launch, such as the browser opening a link while the app is already running, sends its link there and quits. `allow_multiple_instances` turns this off.

# Playing in a browser
`/play/wasm?placeId=<id>` (`http-base/src/wasm_play.lhp`) runs the WebClient engine, Roblox's 0.749 client built for WebAssembly, in the page. `WasmClientHandler` serves its files from the installed WebClient engine under `/wasm-client/`, patching `WebClient.wasm` on the way.

The client joins through `join-game` like any other, and only a Studio 0.749 server can take it. It connects over WebTransport, QUIC on UDP, to the server's port plus `ServerEmulator::kRbxTransportPortOffset` (1000), and checks the server by a certificate hash it gets with its settings. The Studio server opens that listener because of the flags `LaunchEngine` hands it (see [Per-process fast flags](/internals/headless-servers#per-process-fast-flags)). A host must forward that UDP port as well as the game port, or browser players from outside the network see "Failed to connect to the Game" (error 279) while the server never sees them.

The page keeps the client's files in IndexedDB. Browsers keep no HTTP cache for a site whose certificate was accepted by hand, so `WasmClientHandler` sends an `ETag` built from each file's size and modification time and answers `If-None-Match` with 304, and the page uses its stored copy when it gets one.

While `join-game` answers status 0, the page shows its `message` in a banner above the game, such as a server still preparing a large place.
