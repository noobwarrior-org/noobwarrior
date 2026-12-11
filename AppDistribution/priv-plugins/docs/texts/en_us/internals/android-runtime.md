# Android runtime
The Android runtime runs the Android Roblox client on x86-64 Linux, Windows and Apple silicon Macs without an emulator. It loads the client's `libroblox.so` straight into the host process, supplies the Linux, Android and Java pieces the library expects, and draws into an SDL3 window. The code lives in `AndroidRuntime/` and builds to `noobwarrior-android.exe` on Windows and `noobwarrior-android` on Linux and macOS. It builds with Clang targeting x86-64 Linux or 64-bit Windows, which run the x86_64 library, or arm64 macOS, which runs the arm64-v8a library.

The only tested build is `2.748.1527` (x86_64 build id `00ce2627…`, arm64 build id `c9b85f90…`). Most of the runtime works through stable interfaces (exported JNI functions, NDK and libc calls), but a handful of patches find engine code by byte pattern. Those are listed under [Patches](#patches) and are the first thing to check on a new build.

# How it is launched
Importing an Android engine in Settings > Roblox Installations takes an APK, checks that it has a `libroblox.so` for the host (x86_64 on Windows and Linux, arm64-v8a on a Mac), and unpacks it into `<userdata>/engines/android-<version>/`. The library sits at the top of that folder and the rest of the APK goes under `root/`, which becomes the fake Android file system.

`Core::LaunchAndroidEngine()` in `Engine.cpp` starts the runtime with the library and root as arguments and passes everything else through the environment:

| Variable | Purpose |
| --- | --- |
| `NW_EMU_HOST_SUFFIXES` | Host names to send to the emulator (`roblox.com,rbxcdn.com`). |
| `NW_EMU_HTTP_PORT`, `NW_EMU_HTTPS_PORT` | The emulator's ports. |
| `NW_EXTRA_CA` | The emulator certificate, appended to the APK's CA bundle. |
| `NW_USERNAME` | The local user's name. |
| `NW_PLACE_ID` | Place to join once the app is up. |
| `NW_SESSION_TOKEN` | The launcher's session token, when it has one. Sent as the `.ROBLOSECURITY` cookie. |
| `NW_GLES` | Set when `android.gles` is on, to use OpenGL ES through ANGLE instead of Vulkan. |

On Windows the process is created with `DETACHED_PROCESS`, so it has no console. [Logging](#logging) explains why that is required. On Linux and macOS it is started with `posix_spawn` in its own session, with its standard streams on `/dev/null`.

## Linux
Build the `NoobWarrior.QtGui` target to put `noobwarrior-android` beside the launcher. CMake uses system SDL 3.4 and Vulkan headers when available. On Arch the packages are `sdl3` and `vulkan-headers`. Running the client requires a Vulkan loader and driver. Linux uses Vulkan even if `android.gles` is enabled. Android media decoding is unavailable.

The x86-64 loader uses the native Linux thread pointer, stack guard and syscall ABI. SDL supplies the Vulkan surface extension and creates the surface. When Wayland leaves the surface extent up to the application, the runtime reports the window size in pixels to the client.

# Source layout
| File | What it does |
| --- | --- |
| `Main.cpp` | Entry point, crash handler, load order. |
| `ElfImage.cpp` | ELF loader: maps segments, applies relocations, binds imports, rewrites thread-pointer accesses. |
| `Patches.cpp` | The pattern-located engine patches and hooks. |
| `Runtime.cpp` | Logging, the symbol registry that backs imports, errno. |
| `Jni.cpp` | A stand-in Java VM. |
| `Startup.cpp` | Replays what the Java `MainGameActivity` does at boot. |
| `GameLaunch.cpp` | Joining and leaving experiences. |
| `Permissions.cpp` | Answers the app's permission requests. |
| `Window.cpp` | The SDL3 window, gamepads, and the event pump. |
| `Input.cpp` | Delivers queued input to the engine's input natives. |
| `Audio.cpp` | The Java side of FMOD. |
| `Bionic/` | Android libc (bionic), pthreads, file descriptors, sockets, and NDK APIs. |
| `Graphics/` | Vulkan and GLES thunks, plus the ETC1 to BC1 texture converter. |
| `Platform.h` | The wait, lock, tick and thread id primitives shared by both hosts. |
| `Variadic.S` | Windows: System V varargs shims for `printf`, `syscall` and the like. |
| `VariadicArm64.S` | macOS: AAPCS64 varargs shims, `setjmp`/`longjmp`, and the gate for rewritten `svc` instructions. |

# Loading the library
`ElfImage` maps the library's segments with the layout the file asks for, applies its relocations and binds every import to a function from the symbol registry. Imports nobody has implemented yet resolve to stubs that log their name the first time they are called.

Two things about the code have to change before it can run on Windows:

- Linux keeps thread-local data behind the `%fs` segment register, and Windows uses `%gs` for its own thread block. The loader rewrites every `%fs:0x28` (stack cookie) and `%fs:0x0` (thread pointer) access to read a slot in the Windows thread block instead.
- A few places issue raw `syscall` instructions. Those are replaced with a trapping instruction, and the crash handler logs what they were if one is ever reached.

The engine uses the System V calling convention and Windows code uses Microsoft's. Anything the engine calls, and any engine function the runtime calls, is declared with `SYSV`.

## On an Apple silicon Mac
Running the arm64 library on macOS takes these changes:

- Android arm64 keeps its thread pointer in `TPIDR_EL0`, but macOS reuses that register itself. Every `mrs xN, tpidr_el0` is replaced with a branch to a stub that loads a per-thread block from a pthread TSD slot through `TPIDRRO_EL0`. The block mimics bionic's TLS slots, with the stack guard at `+0x28`. Threads the runtime did not start get their block the first time they call into the runtime.
- macOS also blocks reads of `CTR_EL0`. The one read in the library, in its cache flush routine, loads a constant built from `hw.cachelinesize` instead.
- Raw `svc #0` instructions branch to `NwSyscallGate`, which saves every register the kernel would preserve and emulates the Linux arm64 system call.
- Android passes variadic arguments in registers and Apple passes them on the stack, so variadic imports go through `VariadicArm64.S`, which builds an AAPCS64 `va_list`.
- Android's `long double` is IEEE binary128 and Apple's is a `double`. The `*l` imports take a 16-byte vector and convert in software.
- macOS refuses memory that is writable and executable at once. Every stub the loader needs lives in a pool right after the image. The pool and the patches are written first, and only then is the code made executable.
- Pages are 16 KB, which this library is already aligned for, and `sysconf` reports that size.

# Bionic and the NDK
`Bionic/` implements the parts of Android's libc and NDK the library imports. Most functions map directly onto a Windows or macOS equivalent. The areas below need more work.

## Paths
Android paths (`/data/user/0/com.roblox.client/...`) are mapped under the engine's `root/` folder. Some files under `/proc` and `/sys` are synthesized, such as CPU frequencies and `/proc/self/stat`, because the engine polls them.

## File modes
bionic accepts `fopen` modes like `"re"` and `"we"`. The Windows CRT rejects them, so only `r`, `w`, `a`, `+` and `x` are kept and `b` is always added. Android has no text mode.

## Virtual descriptors
Pipes, eventfds, timerfds, epoll and sockets are virtual descriptors in `Fd.cpp`, with one readiness counter that every wait watches.

## Network interfaces
Voice chat's WebRTC lists interfaces with a netlink `RTM_GETADDR` dump and the `SIOCGIFCONF`, `SIOCGIFFLAGS`, `SIOCGIFADDR` and `SIOCGIFNETMASK` ioctls. Winsock has no netlink, so `Net.cpp` answers these from `GetAdaptersAddresses`. A netlink socket is a loopback UDP socket connected to itself, and the reply to a dump request is sent to it, so it wakes `poll` like a kernel reply would. Interfaces are named `eth<index>`, `wlan<index>` or `lo<index>`. With no interfaces WebRTC gathers no ICE candidates, so the voice handshake goes through but the connection never comes up.

## Futexes
The engine builds its own mutexes and condition variables on `FUTEX_WAIT_BITSET` and `FUTEX_WAKE_BITSET`, and wakes waiters one at a time. `Files.cpp` keeps a wait queue per address and honors the bitset. Windows' `WaitOnAddress` can't do that: a single wake can land on a waiter with a different bitset and be lost, which hung the engine.

## Assets
`AAssetManager_open` reads files out of the unpacked APK. The default sky textures ship as ETC1, which desktop GPUs can't sample, so they are converted to BC1 when they are opened.

## Audio
FMOD plays and records through AAudio, which `AAudio.cpp` implements on SDL3 audio streams. FMOD can only use the microphone through AAudio or OpenSL ES, so the runtime reports AAudio as supported. Streams that use a data callback get a pump thread started with `StartElfThread`, since engine callbacks crash on threads the runtime didn't set up. The pump keeps FMOD's buffer plus one device period queued on the SDL stream. SDL takes a whole period at a time (1024 frames at 48 kHz on CoreAudio), and with less queued it fills the rest with silence, which sounds choppy.

Voice chat creates a Java `WebRtcAudioManager`. Its constructor has to report the device's audio parameters through the `nativeCacheAudioParameters` native, and `init()` has to return true, or WebRTC fails to start its audio device and aborts the client. `Audio.cpp` handles both. That native takes 15 arguments, so seven of them go on the stack. Android's ABI gives each stack argument 8 bytes and Apple's packs them by size, so the runtime passes every integer as 64 bits to get Android's layout.

## Media
`Media.cpp` implements `AMediaFormat` and `AMediaCodec` decoders on Media Foundation. H.264 decodes on the GPU through a D3D11 device when one is available and on the CPU otherwise. AAC decodes to 16-bit PCM. Other types fail to create, and the engine then uses its own software decoders (VP9, AV1, Opus, Vorbis).

On macOS the same two decoders use VideoToolbox, which decodes H.264 into NV12 in display order, and AudioToolbox, which decodes AAC to 16-bit PCM. Annex-B input is converted to length-prefixed NAL units, and a change of SPS or PPS starts a new decompression session.

Decoders only work with byte buffers, not output surfaces. Startup sets `Video2YcbcrSamplerFallback`, which makes the VideoFrame player configure the codec without an `AImageReader` surface and read NV12 frames with `getOutputBuffer` instead. The surface path would need `AHardwareBuffer` frames imported into Vulkan.

To join a video that is already playing, the player seeks by feeding the frames before the server's position with `BUFFER_FLAG_DECODE_ONLY`. Android never returns those frames, so the decoder drops them too. Returning them makes the player restart the seek forever.

The emulator doesn't send this client HLS. The engine fetches the playlist but never loads a segment, so `VideoHandler::ClientWantsWholeFile` matches its `RobloxApp/... Android` user agent and the asset handlers serve the uploaded file instead. The engine demuxes MP4 and WebM itself, so nothing is converted, and a video plays the first time it is requested. When the player has joined a remote host, `EmulatorProxy` forwards that user agent so the host does the same.

# The Java side
The engine expects to be inside a Java app. `Jni.cpp` provides a fake `JNIEnv` whose objects are C++ `JObject`s with a class name, a field map, and an optional string or array payload. A method nobody registered returns a default value and logs `[jni] default ...` once, so the log shows which Java calls the engine is making. `RegisterJavaMethod()` gives a method a real implementation. `String.getBytes`, for example, is how the engine reads TextBox text.

`Startup.cpp` then plays the part of `MainGameActivity`, calling the engine's natives in the order the real app does: settings, flags, `nativeAppBridgeV2InitWithParams`, `StartAppWithParams`, and then GameActivity's lifecycle callbacks. A few ordering rules came out of debugging:

- `getDeviceStaticParams` is called from inside `JNI_OnLoad`, so its Java stand-in must be registered first. `osVersion` is the SDK number (`"34"`), not the release.
- `updateAppUISizes` and `UpdateSurfaceAppWithPlatformParams` run before GameActivity's surface and focus callbacks, which is the order Android uses.
- The automatic join for `NW_PLACE_ID` waits until the app has presented a frame on its real surface (`WaitForAppSurface`).

## Signing in
The app opens signed in as the emulator's local user. Before `JNI_OnLoad`, startup asks the emulator's HTTP port for `/v1/users/authenticated` and keeps the answer. It then:

- writes `UserId`, `Username` and `DisplayName` into `appStorage.json`. The app reads its last user from there, and without those keys it opens on the sign-in screen;
- answers `NativeUserJavaInterface.getUserId`, `getUsername` and `getDisplayName`, and passes the same user in `StartAppParams`;
- puts a `.ROBLOSECURITY` cookie for `.roblox.com` into the engine's cookie store through `JNICookieManager.setCookie`. Its value is `NW_SESSION_TOKEN`, or a placeholder when the launcher has no token.

If the emulator reports no user, none of this happens and the app asks the player to sign in.

Lua asks the Java app for some things over the MessageBus and waits for the answer. `Permissions.cpp` answers `PermissionsProtocol`: the microphone is granted, and every other permission, the camera included, is reported missing. If nothing answers, voice chat never starts and its topbar button never appears.

Client settings come from the emulator's Android settings endpoint, with a few overrides merged on top. The emulator applies the `client.max_fps` setting there as well.

# Graphics
Vulkan is the default. `Graphics/Vulkan.cpp` serves `libvulkan.so` from `vulkan-1.dll` through generated thunks, and turns `vkCreateAndroidSurfaceKHR` into a Win32 surface on the game window. The app asks for its first surface without a window, and that gets the game window too. If no Vulkan device exists, or `android.gles` is set, the engine falls back to OpenGL ES, which `Graphics/Gles.cpp` provides through ANGLE.

On macOS the runtime loads `libvulkan.1.dylib` from beside itself and points `VK_DRIVER_FILES` at `kosmickrisp_icd.json`, unless `VK_DRIVER_FILES` or `VK_ICD_FILENAMES` is already set. The build copies the loader and LunarG's KosmicKrisp driver there from the Vulkan SDK (found through `VULKAN_SDK`, `~/VulkanSDK/*/macOS`, or the `NOOBWARRIOR_VULKAN_SDK` cache variable). The Android surface becomes a `VK_EXT_metal_surface` on the window's `CAMetalLayer`. AppKit only allows windows on the process's main thread, so on macOS the main thread runs SDL's event loop, and `CreateGameWindow` posts the window's creation to it. GLES works if ANGLE's `libEGL.dylib` and `libGLESv2.dylib` are placed next to the runtime.

The thunk files are generated, so regenerate them instead of editing them. The generators are the `NoobWarrior.GenerateVulkanThunks` and `NoobWarrior.GenerateGlesThunks` targets, which only build when named:

```sh
cmake --build build --target NoobWarrior.GenerateVulkanThunks NoobWarrior.GenerateGlesThunks
./build/AndroidRuntime/NoobWarrior.GenerateVulkanThunks.exe <dir>/vulkan/vulkan_core.h AndroidRuntime/Source/Graphics/VulkanThunks.generated.cpp
./build/AndroidRuntime/NoobWarrior.GenerateGlesThunks.exe <ndk>/toolchains/llvm/prebuilt/windows-x86_64/sysroot/usr/include AndroidRuntime/Source/Graphics/GlesThunks.generated.cpp
```

The checked-in files came from MSYS2 clang64's `vulkan_core.h` and NDK 28's headers.

# Display density
`DisplayMetrics`, `Configuration` and `PlatformParams.dpiScale` report the main display's scale, so the app lays out its UI in dp the way a phone does. A Retina Mac reports 2 (320 dpi) and Windows reports 1.

On a Retina Mac the UI and cursor are drawn at full pixel resolution, and the 3D scene is drawn at half that and scaled up, which matches the desktop Mac client. The Android flags turn this off with `FFlagAutomaticDRSDisableHighDPIFramebufferHalving5`, so startup sets it back to false. Left on, the engine draws the scene at close to the full 2x size with 4x MSAA.

Mouse positions go to the engine in SDL's window points, which on a Mac are the same as dp. The engine scales them by the density itself.

# Input
SDL events are translated on the window thread and queued, and `Input.cpp` delivers them on a thread of its own. Keys go to `nativePassKeyEvent` with Linux scancodes, which the engine maps to USB HID codes.

## Keyboard mode
The engine picks its starting input mode from a saved `SessionWithKeyboardAndMouse` setting and starts in touch mode without one. In touch mode the default PlayerModule never creates a keyboard controller, so nothing moves. Startup seeds the setting into `appStorage.json`, and a patch covers the same branch as a fallback.

## Mouse lock
The runtime reads `UserInputService.MouseBehavior` and switches SDL's relative mouse mode to match. For the right-click camera's `LockCurrentPosition` it also holds the reported position still and warps the cursor back afterwards. The field is found by reading the code of the `nativeGetMainWindowIsMouseLockedCenter` export. The game and the app each have their own input context, and both are checked.

## Text
When a TextBox gains focus, the engine calls `gameActivity_showKeyboard`. On a phone the app would then draw its own text field over the TextBox, so the engine hides the TextBox's text and caret while it is being edited. The runtime patches that out so the engine draws the text itself, which also works for TextBoxes on SurfaceGuis. Each keystroke is sent with `syncTextboxTextAndCursorPosition2` and `nativePassText`.

Copy and paste belong to the phone's keyboard, so the engine has no code for them. Ctrl+V appends the clipboard text, with line breaks dropped unless the TextBox is multiline. Ctrl+C copies all of the text, because the runtime only edits at the end and has no selection.

## Threads
Engine natives must be called from threads the engine knows about. Its JNI wrappers keep per-thread state, and calling them from a thread the runtime created crashes inside the library.

# Leaving
Closing the window hides it, calls `nativeAppBridgeV2LeaveGame`, and waits up to three seconds for `gameDidLeave` before exiting. Leaving runs on the engine's own thread and finishes in about a tenth of a second. Exiting straight away would skip the disconnect, and the player would stay on the server until it timed them out.

# Patches
These depend on the exact build. Each patch has an x86_64 pattern and an arm64 pattern; on arm64 the hooks steal one instruction and jump through a gate in the stub pool. Each one logs `[patch] ...` when it applies and says so when it doesn't, so checking the log is the first step after updating the APK.

| Patch | Found by | If it stops matching |
| --- | --- | --- |
| Start in keyboard mode | The branch on `KeyboardEnabled` in the startup mode code. | The seeded setting still handles it. |
| Show text while editing | Two branches on the TextBox's native-edit flag. Both must agree on the field offset. | Typed text shows up only after Enter. |
| Route `free` | mimalloc's `free` prologue. | Crashes when the engine frees memory the runtime allocated. |
| Accept source riders | The bytecode verifier's prologue. | Server scripts from noobWarrior are rejected as corrupted. |
| Mouse lock | The code of `nativeGetMainWindowIsMouseLockedCenter`. | The right-click camera doesn't lock the cursor. |

# Logging
`Log()` queues the line and returns at once. A background thread writes it to `android-runtime.log` next to the executable, and to stderr when stderr is a file or pipe, never a console. `FlushLog()` writes everything still queued and runs before any exit or crash.

The runtime used to write every line to a console from whichever engine thread logged it, and console writes are slow. Slowing engine threads down at boot exposed a race in the engine's task scheduler that left a mutex waiter asleep forever, and the client froze on a loading screen about half the time. The detached launch, the asynchronous logger and the futex rewrite each remove part of that.

# Debugging
- The runtime's log is `android-runtime.log` next to the executable. The engine keeps its own logs, with FLog output and Lua errors, in `root/data/user/0/com.roblox.client/files/appData/logs/`.
- `lldb` from MSYS2's `clang64` can attach to a running runtime and unwind through engine frames. Use a command file (`lldb -s file`), because batch mode treats the attach break as a crash and stops. Frames inside the library show as raw addresses; subtract the base from the `loaded libroblox.so at ...` log line to get offsets.
- A crash prints the faulting address and any library addresses found on the stack, already converted to offsets.

# Not implemented
- Media encoders: `AMediaCodec_createEncoderByType` returns null, so video capture and sending video in video chat don't work.
- Signals: `sigaction` and the other signal calls are stubs.
