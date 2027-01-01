# Engines
noobWarrior calls a copy of Roblox an engine. Each engine is a Player (`RobloxPlayerBeta.exe`), a Studio (`RobloxStudioBeta.exe`) or a game server (`RCCService.exe`), and the code for finding and starting them lives in `Core/Source/Engine.cpp`.

# Finding installed engines
Engines live in `<userdata>/engines/<folder>/`. `Core::GetInstalledEngines()` looks at every folder there, oldest first by modification time, and passes each to `InspectEngineDirectory()`. That function looks for one of the three executable names to decide the engine's side, then reads the rest from the executable itself:

| Field | Where it comes from |
| --- | --- |
| `Side` | Which of the three executable names is in the folder. |
| `Hash` | The folder's name. Users name it after the Roblox version hash, such as `version-7f4fdf0456f844a4`. |
| `Architecture` | The PE header's machine type (`Pe::ReadMachine`). |
| `Version` | The PE version resource (`Pe::ReadProductVersion`), such as `0.574.0.5740446`. |

A folder without a recognized executable is skipped and logged. `InspectEngineDirectory()` is declared in `Engine.h`, so other code can check a folder the same way. It returns `std::nullopt` for a folder it can't read instead of throwing.

# Supported builds
`kSupportedEngines` in `Engine.cpp` lists the builds noobWarrior is tested with, giving each one's side, version and folder name:

| Side | Version | Folder |
| --- | --- | --- |
| Studio | `0.749.0.7491426` | `version-7f4fdf0456f844a4` |
| Client | `0.574.0.5740446` | `version-08c4cfa3d43c47ef` |
| Studio | `0.574.0.5740446` | `version-c2e4d104afaf449c` |
| Client | `0.463.0.417004` | `version-5a54208fe8e24e87` |
| Studio | `0.463.0.417004` | `version-ef266da340bc4058` |
| Server | `0.463.0.417004` | `version-07b64feec0bd47c1` |

`FindSupportedEngine()` returns the entry whose side and version match an engine, or `nullptr`. The folder name plays no part in the check, so a supported build in a folder with another name still counts as supported. Nothing refuses to launch an unsupported build; the settings page only warns about it. Keep this table in step with the README when support for a version is added or dropped.

# Importing and removing
`Core::ImportEngine()` copies a Roblox folder into `<userdata>/engines/`. It accepts the folder or any file inside it, and stops with an error message when:

- the path is not a folder and not a file in one,
- `InspectEngineDirectory()` finds no engine there,
- the folder is already inside `engines/`, or
- an installed engine already has the same side, version and architecture.

It then picks the folder name. A supported build gets the name from `kSupportedEngines`. This matters because a request that carries a hash only considers folders with exactly that name (see below), and the launcher asks for supported builds by hash. An unsupported build keeps its source folder's name when that starts with `version-`; otherwise it is named after its side and version, such as `studio-0.600.0.123`. A `-2`, `-3` and so on is appended if the name is taken.

Files are copied into `<userdata>/.engine-import/<name>/` and the finished folder is renamed into `engines/`. `GetInstalledEngines()` therefore never sees a partial copy. If a copy fails, the staging folder is deleted. The optional `progress` callback gets the fraction of bytes copied so far, from 0 to 1, after each file.

`ImportEngine()` blocks and only touches the file system and the log, so it can run on a background thread. The settings page does exactly that and hands the result back to the UI thread.

`Core::UninstallEngine()` deletes `engines/<Hash>/`. It refuses an empty hash, `.`, `..`, and any hash containing `/`, `\` or `:`, so a bad `Engine` can't delete anything outside `engines/`. Windows won't delete an executable that is running, so removal fails while Roblox is open from that folder.

# The settings page
Settings > Roblox Installations (`QtGui/Settings/InstallationPage.cpp`) is the UI for all of the above. It lists `GetInstalledEngines()` each time the page is opened, marks entries without a `FindSupportedEngine()` match as Unsupported, and accepts dropped folders or executables anywhere on the page. A dropped path is inspected on the UI thread first, so the unsupported warning appears before anything is copied. Imports run one at a time from a queue.

# Downloading an engine from a host
When `emu.auto_download_engines` is on (the default), a server emulator lets players joining its game servers download any matching engine it has installed. `/emu/v1/running-game-servers` and `/emu/v1/place-engine` list what the host can share in `EngineDownloads`, and `/emu/v1/engine-download?version=<version>&os=<windows|android>[&arch=<x86_64|arm64>]` serves the build as a zip cached under `<userdata>/cache/engine-downloads/`. `EngineDownloadHandler` builds the archive on a worker thread and rebuilds it if the engine folder changes. Only Clients are served right now; asking for Studio or Server returns 403.

`PickDownloadableEngine()` only picks the same version or a compatible era, so it won't send an engine that can't join the server. Older eras stay Windows-only. For modern servers (0.749), the host can also share its Android client (`2.748`) by architecture, since Windows, x86-64 Linux and Apple silicon Macs run it through the Android runtime.

If the app is joining a server and doesn't have a compatible client for that era, `Application::LaunchEngine` opens a `LoadingDialog` with a Cancel button and calls `Core::DownloadAndInstallEngine()`. The zip is unpacked under `.engine-import/`, checked to make sure it matches the expected build, and moved straight into `engines/`. Turning `emu.auto_download_engines` off makes the endpoint answer 403 and stops the host advertising engines.

For supported builds, the downloaded copy is also checked against a compiled-in SHA-256 digest of its executable code. `ComputeEngineCodeDigest()` hashes every executable, script, loader/redirection, and critical config file in sorted order (exe, dll, so, wasm, js, lua, Roblox plugins, `AppSettings.xml`, `qt.conf`, `.manifest`, `.html`, and similar), while ignoring normal content files and `ssl/cacert.pem`, so clients from different archives still pass when their data files differ. Host-supplied `ClientAppSettings.json` overrides are stripped from verified downloads so a host cannot inject fast flags. The trusted digest for each side, OS, architecture and version lives in `kSupportedEngineCodeDigests` in `Engine.cpp`. If the executable code does not match, the download is deleted and the client is not installed.

Unsupported builds have no trusted digest, so the app asks for confirmation before downloading one and names the host it is taking it from (or notes when it is over a tunnel). The default answer is No. `Core::DownloadAndInstallEngine()` refuses any build that has no trusted digest unless the caller explicitly sets `allowUnverified`, which the GUI only enables after the user confirms that prompt — so a host cannot bypass verification by substituting an unsupported build when a supported one was requested.

## Updating an executable code digest
`EngineDigestTool/` builds `noobwarrior-engine-digest`, which computes the same digest as `ComputeEngineCodeDigest()`:

```bash
cmake --build build --target NoobWarrior.EngineDigestTool
```

Run it on a clean engine folder. You can pass several folders in one call:

```bash
./build/EngineDigestTool/noobwarrior-engine-digest \
    ~/.local/share/noobWarrior/engines/version-08c4cfa3d43c47ef
```

For each folder it prints the detected side, OS, architecture and version, the code digest, and a `kSupportedEngineCodeDigests` entry ready to paste into `Core/Source/Engine.cpp`. When the build already has a trusted digest, it also says whether the new one matches.

Use an unmodified local installation for this, not a copy downloaded from a host. Each architecture needs its own entry, so Android has separate digests for x86_64 and arm64.

# Picking an engine
Callers describe the engine they want with an `Engine` struct, and `PickBestMatch()` chooses among the installed ones. If the request has a hash, only engines in a folder with that name are considered. Among engines on the same side, it takes the first match it finds in this order:

1. An exact version match.
2. The closest era. The era is the second number of the version, so `0.574.0.5740446` is era 574. `ParseEraVersion()` extracts it.
3. Any engine on the same side.

Because of step 3, asking for a version that isn't installed can start a different one. `ResolveInstalledEngine()` exposes the same matcher so callers can find out which build they will get.

# Launching
`Core::LaunchEngine()` takes `EngineStartParameters` and does the preparation each case needs before handing off to the injector:

| Case | Preparation |
| --- | --- |
| Joining someone else's server | Pushes a proxy layer onto the server emulator, so requests the local emulator can't answer go to the host. Posts the local user's avatar to the host's `/emu/v1/avatar-override` on a background thread, so the host's game server builds the player with their own look. |
| Game server (RCCService) | Writes `gameserver.json` into the engine folder with the place id, universe id and port, plus fixed values RCCService expects. RCCService reads it at startup through `-localtest`. A headless one also gets a prepared copy of its place; see [Headless game servers](/internals/headless-servers). |
| Studio hosting a team test | Builds `server.rbxl` from the place and every plugin's content. See [Studio server places](/internals/roblox-files#studio-server-places). Writes the fast flags only that process should get to a file passed as `--flagsfile`. See [Per-process fast flags](/internals/headless-servers#per-process-fast-flags). |
| Any Studio | Records the Studio version and hash on the emulator, which answers Studio's version checks with them. |
| Game server, with `emu.servers.headless` on | Hides the engine and opens a server status window. See [Headless game servers](/internals/headless-servers). |
| Player, with `emu.auth.enabled` on | A client launched from the desktop app has no login cookie, so this mints a one-time join ticket for the logged-in account, or encodes a guest ticket when nobody is logged in. The ticket goes to the injector as `--authticket`. |

`LaunchProcessThroughInjector()` then starts `noobhook_x86_injector.exe` or `noobhook_x86-64_injector.exe` from the install folder, picked by the engine's architecture. A 64-bit process can't inject into a 32-bit one, which is why there are two.

On Linux and macOS the injector and Roblox run under Wine. `GetWinePath()` converts the executable's path to the form Wine expects, and the `wine.*` registry keys control the Wine install.

## Injector arguments
| Argument | Meaning |
| --- | --- |
| `--file` | The engine executable. |
| `--ip`, `--port`, `--placeid` | Where to join, when joining a game. |
| `--side` | `client`, `server` or `studio`. |
| `--emuhttp`, `--emuhttps` | The emulator's ports, from `emu.http_port` and `emu.https_port`. |
| `--authticket` | The join ticket. The injector uses `1` when it is missing. |
| `--scheme` | Which command line the engine expects. See below. |
| `--headless` | Start a game server hidden. See [Headless game servers](/internals/headless-servers). |
| `--flagsfile` | A JSON file of fast flags for this process alone. |

The scheme exists because each era launches differently. It is picked from the era of the executable that will run, which may differ from the one requested:

| Scheme | Used for | Command line |
| --- | --- | --- |
| `old` | Era 463 | `-a <Negotiate.ashx> -j <PlaceLauncher.ashx> -t <ticket>` |
| `new` | Era 574 and later | `--play` with a `roblox://` deep link |

RCCService always gets `-localtest gameserver.json`, and Studio hosting a team test gets `-task StartServer`.

## Certificates
Era 574 and later Players and Studios read `ssl/cacert.pem` beside their executable. Before launching one, `MergeEmulatorCertIntoEngineCaBundle()` backs up the original bundle once and writes a merged bundle that also trusts the emulator's certificate (`<userdata>/ssl/cert.pem`). Running it again produces the same file.

The hook has an older mechanism too: when `NOOBHOOK_EMU_CERT` is set, it redirects the engine's attempts to open `cacert.pem` to a merged temporary copy. The core doesn't pass `--emucert` to the injector at the moment, so this only runs when the injector is started by hand.

# The injector
`Injector/Injector.cpp` is a small Windows program. It:

1. Builds the engine's command line from the scheme.
2. Sets environment variables the hook reads: `NOOBHOOK_HTTP_PORT`, `NOOBHOOK_HTTPS_PORT`, `NOOBHOOK_SIDE`, `NOOBHOOK_PORT`, `NOOBHOOK_PLACEID`, `NOOBHOOK_EMU_CERT` when it was given `--emucert`, `NOOBHOOK_HEADLESS` for `--headless` and `NOOBHOOK_FLAGS_FILE` for `--flagsfile`.
3. Starts the engine suspended with `CreateProcessW`, so the environment is inherited.
4. Loads the hook DLL into it with `CreateRemoteThread` calling `LoadLibraryW`.
5. Resumes the engine.

The injector writes its log to `<userdata>/logs/hook/noobhook_injector.log` when `NOOBHOOK_INJECTOR_LOG_PATH` is set by `Core` (or `noobhook_injector.log` next to itself when started by hand). Likewise, `noobhook` and `LocalRcc` write per-launch logs under `<userdata>/logs/hook/` via `NOOBHOOK_LOG_PATH` and `NOOBHOOK_LOCALRCC_LOG_PATH`.

# The hook
`Hook/Hook.cpp` builds `noobhook.dll`, which runs inside the engine. It is Windows only and builds only with MSVC: under any other compiler, `Hook/CMakeLists.txt` returns without defining the target. Packaging renames the build outputs to the arch-suffixed names the injector looks for.

## Redirecting traffic
The hook uses MinHook to replace networking functions, including `connect`, `WSAConnect`, `getaddrinfo`, `InternetConnectW`, `WinHttpConnect` and `WinHttpSendRequest`. Connections to Roblox's hosts on port 80 or 443 are sent to `127.0.0.1` on the emulator's HTTP or HTTPS port.

## Patches
`Hook/Patch/` holds patches that find code in the engine by byte pattern and change it. They turn off checks that would stop the engine talking to an emulator, such as TLS verification, signature checks and a trust check, and guard against a few crashes. Patterns differ between versions, so a patch that finds nothing logs it and does nothing.

Two rules have caused hard-to-find bugs:

- `MH_Initialize()` must run before any `MH_CreateHook()`. A hook created earlier silently fails.
- In patterns for Hooking.Patterns, a wildcard byte is a single `?`. Writing `??` counts as two wildcards and shifts the rest of the pattern.

Byte patches must run in `DllMain`, while the engine is still suspended. If they run later from the hook's own thread, Studio has already fetched its settings over TLS and failed.

## Reporting in
The hook tells the emulator about its process by posting to `/emu/v1/process-ping` (see `Hook/Ping.cpp`). It sends Hello when it loads, a heartbeat every 5 seconds, and Goodbye from hooked `ExitProcess` and `RtlExitUserProcess`. The emulator drops processes it hasn't heard from in 30 seconds. This is what `ServerEmulator:GetRunningInstances()` reports.

## Studio team tests
When the hook finds it is inside Studio, it loads `noobhook_x86-64_localrcc.dll` from its own folder, which lets Studio's team test start a local game server. That DLL is a loader (`Hook/LocalRcc/LocalRccLoader.cpp`). It identifies the Studio build from its PE header's timestamp and image size, then loads `noobhook_x86-64_localrcc_0574.dll` or `noobhook_x86-64_localrcc_0749.dll`. Each of those is a separate build of `NoobWarrior.LocalRcc`, chosen with the `NOOBWARRIOR_LOCALRCC_LUAU_VERSION` CMake option (`0.574` or `0.749`, default `0.749`). LocalRcc exists only for x64. The 0.749 copy also answers voice chat for Team Test; see [Voice chat](/internals/voice-chat).
