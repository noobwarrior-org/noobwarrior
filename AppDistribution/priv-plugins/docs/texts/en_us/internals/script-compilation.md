# Script replication

Roblox servers send LocalScripts and ModuleScripts as compiled Luau bytecode. noobWarrior carries the script's source beside that bytecode so the client can compile the script itself. The two supported Player eras do this differently because the client's script loader is reachable in different ways.

In those eras the wire always contains bytecode. The server compiles the script and sends that bytecode, then appends the source as a rider. The client replaces the server bytecode with its own compiled output. A script that arrives without a source is refused unless its bytecode is in the client's trust set; see [Trust and CoreScripts](#trust-and-corescripts).

## Why does noobWarrior do this?

Roblox has historically had a problem where exploiters steal programmers' code by modifying the client to dump the source code of LocalScripts.

Since 2014, Roblox has alleviated this problem by instead compiling LocalScript source code on the server instead of passing the human-readable form to the client.

This poses a problem, however. It is notoriously hard to verify that Lua bytecode is safe. Maliciously crafted bytecode can easily break the Lua sandbox and execute commands on your machine. When paired with a server that sends bytecode and a client that blindly trusts it, you can achieve remote code execution.

This will never be officially patched by Roblox because they never intended for people to connect to self-hosted servers that could potentially send malicious code. It does not benefit them to fix such an issue; Roblox always assumes that their servers are running on their own hardware. And at the end of the day, all of the trust is put in Roblox. So, we have to patch it ourselves.

[You can read more on this topic here.](https://my-thos.github.io/the-end-of-the-launcher/)

## The source rider

`Hook/SourceCarrier.h` defines the rider. After `Luau::compile`, the payload looks like this:

```
+--------------------------+---------------------------+-------------------+--------+
| Luau bytecode            | source text               | u32 sourceLen     | "NWS1" |
+--------------------------+---------------------------+-------------------+--------+
```

| Field | Size | Meaning |
| --- | --- | --- |
| bytecode | variable | compiled Luau bytecode, opcode encoding depends on the era |
| source | `sourceLen` | the exact UTF-8 source text |
| sourceLen | 4 bytes | little-endian `uint32`, source length only |
| magic | 4 bytes | ASCII `NWS1` |

`SourceCarrier::Append` writes the source and the `u32 + NWS1` footer. `SourceCarrier::Extract` reads them back by looking for `NWS1` at the end of the payload.

The rider travels inside an RSB1 container: `RSB1`, a `uint32`, then the payload, XOR-obfuscated with a key derived from `XXH32(plain, 42)`. On the server the payload is zstd-compressed and the size is its uncompressed length. The 0.574 Player's own replacements set the size to zero and store the payload uncompressed, which its loader also accepts.

## Shared pieces

| File | Role |
| --- | --- |
| `Hook/SourceCarrier.h` | rider format, append and extract |
| `Hook/Patch/CarryScriptSource.cpp` | 0.463 RCC server-side rider |
| `Hook/Patch/CompileReplicatedScripts.cpp` | 0.463/0.574 Player compiler, trust set and refusal |
| `Hook/LocalRcc/LocalRcc.cpp` | 0.574/0.749 server-side compiler and rider |

## 0.463

The server is `RCCService.exe` (x86). `Hook/Patch/CarryScriptSource.cpp` hooks `Luau::compile` with MinHook and also resolves the bytecode string's append method. When compilation returns, it builds the `NWS1` rider and appends it to the bytecode string. The RCC's normal serializer wraps the result in RSB1, so the rider survives transport without extra work.

The client is the 32-bit Player. `Hook/Patch/CompileReplicatedScripts.cpp` matches the 0.463 Luau loader prologue, creates a MinHook detour, and passes every script load through `Rewrite`:

1. `MsvcString::View` on the loader's blob argument.
2. `Rsb1Decode`, which handles the 0.463 form (`RSB1`, `uint32` raw size, zstd payload).
3. `SourceCarrier::Extract` to find the rider.
4. `NoobLuauCompile` from `noobhook_x86_luau_0463.dll`.
5. `Rsb1Encode` with the 0.463 form and a fake MSVC string handed to the original loader.

When the payload has no rider, the client hashes the raw bytecode with XXH3 and checks the trust set built from `DataModelPatch.rbxm`, which it looks for under `content\models\DataModelPatch\` and then `ExtraContent\models\DataModelPatch\`. A trusted blob passes through untouched. Anything else gets a refusal payload, an RSB1 string whose content starts with a NUL byte followed by a reason such as `noobWarrior: refused server bytecode that carries no source`. The loader turns that into a script error.

## 0.574

The server side is `noobhook_x86-64_localrcc_0574.dll`, built from the same `Hook/LocalRcc/LocalRcc.cpp` with `NOOBWARRIOR_LOCALRCC_LUAU_VERSION=0.574`. That build sets `NOOBWARRIOR_LOCALRCC_LEGACY_LUAU_ENCODER=1` and expects bytecode version 3. `LuaVM::compile` is hooked, the source rider is appended, and the payload is wrapped in RSB1 with zstd.

The client path is the same `CompileReplicatedScripts.cpp` file, but it matches the 0.574 loader prologue and loads `noobhook_x86_luau_0574.dll`. `Load574Hook` is a naked thunk because the loader takes a fourth `env` argument that the 0.463 entry point does not have.

Replacements for 0.574 use the uncompressed RSB1 form: `RSB1`, four zero bytes, then the raw bytecode. The client's `Rsb1Encode` writes that form because it is what the 0.574 loader accepts. The decoder still accepts the zstd form from the server.

## 0.749

The 0.749 server side is `noobhook_x86-64_localrcc_0749.dll`, built from the same `Hook/LocalRcc/LocalRcc.cpp` with `NOOBWARRIOR_LOCALRCC_LUAU_VERSION=0.749`. It expects bytecode version 6 and encodes the wire opcodes with the same `op * 227` multiplier as 0.574. Upstream Luau has no 0.749 tag, so this build pins the upstream Luau `0.719` release tag. That is a Luau release tag, not Roblox 0.719 support: it still exposes `BytecodeEncoder` and emits bytecode version 6. `LuaVM::compile` is hooked, the source rider is appended, and the payload is wrapped in RSB1 with zstd.

There is no 0.749 Player-side rewriter. `CompileReplicatedScripts.cpp` installs only for the 0.463 and 0.574 Players. The 0.749 sidecar exists so Studio's Team Test server produces the same rider-wrapped wire as the other eras.

## Trust and CoreScripts

`CompileReplicatedScripts.cpp` builds the trust set from `DataModelPatch.rbxm`, looking under `content\models\DataModelPatch\` and then `ExtraContent\models\DataModelPatch\`. It stores an XXH3 hash for every bytecode blob inside the bundle's PROP chunks.

A blob in the trust set passes through untouched. Anything else without a rider gets a refusal payload: an RSB1 string whose content starts with a NUL byte followed by a reason such as `noobWarrior: refused server bytecode that carries no source`. The loader turns that into a script error. The check is fail-closed: if `DataModelPatch.rbxm` cannot be read, the trust set is empty and every unsourced blob is still refused.

The trust set is what keeps the client's own CoreScripts from being refused when they reach the loader. It only applies to Players, since the patch does not install in Studio or RCCService.

## Replacement shape

On 0.463 and 0.574 the replacement keeps the source rider:

```
[locally compiled bytecode][original source][u32]["NWS1"]
```

That makes a second pass idempotent: the wire still has a source, so it is compiled again instead of being treated as unsourced server bytecode. The container is RSB1: zstd-compressed with the real size on 0.463, and uncompressed with a zero size on 0.574.

## Comparison

| Era | Server compiler hook | Client interception | Client compiler | Replacement wire |
| --- | --- | --- | --- | --- |
| 0.463 | `CarryScriptSource` on `RCCService.exe` | MinHook on the x86 Luau loader | `noobhook_x86_luau_0463.dll` | RSB1, size, zstd |
| 0.574 | LocalRcc `_0574` sidecar | MinHook on the x86 Luau loader | `noobhook_x86_luau_0574.dll` | RSB1, zero size, raw |
| 0.749 | LocalRcc `_0749` sidecar | none | none | server wire: RSB1, size, zstd with rider |

## Verifying a build

The server logs from LocalRcc:

```
[LocalRcc::compile] Compile OK (bytecode=1219 bytes, version=6)
[LocalRcc::compile] Raw-bytecode RSB1 round-trip OK (bytecode=1219, wire=2209, xxh32=...)
```

The client logs from `CompileReplicatedScripts`:

```
Trusted 15477 local CoreScript bytecode blobs
Compiled <chunk> locally (source 76 bytes, status 0)
Refused bytecode without source (<chunk>, 162 bytes)
```

`Compiled ... locally` means the client did not run the server's bytecode. A source-only marker such as a comment in the original text proves the source came through the rider, since the compiler only runs when `SourceCarrier::Extract` found one. A refusal line means the blob was neither rider-carrying nor trusted.

Server side:

| Variable | Effect |
| --- | --- |
| `NOOBHOOK_NO_CARRY` | skips the rider for every script |
| `NOOBHOOK_NO_CARRY_MATCH` | skips the rider for matching sources |
| `NOOBHOOK_CORRUPT_MATCH` | XORs the bytecode of matching sources, to prove the client is not running it |
| `NOOBHOOK_LOCALRCC_OPCODE_MUL` | overrides the `op * 227` wire opcode multiplier, for a new engine |

Client side:

| Variable | Effect |
| --- | --- |
| `NOOBHOOK_DUMP_DIR` | writes each rewritten script's server wire, local bytecode, source and chunk name to that folder |

## Limits

The Player patches match one loader prologue per era. A Player build that matches neither logs `Unsupported Player build` and its server bytecode is not checked.

Refusal is fail-closed. If `DataModelPatch.rbxm` cannot be read, the trust set is empty and every unsourced server blob is refused.

Wire and source sizes are capped at 16 MB before allocation, so a malformed wire cannot force a larger buffer.

Trusted client CoreScripts are passed through, which keeps CoreGui and the chat UI working. Those scripts are outside what the patch controls.
