# Voice chat
Voice chat is supported on modern 0.749 servers (Studio 0.749 Team Test hosting the Android 2.748 client). The Player sends its voice handshake to the game server as `VoiceChatService` remote events, so the bridge lives inside Studio (`Hook/LocalRcc/VoiceChat749.cpp`) and forwards WebRTC audio through a shared selective forwarding unit (`VoiceSfu`).

2023 (0.574) voice chat is not supported.

# The SFU
`VoiceSfu/` is a small library with no engine code in it. It builds into the LocalRcc sidecar with MSVC and Mbed TLS (and is unit-tested in `UnitTest/VoiceSfuTest.cpp` with OpenSSL on Windows and Linux). Both link the same pinned libdatachannel. Core hands libdatachannel its existing libjuice target through `Core/CMake/FindLibJuice.cmake`, because the TURN relay already links that exact commit and two copies would collide at link time.

Each participant has one publishing peer, which receives its microphone, and one subscription peer, which carries one send-only audio track per remote speaker. Packets arriving on a publisher are copied to every subscription route that names it. RTCP from a subscriber goes back to the publisher, and the `sdes:mid` header extension is rewritten when the subscriber's mid differs from the publisher's.

`Sdp.h` holds the pure helpers, which `UnitTest/VoiceSfuSdpTest.cpp` covers:

- `EchoAudioSsrcIntoAnswer` copies the offer's `a=ssrc` into libdatachannel's answer. Clients read the publisher's SSRC from the answer, and libdatachannel leaves it out.
- `BuildSubscriptionTrack` builds a forwarded track from the publisher's own offer, so the subscriber is offered exactly the codec setup it will receive.
- `ParseCandidateList` accepts the client's ICE candidate envelopes.

Engine-specific delivery sits behind `VoiceSfu::Signaling`. The SFU calls it when a publisher connects or first sends media, when a subscription needs an offer (automatic mode), and when a subscription answer is applied. Callbacks run on libdatachannel threads, never with the SFU's lock held.

Peers are retired rather than freed while the SFU lives, since callbacks may still be running. The 0.749 bridge never destroys its SFU at all, because closing peers from a DLL destructor deadlocks on the Windows loader lock.

# 0.749
The bridge loads only into the exact Studio 0.749 and only for Team Test, which hosts the Android client. It is split three ways:

- `VoiceEngine749.cpp` is the engine ABI: remote-event descriptor addresses, the 80-byte `Reflection::Variant` layout, Studio's own SDP codec (offers and answers travel as `"pro"` plus a compressed protobuf), and reading the joining Player's UserId from the replicator.
- `VoiceCoreClient.cpp` asks the host's Core (`/emu/v1/voice/turn-auth` and `/v2/rccsettings/universe`) for the universe's voice setting and short-lived TURN credentials, falling back to a LAN address if Core is unavailable.
- `VoiceChat749.cpp` installs the hooks and answers events.

The ABI table is pinned to the Studio fingerprint, and `VoiceEngine749::Initialize()` refuses any Studio image that is not exact 0.749. Every address was found by comparing the binaries:

- Event descriptors come from each event's static initializer, which loads the event name and then the descriptor.
- `processRemoteEvent` is slot 2 of `VoiceChatService`'s vtable. It is hooked by address at RVA `0x068dd960`.
- The Variant types, SDP codec and storage helpers were matched through callers that reference the same strings.
- The Player's UserId lives at `0x360` and its biased copy at `0x4a0`, with a bias of `0x3f01bd9c`. The remote Player pointer is at `0x5c80` and the sender context at `0x120`.
- `ConfigureWithoutRun` matches a Studio 0.749 pattern and keeps the settings bytes at `0x110` and `0x111`. The run-mode gate is named by a fixed RVA.

The hooks:

1. `ConfigureWithoutRun` fills the two hidden "voice enabled for universe/place on RCC" settings, which Studio's Team Test launch leaves false, from Core's `/v2/rccsettings/universe`.
2. A run-mode check that would otherwise refuse voice in Studio is overridden for that one caller only.
3. `VoiceChatService::processRemoteEvent` sees every voice event the Player sends. It answers capability events with `JoinedVoice`, TURN requests with `UserTurnAuth`, and publishing offers by accepting them into the SFU. Replies go out before the engine's own handler runs, because that handler can consume the sender's target state.

Outgoing events are built with `EventArguments`, which places MSVC `std::string` values straight into Variant payloads and cleans them up when it goes out of scope.

`VoiceRccGates` installs the Studio 0.749 `ConfigureWithoutRun` and context-gate hooks before `VoiceChat749` hooks `processRemoteEvent`.

# TURN credentials and Linux
Core's `VoiceChatHandler` serves `/emu/v1/voice/turn-auth` (loopback-only) and `/v4/turn/all-regions/` for the 0.749 client:

- When hosting in Automatic mode with a master server that provides TURN credentials (such as Cloudflare Realtime TURN or an external `coturn` server), `PeerTunnelHost::GetVoiceCredentials()` flattens and filters those credentials into flat `turn:` URIs (preferring UDP) and returns them to `VoiceChat749` and `/v4/turn/all-regions/`.
- Otherwise, `VoiceChatHandler` runs Core's built-in `StunTurnServer` bound to `0.0.0.0` (so loopback, LAN, and bridge interfaces on Linux and Windows all reach it), falling back to an ephemeral UDP port if port `3478` is busy, and advertising the LAN address when an Automatic room has no master TURN server.

The 0.749 game server also checks every pair of players with `/user-blocking-api/v1/users/rcc/get-user-blocking-data` before letting them use text or voice chat together. When the request fails it retries more than a hundred times a second, and each player sees the others as blocked. The emulator answers with complete, empty block lists. `AccessManagementHandler` grants the chat and age checks the server makes on the access-management API.

# Testing
`UnitTest/VoiceSfuTest.cpp` drives the SFU with real libdatachannel peers standing in for Players. One test publishes two clients, subscribes one to the other, checks that RTP arrives with the right SSRC and stops after removal. The other checks that automatic mode offers each publisher to the other. Expect about 13 seconds, since the peers really connect.

# Limits
- A removed subscription track keeps its media section until the peer closes. Forwarding to it stops, but its mid is not reused.
