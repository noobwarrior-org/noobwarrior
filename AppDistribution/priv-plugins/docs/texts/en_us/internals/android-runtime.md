# Android runtime
The Android runtime runs the Android Roblox client on Windows without an emulator. It loads the client's `libroblox.so` straight into a Windows process, supplies the Linux, Android and Java pieces the library expects, and draws into an SDL3 window. The code lives in `AndroidRuntime/` and builds to `noobwarrior-android.exe`. It only builds with Clang targeting 64-bit Windows.

The only tested build is `2.748.1527` (build id `00ce2627…`). Most of the runtime works through stable interfaces (exported JNI functions, NDK and libc calls), but a handful of patches find engine code by byte pattern. Those are listed under [Patches](#patches) and are the first thing to check on a new build.

# How it is launched
Importing an Android engine in Settings > Roblox Installations takes an APK, checks that it has an x86_64 `libroblox.so`, and unpacks it into `<userdata>/engines/android-<version>/`. The library sits at the top of that folder and the rest of the APK goes under `root/`, which becomes the fake Android file system.

`Core::LaunchAndroidEngine()` in `Engine.cpp` starts the runtime with the library and root as arguments and passes everything else through the environment:

| Variable | Purpose |
| --- | --- |
| `NW_EMU_HOST_SUFFIXES` | Host names to send to the emulator (`roblox.com,rbxcdn.com`). |
| `NW_EMU_HTTP_PORT`, `NW_EMU_HTTPS_PORT` | The emulator's ports. |
| `NW_EXTRA_CA` | The emulator certificate, appended to the APK's CA bundle. |
| `NW_USERNAME` | The local user's name. |
| `NW_PLACE_ID` | Place to join once the app is up. |
| `NW_GLES` | Set when `android.gles` is on, to use OpenGL ES through ANGLE instead of Vulkan. |

The process is created with `DETACHED_PROCESS`, so it has no console. [Logging](#logging) explains why that is required.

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
| `Variadic.S` | System V varargs shims for `printf`, `syscall` and the like. |

# Loading the library
`ElfImage` maps the library's segments with the layout the file asks for, applies its relocations and binds every import to a function from the symbol registry. Imports nobody has implemented yet resolve to stubs that log their name the first time they are called.

Two things about the code have to change before it can run on Windows:

- Linux keeps thread-local data behind the `%fs` segment register, and Windows uses `%gs` for its own thread block. The loader rewrites every `%fs:0x28` (stack cookie) and `%fs:0x0` (thread pointer) access to read a slot in the Windows thread block instead.
- A few places issue raw `syscall` instructions. Those are replaced with a trapping instruction, and the crash handler logs what they were if one is ever reached.

The engine uses the System V calling convention and Windows code uses Microsoft's. Anything the engine calls, and any engine function the runtime calls, is declared with `SYSV`.

# Bionic and the NDK
`Bionic/` implements the parts of Android's libc and NDK the library imports. Most functions map directly onto a Windows equivalent. The areas below need more work.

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
FMOD plays and records through AAudio, which `AAudio.cpp` implements on SDL3 audio streams. FMOD can only use the microphone through AAudio or OpenSL ES, so the runtime reports AAudio as supported. Streams that use a data callback get a pump thread started with `StartElfThread`, since engine callbacks crash on threads the runtime didn't set up.

Voice chat creates a Java `WebRtcAudioManager`. Its constructor has to report the device's audio parameters through the `nativeCacheAudioParameters` native, and `init()` has to return true, or WebRTC fails to start its audio device and aborts the client. `Audio.cpp` handles both.

## Media
`Media.cpp` implements `AMediaFormat` and `AMediaCodec` decoders on Media Foundation. H.264 decodes on the GPU through a D3D11 device when one is available and on the CPU otherwise. AAC decodes to 16-bit PCM. Other types fail to create, and the engine then uses its own software decoders (VP9, AV1, Opus, Vorbis).

Decoders only work with byte buffers, not output surfaces. Startup sets `Video2YcbcrSamplerFallback`, which makes the VideoFrame player configure the codec without an `AImageReader` surface and read NV12 frames with `getOutputBuffer` instead. The surface path would need `AHardwareBuffer` frames imported into Vulkan.

To join a video that is already playing, the player seeks by feeding the frames before the server's position with `BUFFER_FLAG_DECODE_ONLY`. Android never returns those frames, so the decoder drops them too. Returning them makes the player restart the seek forever.

The emulator doesn't send this client HLS. The engine fetches the playlist but never loads a segment, so `VideoHandler::ClientWantsWholeFile` matches its `RobloxApp/... Android` user agent and the asset handlers serve the uploaded file instead. The engine demuxes MP4 and WebM itself, so nothing is converted, and a video plays the first time it is requested. When the player has joined a remote host, `EmulatorProxy` forwards that user agent so the host does the same.

# The Java side
The engine expects to be inside a Java app. `Jni.cpp` provides a fake `JNIEnv` whose objects are C++ `JObject`s with a class name, a field map, and an optional string or array payload. A method nobody registered returns a default value and logs `[jni] default ...` once, so the log shows which Java calls the engine is making. `RegisterJavaMethod()` gives a method a real implementation. `String.getBytes`, for example, is how the engine reads TextBox text.

`Startup.cpp` then plays the part of `MainGameActivity`, calling the engine's natives in the order the real app does: settings, flags, `nativeAppBridgeV2InitWithParams`, `StartAppWithParams`, and then GameActivity's lifecycle callbacks. A few ordering rules came out of debugging:

- `getDeviceStaticParams` is called from inside `JNI_OnLoad`, so its Java stand-in must be registered first. `osVersion` is the SDK number (`"34"`), not the release.
- `updateAppUISizes` and `UpdateSurfaceAppWithPlatformParams` run before GameActivity's surface and focus callbacks, which is the order Android uses.
- The automatic join for `NW_PLACE_ID` waits until the app has presented a frame on its real surface (`WaitForAppSurface`).

Lua asks the Java app for some things over the MessageBus and waits for the answer. `Permissions.cpp` answers `PermissionsProtocol`: the microphone is granted, and every other permission, the camera included, is reported missing. If nothing answers, voice chat never starts and its topbar button never appears.

Client settings come from the emulator's Android settings endpoint, with a few overrides merged on top. The emulator applies the `client.max_fps` setting there as well.

# Graphics
Vulkan is the default. `Graphics/Vulkan.cpp` serves `libvulkan.so` from `vulkan-1.dll` through generated thunks, and turns `vkCreateAndroidSurfaceKHR` into a Win32 surface on the game window. The app asks for its first surface without a window, and that gets the game window too. If no Vulkan device exists, or `android.gles` is set, the engine falls back to OpenGL ES, which `Graphics/Gles.cpp` provides through ANGLE.

The thunk files are generated, so regenerate them instead of editing them. The generators are the `NoobWarrior.GenerateVulkanThunks` and `NoobWarrior.GenerateGlesThunks` targets, which only build when named:

```sh
cmake --build build --target NoobWarrior.GenerateVulkanThunks NoobWarrior.GenerateGlesThunks
./build/AndroidRuntime/NoobWarrior.GenerateVulkanThunks.exe <dir>/vulkan/vulkan_core.h AndroidRuntime/Source/Graphics/VulkanThunks.generated.cpp
./build/AndroidRuntime/NoobWarrior.GenerateGlesThunks.exe <ndk>/toolchains/llvm/prebuilt/windows-x86_64/sysroot/usr/include AndroidRuntime/Source/Graphics/GlesThunks.generated.cpp
```

The checked-in files came from MSYS2 clang64's `vulkan_core.h` and NDK 28's headers.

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
These depend on the exact build. Each one logs `[patch] ...` when it applies and says so when it doesn't, so checking the log is the first step after updating the APK.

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
