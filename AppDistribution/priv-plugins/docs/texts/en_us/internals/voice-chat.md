# Voice chat
Voice works in three engine versions, and they signal in two different ways. In 0.719, and in the Android client hosted by Studio 0.749, the Player sends its voice handshake to the game server as `VoiceChatService` remote events, so the bridge has to live inside the server, which for a Team Test is Studio. In 0.574 the Player never involves the game server: it calls a voice web API itself and gets the results back as realtime notifications, so the emulator answers it.

Both versions send audio the same way, over WebRTC, through one shared selective forwarding unit.

| | 0.719 | 0.574 |
|---|---|---|
| Who signals | Game server, through `VoiceChatService` remote events | Player, over HTTP |
| Where noobWarrior answers | `Hook/LocalRcc/VoiceChat719.cpp`, inside Studio | `VoiceCallHandler` in Core |
| Async replies | Remote events back to the Player | `UserNotificationHub` over classic SignalR |
| Subscriptions | The server offers every other Player automatically | The Player asks for the feeds it wants |
| SFU | `VoiceSfu`, automatic mode | `VoiceSfu`, client-driven mode |

# The SFU
`VoiceSfu/` is a small library with no engine code in it. It builds into the LocalRcc sidecar with MSVC and Mbed TLS, and into Core with MinGW and OpenSSL. Both link the same pinned libdatachannel. Core hands libdatachannel its existing libjuice target through `Core/CMake/FindLibJuice.cmake`, because the TURN relay already links that exact commit and two copies would collide at link time.

Each participant has one publishing peer, which receives its microphone, and one subscription peer, which carries one send-only audio track per remote speaker. Packets arriving on a publisher are copied to every subscription route that names it. RTCP from a subscriber goes back to the publisher, and the `sdes:mid` header extension is rewritten when the subscriber's mid differs from the publisher's.

`Sdp.h` holds the pure helpers, which `UnitTest/VoiceSfuSdpTest.cpp` covers:

- `EchoAudioSsrcIntoAnswer` copies the offer's `a=ssrc` into libdatachannel's answer. Both clients read the publisher's SSRC from the answer, and libdatachannel leaves it out.
- `BuildSubscriptionTrack` builds a forwarded track from the publisher's own offer, so the subscriber is offered exactly the codec setup it will receive.
- `ParseCandidateList` accepts both clients' ICE candidate envelopes.

Engine-specific delivery sits behind `VoiceSfu::Signaling`. The SFU calls it when a publisher connects or first sends media, when a subscription needs an offer (automatic mode only), and when a subscription answer is applied. Callbacks run on libdatachannel threads, never with the SFU's lock held.

Peers are retired rather than freed while the SFU lives, since callbacks may still be running. The 0.719 bridge never destroys its SFU at all, because closing peers from a DLL destructor deadlocks on the Windows loader lock.

`Options::AutomaticSubscriptions` picks the topology. When it's on, a new publisher is offered to everyone and everyone is offered to it. When it's off, nothing happens until the caller asks through `AddSources` and `RemoveSources`, which return the offer instead of signaling it.

# 0.719
The bridge loads only into the exact 0.719 Studio and only for Team Test. It is split three ways:

- `VoiceEngine719.cpp` is the engine ABI: remote-event descriptor addresses, the 80-byte `Reflection::Variant` layout, Studio's own SDP codec (offers and answers travel as `"pro"` plus a compressed protobuf), and reading the joining Player's UserId from the replicator.
- `VoiceCoreClient.cpp` asks the host's Core for the universe's voice setting and for short-lived TURN credentials, falling back to a LAN address.
- `VoiceChat719.cpp` installs three hooks and answers events.

The hooks:

1. `ConfigureWithoutRun` fills the two hidden "voice enabled for universe/place on RCC" settings, which Studio's Team Test launch leaves false, from Core's `/v2/rccsettings/universe`.
2. A run-mode check that would otherwise refuse voice in Studio is overridden for that one caller only.
3. `VoiceChatService::processRemoteEvent` sees every voice event the Player sends. It answers capability events with `JoinedVoice`, TURN requests with `UserTurnAuth`, and publishing offers by accepting them into the SFU. Replies go out before the engine's own handler runs, because that handler can consume the sender's target state.

Outgoing events are built with `EventArguments`, which places MSVC `std::string` values straight into Variant payloads and cleans them up when it goes out of scope.

# 0.749
The same bridge runs in Studio 0.749, which hosts Team Tests for the Android client. The events, their arguments and the 80-byte Variant are unchanged, so `VoiceEngine719.cpp` keeps one ABI table per build and picks it from the Studio fingerprint. Every address in the 0.749 table was found again by comparing the two binaries:

- Event descriptors come from each event's static initializer, which loads the event name and then the descriptor.
- `processRemoteEvent` is slot 2 of `VoiceChatService`'s vtable in both builds. It is hooked by address, because 0.749 compiled it too differently for the 0.719 pattern.
- The Variant types, SDP codec and storage helpers were matched through callers that reference the same strings in both builds.
- The Player's UserId moved to `0x360` and its biased copy to `0x4a0`, with a new bias of `0x3f01bd9c`. The remote Player pointer moved to `0x5c80` and the sender context to `0x120`.
- `ConfigureWithoutRun` still matches the 0.719 pattern and keeps the settings bytes at `0x110` and `0x111`. Only the gate moved; the profile names it by address.

Newer clients also ask `voice.roblox.com/v4/turn/all-regions/` for TURN servers to ping. `VoiceChatHandler` answers with the local relay. Credentials still come from the game server through `UserTurnAuth`.

The 0.749 game server also checks every pair of players with `/user-blocking-api/v1/users/rcc/get-user-blocking-data` before letting them use text or voice chat together. When the request fails it retries more than a hundred times a second, and each player sees the others as blocked. The emulator answers with complete, empty block lists. `AccessManagementHandler` grants the chat and age checks the server makes on the access-management API.

# 0.574
The 0.574 voice client was recovered from `VoiceChatSession` in Studio 0.574.0.5740446. The x86 Players are packed, but Studio carries the same client code unpacked.

## Notifications
`LegacySignalRHandler` serves classic ASP.NET SignalR on `/signalr/*` and `/notifications/*`: negotiate, the WebSocket connect, start, abort and ping, plus keep-alives. Voice results arrive as `UserNotificationHub.notification("VoiceNotifications", detail, sequence)`, where `detail` is a JSON string:

```
{"type": "PublishingInitiated", "sessionId": "...", "channelId": "...", "sdpAnswer": "..."}
```

The client picks the call by `sessionId`, which it generates itself. That is why every connection of a user can safely get every one of that user's notifications.

| `type` | Extra fields | What the client does |
|---|---|---|
| `JoinedVoiceCall` | | Adopts `channelId`, fetches TURN, starts publishing |
| `PublishingInitiated` | `sdpAnswer` or `failure` | Applies the answer |
| `PublishingCompleted` | | Counts as joined, fetches the roster |
| `ParticipantsJoined`, `ParticipantsLeft` | | Fetches the roster |
| `ParticipantMuted`, `ParticipantActive` | | Fetches the roster |
| `MuteCompleted`, `UnmuteCompleted` | | Updates its own mute state |
| `SubscriptionsAddInitiated` | `users`, `sdpOffer`, `partial` or `failure` | Answers through `add/complete` |
| `SubscriptionsAddCompleted` | `failure` (optional) | Finishes the add |
| `SubscriptionsRemoveInitiated` | `removedUsers`, `sdpOffer`, `empty` or `failure` | Answers through `remove/complete` |
| `SubscriptionsRemoveCompleted` | `failure` (optional) | Finishes the removal |

Core sends `PublishingCompleted` when the publishing peer connects, not on first audio, because a Player that joins muted never sends any.

Each entry in `users` and `removedUsers` ties a user to a track of the offer. The client reads the mid from `mids[0]` or from `tracks[].mid` depending on `DFFlagVoiceChatMultistreamSignalRFormatUpdate`, so Core sends both:

```
{"userId": 1, "feedReferenceId": 3, "mids": ["0"], "tracks": [{"type": "audio", "mid": "0"}]}
```

## Requests
All bodies are JSON and carry the client's `sessionId` and, after joining, the `channelId`.

| Request | Body | Reply |
|---|---|---|
| `POST /v1/calls/join` | `type: "group"`, `callReferenceId` | `200`, then `JoinedVoiceCall` |
| `GET /v1/turn/auth` | | `username`, `password`, `uris`, `ttl` |
| `POST /v1/calls/publish/start` | `offerSdp`, `isMuted` | `200`, then `PublishingInitiated` |
| `POST /v1/calls/publish/trickle` | `candidates[]` | `200` |
| `POST /v1/calls/publish/pause`, `/resume` | | `200`, then `MuteCompleted` or `UnmuteCompleted` |
| `GET /v1/calls/{channelId}/users` | | `publishers[]` of `userId`, `feedReferenceId`, `isMuted` |
| `POST /v3/calls/subscriptions/add/start` | `subscribedUsers[]` of `userId`, `feedReferenceId` | `200`, then `SubscriptionsAddInitiated` |
| `POST /v3/calls/subscriptions/add/complete` | `sdpAnswer`, `muteUsers` | `200`, then `SubscriptionsAddCompleted` |
| `POST /v3/calls/subscriptions/remove/start` | `subscribedUsers[]` | `200`, then `SubscriptionsRemoveInitiated` |
| `POST /v3/calls/subscriptions/remove/complete` | `sdpAnswer` | `200`, then `SubscriptionsRemoveCompleted` |
| `POST /v3/calls/subscriptions/trickle` | `candidates[]` | `200` |
| `POST /v1/calls/leave` | | `200` |

A participant's `feedReferenceId` is its SFU key, which is how `add/start` finds the publisher it names.

The client also has an older one-peer-per-feed path under `/v1/calls/subscriptions/`. `FFlagVoiceChatMultistreamSubscriptionsV3` chooses between the two, and Core serves it `True` from both desktop settings endpoints, so only the `/v3/` path is implemented.

ICE gathering blocks for seconds, and every server in the process shares one event loop. So `VoiceCallHandler` replies to each request at once and queues the SFU work on its own worker thread, which runs jobs in request order. The result reaches the Player later as a notification.

# Testing
`UnitTest/VoiceSfuTest.cpp` drives the SFU with real libdatachannel peers standing in for Players. One test publishes two clients, subscribes one to the other, checks that RTP arrives with the right SSRC and stops after removal. The other checks that automatic mode offers each publisher to the other. Expect about 13 seconds, since the peers really connect.

You can check the 0.574 HTTP and SignalR flow without a Player: join, publish a hand-written offer, and watch the notifications arrive on a classic SignalR WebSocket.

# Limits
- In 0.574, voice requests go to the emulator the Player is attached to. They are not forwarded through a remote-join proxy layer, and SignalR can't be, so 0.574 voice only works for Players on the hosting emulator, which covers a Team Test on one machine.
- 0.574 Players tell each other apart by UserId. Players sharing one identity, such as several Players with authentication off, see each other as themselves.
- A removed subscription track keeps its media section until the peer closes. Forwarding to it stops, but its mid is not reused.
