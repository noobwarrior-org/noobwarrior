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

Who joins is decided by the ticket or by signing in, so a link holds no name or user id. Older links with a JSON `descriptor` still open, but the app takes only the emulator and the place from them and ignores the player id and name they carry, since anybody could edit those.

# Launch tickets
Buttons post to `/play` (`http-base/src/play.lhp`). For a signed-in player on an emulator with `emu.auth.enabled`, it asks for a ticket with `emu:MintLaunchTicket(userId, placeId)`, then sends the browser to the link. Only a POST makes a ticket, and the login cookie is `SameSite=Lax`, so a button on another site can't make one for a visitor. A GET to `/play` shows the button instead.

The app trades the ticket at `POST /emu/v1/launch/redeem` (`LaunchTicketHandler`) for a new login session as that player, made with `AuthUtil::CreateLoginSession`, and joins with it, so the player isn't asked for their password again. Tickets are random, 256 bits, kept in memory, work once and expire after two minutes. An account can have at most five unused ones. Redeeming one checks for a ban first.

Without a ticket, because the player isn't signed in or the emulator doesn't use accounts, the app connects the way it does from the Online window: it asks the emulator's `/emu/v1/auth-info`, then uses a saved login, shows a login prompt, or joins as a guest.

# In the app
`Application::HandleLaunchUrl` reads the link, redeems the ticket if there is one, and calls `Core::PrepareJoin`. That fetches the emulator's running game servers and joins the one running the place. If there isn't one, it launches the installed Player closest to 0.574 for the place, since 0.574 is the era the emulator starts on-demand servers in for desktop players. The Player's join request is what starts the server, and the Player waits on the join screen until it's up.

The app registers itself for `noobwarrior://` links for the current user each time it starts: under `HKEY_CURRENT_USER\Software\Classes\noobwarrior` on Windows, and with a `.desktop` file and `xdg-mime` on Linux. Portable copies don't, and `gui.handle_join_links` turns it off. macOS needs the scheme in the app bundle's `Info.plist`, which isn't set up yet.

Only one app runs per data folder. The first one listens on a local socket named after a hash of the data folder; a later launch, such as the browser opening a link while the app is already running, sends its link there and quits. `allow_multiple_instances` turns this off.
