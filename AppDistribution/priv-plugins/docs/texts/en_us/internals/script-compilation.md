# Script replication

Roblox servers send LocalScripts and ModuleScripts as compiled Luau bytecode. noobWarrior carries the script's source beside that bytecode so the client can compile the script itself. Each supported era does this differently because the client's script loader is reachable in different ways.

The wire always contains bytecode. The server compiles the script and sends that bytecode, then appends the source as a rider. The client replaces the server bytecode with its own compiled output. A script that arrives without a source is refused, as long as the client managed to load its trust set; see [Trust and CoreScripts](#trust-and-corescripts) for what happens when it did not.

## Why does noobWarrior do this?

Roblox has historically had a problem where exploiters steal programmers' code by modifying the client to dump the source code of LocalScripts.

Since 2014, Roblox has alleviated this problem by instead compiling LocalScript source code on the server instead of passing the human-readable form to the client.

This poses a problem, however. It is notoriously hard to verify that Lua bytecode is safe. Maliciously crafted bytecode can easily break the Lua sandbox and execute commands on your machine. When paired with a server that sends bytecode and a client that blindly trusts it, you can achieve remote code execution.

This will never be officially patched by Roblox because they never intended for people to connect to self-hosted servers that could potentially send malicious code. It does not benefit them to fix such an issue; Roblox always assumes that their servers are running on their own hardware. And at the end of the day, all of the trust is put in Roblox. So, we have to patch it ourselves.

[You can read more on this topic here.](https://my-thos.github.io/the-end-of-the-launcher/)

## The source rider

`Hook/SourceCarrier.h` defines the rider. After `Luau::compile`, the payload looks like this:

```
+--------------------------+---------------------------+-------------------+--------+---------------------------+
| Luau bytecode            | source text               | u32 sourceLen     | "NWS1" | optional 40-byte trailer  |
+--------------------------+---------------------------+-------------------+--------+---------------------------+
```

| Field | Size | Meaning |
| --- | --- | --- |
| bytecode | variable | compiled Luau bytecode, opcode encoding depends on the era |
| source | `sourceLen` | the exact UTF-8 source text |
| sourceLen | 4 bytes | little-endian `uint32`, source length only |
| magic | 4 bytes | ASCII `NWS1` |
| trailer | 40 bytes, 0.719 only | scheme-0 BLAKE3 signature over everything before it |

`SourceCarrier::Append` writes the source and the `u32 + NWS1` footer. `SourceCarrier::Extract` reads them back by looking for `NWS1` at the end of the payload.

### Containers

`Hook/ScriptBytecodeWire.h` owns the outer container, and there are two forms.

`Encode` produces the RSB1 form: the payload is compressed with zstd, prefixed with `RSB1` and a `uint32` uncompressed size, then XOR-obfuscated with a key derived from `XXH32(plain, 42)`. `Decode` reverses this and verifies the hash. A size field of zero or `0xFFFFFFFF` means the rest is stored uncompressed, which is the form 0.574 uses.

`EncodeRaw` produces the second form: the eight bytes `52 7A 10 4A 5B 32 09 E0` followed by the payload, with no compression and no hash. `IsRawContainer` recognizes it and `Decode` accepts both. The 0.719 client writes this form for refusals on the loader path, for its own probe payloads, and whenever the RSB1 form is too large for the string it has to overwrite in place.

### The 0.719 trailer

`AppendScheme0Trailer` adds the 40-byte trailer, and only the exact 0.719 build uses it. It takes an unkeyed BLAKE3 digest of the payload, then `SignatureByte` mixes each digest byte with a byte of the key `NOOB` to build a 32-byte signature. The trailer holds the first four signature bytes XORed with the marker `0x32 0xc4 0x6a 0x94`, those same four bytes XORed with the key, and then the whole signature in two 16-byte halves. The 0.719 trailer sits inside the container, after the rider.

The replacement builder adds a fresh trailer, so the wire stays in the format the 0.719 loader expects.

## Shared pieces

| File | Role |
| --- | --- |
| `Hook/SourceCarrier.h` | rider format, append and extract |
| `Hook/ScriptBytecodeWire.h` | RSB1 and raw containers, zstd, hash, 0.719 trailer |
| `Hook/ClientScriptCompiler.cpp` | 0.719 in-process compiler, `TakesSourceFooter` |
| `Hook/ScriptSourceEmbed.h` | alternative carrier in the Luau string table, marker `\x1eNW719SRC` |
| `Hook/LoaderHook.asm` | codec register-capture stubs and the loader trampoline |

`ScriptSourceEmbed` is an alternative to the `NWS1` rider: `Embed` inserts the source as a string constant in the bytecode string table and raises the string count by one. Only the reader half is in use. `CompileServerScripts719` checks for the marker after it fails to find a footer, but nothing calls `Embed`, so no component produces this form today.

## 0.463

The server is `RCCService.exe` (x86). `Hook/Patch/CarryScriptSource.cpp` hooks `Luau::compile` with MinHook and also resolves the bytecode string's append method. When compilation returns, it builds the `NWS1` rider and appends it to the bytecode string. The RCC's normal serializer wraps the result in RSB1, so the rider survives transport without extra work.

The client is the 32-bit Player. `Hook/Patch/CompileReplicatedScripts.cpp` matches the 0.463 Luau loader prologue, creates a MinHook detour, and passes every script load through `Rewrite`:

1. `MsvcString::View` on the loader's blob argument.
2. `Rsb1Decode`, which handles the 0.463 form (`RSB1`, `uint32` raw size, zstd payload).
3. `SourceCarrier::Extract` to find the rider.
4. `NoobLuauCompile` from `noobhook_x86_luau_0463.dll`.
5. `Rsb1Encode` with the 0.463 form and a fake MSVC string handed to the original loader.

When the payload has no rider, the client hashes the raw bytecode with XXH3 and checks the trust set built from `DataModelPatch.rbxm`, which it looks for under `content\models\` and then `ExtraContent\models\`. A trusted blob passes through untouched. Anything else gets a refusal payload, an RSB1 string whose content starts with a NUL byte followed by a reason such as `noobWarrior: refused server bytecode that carries no source`. The loader turns that into a script error.

## 0.574

The server side is `noobhook_x86-64_localrcc_0574.dll`, built from the same `Hook/LocalRcc/LocalRcc.cpp` with `NOOBWARRIOR_LOCALRCC_LUAU_VERSION=0.574`. That build sets `NOOBWARRIOR_LOCALRCC_LEGACY_LUAU_ENCODER=1`, expects bytecode version 3, and does not append the 0.719 scheme-0 trailer. `LuaVM::compile` is hooked, the source rider is appended, and the payload is wrapped in RSB1 with zstd.

The client path is the same `CompileReplicatedScripts.cpp` file, but it matches the 0.574 loader prologue and loads `noobhook_x86_luau_0574.dll`. `Load574Hook` is a naked thunk because the loader takes a fourth `env` argument that the 0.463 entry point does not have.

Replacements for 0.574 use the uncompressed RSB1 form: `RSB1`, four zero bytes, then the raw bytecode. The client's `Rsb1Encode` writes that form because it is what the 0.574 loader accepts. The decoder still accepts the zstd form from the server.

The trust set and refusal behavior are shared with 0.463.

## 0.719

The server side is `noobhook_x86-64_localrcc_0719.dll`. It compiles with the 0.719 Luau tag and the Player opcode encoding (`op * 227`), expects bytecode version 6, appends the source rider, appends the 40-byte scheme-0 trailer, and wraps the result in RSB1 with zstd.

The client side needs a different approach. Hyperion maps the Player's code pages as no-access, so MinHook cannot touch the script loader, and every interception point below writes to data instead. There are four. The codec and accessor paths run by default; the loader entry and the queued-wire scan are opt-in. Which one catches a given script depends on when it is replicated and how it reaches the VM.

### Codec pointers

The injector installs three pointer patches in `.data` at `0x074E2CA8`, `0x074E2CB0`, and `0x074E2CB8`. Those slots point at the string codec functions at `0x1C81060`, `0x1C81510`, and `0x1C80E30`. Each slot gets a small assembly stub from `LoaderHook.asm` (`NoobCodecStubA` to `C`) that saves `r13` into `gCapturedR13` before jumping to the C++ detour, because `r13` holds the context the accessor redirect below needs. The detours decode the wire, extract the rider, compile the source with the statically linked 0.719 compiler, and pass the replacement back to the original codec.

### bpfBytecode accessor

Join data and place scripts reach the client through the `bpfBytecode` property deserializer. The deserializer assigns the value through an accessor object whose vtable lives at RVA `0x5FD5D08`. The payload copies 128 entries of that table, keeps the RTTI locator at `vptr[-1]`, replaces slot 4, and publishes the fake table and the original slot pointer through `HookInfoBlock`. Two things install the redirect: the first codec call uses the captured `r13` to find the accessor object and swaps its vptr with an interlocked compare, and the injector's vtable poll checks heap objects at 2 s, 7 s, and 12 s for the real vtable pointer. The poll writes only to 16-byte-aligned qwords in private writable pages and skips executable pages.

At slot 4, `NoobVtableAssign` receives the value object. `FindWireString` follows `[[value + 8] + 0x10]` to the `std::string` that holds the wire. `TryRewriteWireAtValue` decodes it, extracts the source, compiles it, rebuilds the same rider with a fresh trailer, and writes it back in place. The property assignment then continues with the locally compiled wire.

### Loader entry

The loader itself at RVA `0x1C81E80` can also be taken, and the payload sets up two ways in.

`InstallLoaderTrap` registers a vectored exception handler for that address. When a trap lands there, `HandleLoaderHit` reads the script string from `RDX`, compiles the carried source, writes the result back in the raw container form, then clears `Dr6`, sets the resume flag, and continues execution. Its log lines are tagged `hwbp:`.

The second way patches the loader's first 15 bytes, and has to do it before Hyperion decrypts the page. `InstallEarlyLoaderJump` in the injector reads the ciphertext at the loader entry and bails if the bytes already match the known plaintext, because that means the page is decrypted and it is too late. It allocates a slot page, writes a 12-byte stub into a code cave at RVA `0x4C142` (`mov rax, [slot]` then `jmp rax`), and builds the bytes for a `jmp [rip+0]` to that cave. It writes `desired ^ cipher ^ plaintext` over the ciphertext, so decryption turns it into the jump. The slot is later filled with `HookInfoBlock.loader.trampoline`.

`NoobLoaderTrampoline` in `LoaderHook.asm` is what the jump lands on. It saves the volatile registers and flags, calls `NoobLoaderRewrite`, restores them, re-executes the three home-register stores the patch displaced, and jumps to `NoobLoaderResume`, which is the loader entry plus 15. The rewrite itself is `LoaderRewriteImpl`: it compiles the carried source, or overwrites the payload with a one-NUL-byte raw container when there is no source to compile.

This path is opt-in with `NOOBHOOK_LOADER_HOOK`, and `VerifyLoaderJump` reports afterwards whether the bytes took. Neither loader route is active in a default launch. The exception handler is registered, but the routine that arms the hardware breakpoint is not called by the current flow, so the trap does not fire. The pre-decryption jump also needs an injector that arrives before the page is decrypted.

### Queued scripts

Some LocalScripts are replicated while disabled or waiting for a parent, so the loader has not read them yet. `LateWirePass` walks committed private writable memory for `std::string` objects that hold a wire. It requires a writable buffer with a terminating NUL, compiles any wire with a source rider, and can blank untrusted wires that have no source. The scan is opt-in with `NOOBHOOK_LATE_SCAN=1` because a full heap walk is expensive; `NOOBHOOK_LATE_MATCH` narrows it to a source substring. Blanking is a separate switch, `NOOBHOOK_REFUSE_QUEUED`, so a diagnostic scan does not modify the client.

### Trust and CoreScripts

`LoadTrustedCoreScripts` builds the trust set from one client bundle. It tries `InExperience.rbxm`, `UniversalApp.rbxm`, `DataModelPatch.rbxm`, and `CrossExpVoiceDataModelPatch.rbxm` in that order and stops at the first file it can parse, storing an XXH3 hash for every bytecode blob inside. On the test build that first file yields `trusted 15477 local CoreScript blobs`.

A non-empty trust set turns on `gStrictPolicy`, and only then is untrusted bytecode without a source refused. An empty set fails open: the codec path logs `allowed N bytes of unsourced bytecode (no trusted set)` and hands the server's wire straight to the VM. So a Player install where none of the four bundles parses, or a run with `NOOBHOOK_NO_TRUST` set, executes server bytecode instead of refusing it. `NOOBHOOK_STRICT=0` turns the flag off the same way after a successful load.

The client loads its own CoreScripts locally. Recompiling them broke `ChatScript`, `BubbleChat`, `Freecam`, and CoreGui, because their server-side bytecode hash does not always match the local trust entries. `LooksLikeCoreScript` skips any source that starts with a `--!` directive or contains `Roblox` or `CoreScript`, and trusted wires are skipped before that check. The patch only rewrites scripts the emulator or a place authored.

On the codec path the patch blanks the client-owned wire in place when it can, and otherwise returns a fresh empty string or view, so the loader sees an empty chunk. On the loader path it is a raw container holding a single NUL byte. On the vtable path the assignment is skipped entirely unless `NOOBHOOK_ALLOW_BYTECODE=1` is set.

### Replacement shape

The codec and vtable replacements keep the source rider and add a new scheme-0 trailer:

```
[locally compiled bytecode][original source][u32]["NWS1"][new trailer]
```

That makes a second pass idempotent: the wire still has a source, so it is compiled again instead of being treated as unsourced server bytecode. The container around it is RSB1 unless the result does not fit the capacity of the string being overwritten, in which case the builder retries with the raw form. The loader path has no room to grow the string at all, so it writes bare bytecode in a raw container and drops the rider.

## Comparison

| Era | Server compiler hook | Client interception | Client compiler | Replacement wire |
| --- | --- | --- | --- | --- |
| 0.463 | `CarryScriptSource` on `RCCService.exe` | MinHook on the x86 Luau loader | `noobhook_x86_luau_0463.dll` | RSB1, size, zstd |
| 0.574 | LocalRcc `_0574` sidecar | MinHook on the x86 Luau loader | `noobhook_x86_luau_0574.dll` | RSB1, zero size, raw |
| 0.719 | LocalRcc `_0719` sidecar | codec `.data` patches, `bpfBytecode` vtable slot 4, loader entry (exception handler and pre-decryption jump), queued-wire scan | static 0.719 Luau in the Hyperion payload | RSB1 with rider and trailer, or raw container when space is tight |

## Verifying a build

The server logs from LocalRcc:

```
[LocalRcc::compile] Compile OK (bytecode=1219 bytes, version=6)
[LocalRcc::compile] Appended Player 0.719 scheme-0 BLAKE3 trailer (unsigned=2169, signed=2209, +40)
```

The client logs from `CompileServerScripts719`:

```
trusted 15477 local CoreScript blobs (strict=yes)
compiled locally: source=76 server_bytecode=114 wire=212->212 [-- SOURCEMARK_7C3A ...]
late compiled t=27.7s: ... source=902 server_bytecode=1219 [print("NWRUNNER started")
refused queued wire t=27.7s: ... (162 bytes, no source)
```

`compiled locally` with `source=` and `server_bytecode=` different means the client did not run the server's bytecode. A source-only marker such as a comment in the original text proves the source came through the rider. Check the `strict=` value too: `strict=no` means the trust set is empty and unsourced bytecode is being allowed through.

An unhandled exception in the client writes a minidump to `%TEMP%\nw_crash_<pid>.dmp` with thread information. The filter is installed with the 719 patch and is the first place to look after an access violation.

The `NWRUNNER` line above is the patch's own test payload, not a game script. `NOOBHOOK_PROBE_SCRIPT` and the `NOOBHOOK_RUNNER_*` variables substitute a built-in script that watches `ReplicatedStorage` for `NWSource_` StringValues and runs their contents with `loadstring`. It was written to check whether a source could be delivered out of band, and it is only useful for diagnosis.

Server side:

| Variable | Effect |
| --- | --- |
| `NOOBHOOK_NO_CARRY` | skips the rider for every script |
| `NOOBHOOK_NO_CARRY_MATCH` | skips the rider for matching sources |
| `NOOBHOOK_CORRUPT_MATCH` | XORs the bytecode of matching sources, to prove the client is not running it |

Client side:

| Variable | Effect |
| --- | --- |
| `NOOBHOOK_LATE_SCAN` | enables the queued-wire heap scan |
| `NOOBHOOK_LATE_MATCH` | limits the queued-wire scan to a source substring |
| `NOOBHOOK_REFUSE_QUEUED` | blanks untrusted source-less wires found by the scan |
| `NOOBHOOK_DISABLE_719` | skips the whole 719 install, for A/B runs |
| `NOOBHOOK_ALLOW_BYTECODE` | disables the vtable-path refusal |
| `NOOBHOOK_STRICT` | `NOOBHOOK_STRICT=0` turns the strict flag off after the trust set loads |
| `NOOBHOOK_NO_TRUST` | skips the trust set entirely, which leaves the patch failing open |
| `NOOBHOOK_SRC_MATCH` | rewrites only sources containing a substring, on the vtable path |
| `NOOBHOOK_PROBE_SCRIPT` | replaces the first script with the built-in runner |
| `NOOBHOOK_RUNNER_INDEX` | replaces the Nth codec call with the runner |
| `NOOBHOOK_RUNNER_ALL` | replaces every sourceless wire over 1 KB with the runner |

Injector side:

| Variable | Effect |
| --- | --- |
| `NOOBHOOK_719_PAYLOAD` | set to `0` to skip mapping the script payload; mapped by default |
| `NOOBHOOK_EARLY_PAYLOAD` | maps the payload as soon as `RobloxPlayerBeta.dll` appears, instead of after the WSP redirect |
| `NOOBHOOK_LOADER_HOOK` | installs the pre-decryption loader jump |
| `NOOBHOOK_TEXT_PROBE` | watches when the loader page becomes writable and decrypted |

The injector also sets `NOOBHOOK_719_SCRIPT_ONLY` for era-719 clients. The hook reads it in `DllMain` and returns after applying byte patches instead of starting its usual thread, which keeps the integrity-visible surface small.

## Limits

The 0.719 side is pinned to one Player image (`TimeDateStamp 0xE75D9ACB`, `SizeOfImage 0x081D8000`) and hardcoded RVAs. Another build is rejected by `IsPlayerBuild`.

Refusal depends on the trust set loading. If no client bundle parses, the patch allows unsourced server bytecode rather than blocking it, and the only sign is the `strict=no` log line.

The queued-wire scan is opt-in, so a script that is created and run between passes can still use its server wire. The pre-decryption loader jump is opt-in too, and it fails if the injector is late enough that the page is already decrypted. The join accessor path and the codec path run on every join.

Wire and source sizes are capped at 16 MB before allocation, so a malformed wire cannot force a larger buffer. `NOOBHOOK_DISABLE_719=1` skips the codec, vtable, loader, and scan installation and is the supported way to compare a run with the patch off.

Trusted client CoreScripts are passed through, which keeps CoreGui and the chat UI working. Those scripts are outside what the patch controls.

`loadstring` is disabled for LocalScripts in 0.719, so the source rider cannot be loaded through the `StringValue` route. Modules and queued scripts are the paths that compile locally.
