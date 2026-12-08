# Headless game servers
A game server run by Studio (Local RCC) or RCCService normally shows the engine's own window. With `emu.servers.headless` on, which is the default, noobWarrior hides that window and opens a server status window in its place. The status window shows the server's details, players and output, and has a command bar that runs Luau on the server. Turning the key off, or unticking **Show a status window instead of the engine** under Settings > Server Emulator, brings back the old behavior.

`EngineStartParameters::Headless` can override the key for one launch. Players, Studio editors and Android runtimes are never headless.

# How a launch goes
`Core::LaunchEngine()` decides whether a launch is headless, then:

1. For Studio, asks every plugin for its server content with `Headless` set (see below), so the overlay plugin adds its console bridge script. It also sets `LoadStringEnabled` on `ServerScriptService` in the prepared place, because the bridge runs commands with `loadstring`.
2. For RCCService, which gets no plugin content and ignores the `script` in `gameserver.json`, prepares a copy of the place with only the bridge script added, using the same code as Studio's server place. The copy is kept at `<userdata>/cache/rcc-server-places/<place id>.rbxl`, and `gameserver.json`'s `PlaceFetchUrl` points at `/emu/v1/rcc-place?placeId=<id>`, a loopback-only endpoint that serves it.
3. Passes `--headless` to the injector, which sets `NOOBHOOK_HEADLESS=1` for the hook. RCCService is also started with `CREATE_NO_WINDOW`, so it keeps its console without one ever showing.
4. Once the injector has started, opens a session in `ServerEmulator::GetServerConsole()` keyed by place id.

The Qt app checks for new sessions twice a second and opens a `ServerStatusWindow` for each one. Servers started on demand by a joining player get a window too.

# The console bridge
The bridge is `overlay/server-console/ServerScriptService/NoobWarriorServerConsole.server.lua`. The overlay manifest's second `datamodel` entry only picks it when the predicate's `data.Headless` is true. It has to run on every supported engine, 0.463 included, so it avoids the `task` library and type annotations.

Every half second it posts to `/emu/v1/server-console`:

| Field | Meaning |
| --- | --- |
| `PlaceId` | Which session this belongs to. |
| `Logs` | Output since the last post, from `LogService.MessageOut` plus `GetLogHistory()` on the first one. Each has `Type` (`Output`, `Info`, `Warning` or `Error`), `Message` and `Time`. |
| `Players` | Everyone in the server, as `UserId` and `Name`. |
| `MaxPlayers` | `Players.MaxPlayers`. |

The reply is `{ "Commands": [...] }`, the commands typed into the window since the last post. Each one runs in its own thread, and a compile or runtime error comes back as an `Error` line. If a post fails, the output is kept for the next one, up to 2000 lines.

The hook resolves `noobwarrior.org` to `203.0.113.80` (TEST-NET-3, never routed) and every other emulated host to `127.0.0.1`. RCCService 0.463's HttpService looked the name up and then never connected while it shared Roblox's address, but connects to `203.0.113.80`, and the hook redirects that connection to the emulator like any other on port 80 or 443. If the bridge can't post, it `warn`s the reason once per distinct error.

`ServerConsoleHandler` only answers requests from loopback, since its reply carries what the host types. It also passes the player list to `ReportGameServerPlayers`, so RCCService servers count their players the same way Studio ones do through the overlay's own report.

# What the hook does
With `NOOBHOOK_HEADLESS` set, the hook:

- Hooks `CreateWindowExW`/`A`, `ShowWindow`, `ShowWindowAsync` and `SetWindowPos`, so no top-level window is ever shown. Dialog boxes (`#32770`, which `MessageBox` uses) are left alone, so a fatal error can't leave a hidden process waiting for a click.
- Silences audio. It makes a throwaway `IAudioRenderClient` to find `ReleaseBuffer` in `audioses.dll`'s vtable and hooks it, so every buffer is released with `AUDCLNT_BUFFERFLAGS_SILENT`. Muting the audio session would be simpler, but Windows remembers a session's volume by executable path, and the user's own Studio would start muted.

Studio 0.749 can also start without a graphics device through `FFlagDebugGraphicsPreferNoGraphics`. That flag goes in through the per-process flags below. Studio 0.574 has no such flag, so it is hidden but still renders.

# Per-process fast flags
Some flags should reach one Studio process only. The emulator can't tell the user's Studio editor and a Studio game server apart when they fetch `/v2/settings/application/PCStudioApp`, so served flags reach the editor too, and every server would get the same RbxTransport port. Studio may also cache what it is served. These flags therefore never go through the emulator.

Instead, `LaunchEngine()` writes a JSON object of flags to `<userdata>/cache/engine-flags/studio-server-<port>.json` and passes it as `--flagsfile`. The injector puts the path in `NOOBHOOK_FLAGS_FILE`. When Studio opens `ClientSettings/ClientAppSettings.json`, the hook's `NtCreateFile`/`NtOpenFile` hooks hand it a temporary copy with these flags added at the end. The file on disk is never changed. Core creates an empty `ClientAppSettings.json` first if the Studio has none, because Studio may not try to open one that doesn't exist.

The file currently carries:

| Flags | When |
| --- | --- |
| `FFlagUseRbxTransportServer`, `DFFlagRbxTransportListenerWtEnabled`, `DFFlagDebugRbxTransportUseTestKey`, `DFFlagRbxTransportAllowTokenlessConnection`, the `DFFlagDebugRbxTransportUseCert` set with the emulator's WebTransport certificate, and `FIntRbxTransportServerPort` | Any Studio 0.700 or later hosting a server. The port is the server's port plus `ServerEmulator::kRbxTransportPortOffset`, which is what `GameJoinHandler` gives browser clients. |
| `FFlagDebugGraphicsPreferNoGraphics` | Headless launches. |

A flag belongs here when only a hosting Studio needs it, or when it has to differ between servers. Flags the editor's Play Solo also needs, like the video ones, stay with the emulator, since Play Solo runs its server inside the editor.

# Stopping
**Stop Server**, and closing the window, don't end the process straight away, because players would only see a lost connection. The window queues a command that kicks everyone with "This server has shut down.", waits until the bridge reports nobody left, gives the message half a second to arrive, then ends the process. It gives up waiting after 5 seconds. With nobody in the server, or before the bridge has connected, it ends the process at once.

`ServerEmulator::StopGameServer(pid)` ends the process. On Windows it only does so when the process start time still matches the one recorded at Hello, so a reused PID is never touched. Under Wine the pid is Wine's own rather than the host's, so `Core::EndWineProcess()` runs `wine taskkill /F /PID` in the same prefix, on a background thread.

# Quitting the app
`Core::GetRunningChildProcesses()` lists what noobWarrior started that still runs: every engine that pinged the emulator from this machine, plus the Android runtimes it launched, which load no hook and are tracked by process handle instead. `Core::EndChildProcess()` ends one.

The Qt app uses them like this:

- **Quit** from the tray icon, and on macOS the Dock or Cmd+Q, lists those processes and offers **End Them and Quit**, **Quit Anyway** or **Cancel**. Headless servers are stopped either way, since nothing else could reach them.
- Closing the last window while any are running keeps the app in the notification area and says so in a notification. It quits by itself once they have all closed and no window is open.
- On a desktop without a notification area, which happens on some Linux desktops, closing the last window asks the same question with **Keep Running** in place of Cancel, and keeps the launcher minimized in the taskbar.
