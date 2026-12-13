# Chat
Both websites have live chat: direct messages between friends, group chats, and rooms that staff create. A chat bar in the bottom right corner of every page shows it to signed-in users. The same conversations work in the Roblox app through `apis.roblox.com/platform-chat-api`, and DMs and groups can include people from other master servers.

Each site keeps its own chats. The service is `AppDistribution/priv-plugins/http-base/lua/chat.lua`, which both `emu-frontend` and `master-server` route to.

Chat isn't end-to-end encrypted. Moderators on a server can read every conversation stored there, and every conversation shows a warning that says so.

# Settings and permissions
| Key | Default | Meaning |
| --- | --- | --- |
| `emu.chat.enabled` | `true` | Turns chat on for the server. |
| `emu.chat.retention_days` | `0` | Messages older than this are deleted. `0` keeps them forever. |
| `emu.permissions.chat.use` | `1` | Lowest rank that can chat. |
| `emu.permissions.chat.rooms` | `200` | Lowest rank that can create, rename, close and reopen rooms. |
| `emu.permissions.chat.moderate` | `100` | Lowest rank that can read any conversation, delete messages and mute people. |

The base permission is `chat.use` rather than `chat` because registry keys nest. `emu.permissions.chat` can't be a number and a table holding `rooms` at the same time.

# Storage
Chat lives in the core master database. Migration `v32` adds four tables:

- `ChatConversation` holds the kind (`direct`, `group` or `room`), title, description, owner identity and whether a room is closed. `DirectKey` identifies a DM, and `OriginDomain` with `RemoteId` identify a group that another master owns.
- `ChatMember` has one row per member. `UserId` is set for local accounts and `NULL` for people on other masters. `LastReadMessageId` drives unread counts.
- `ChatMessage` stores messages. Deleting one sets `DeletedAt` and `DeletedBy` and keeps the row, so moderators can still see it. `ActionId` is unique and is how federated copies avoid duplicates.
- `ChatMute` has one row per muted account, with an end time and a reason.

`kLatestMigrationName` still says `v31`. Raising it would make every read-only `v31` database fail to open, and that includes every Workshop upload. The chat tables only matter in the writable master database, which is migrated as usual.

Retention runs at most once an hour, when someone sends a message. Messages somebody has reported are kept.

# Identities
People are identified as `name@domain`. On a master the domain is `master.domain`. An emulator without the master plugin uses `local`. Local members are matched by user ID wherever possible, so changing `master.domain` doesn't break older conversations.

# Conversations
A DM can only be started with a friend, and sending in one checks again that the two are still friends. Its `DirectKey` is both identities in lower case, sorted and joined with `|`. Opening a DM with someone you already have one with reopens it.

Group chats can include up to 50 people. Only friends can be added, by anyone in the group. A group without a title shows the first few members' names.

Rooms are made by staff with `chat.rooms`. Anyone with `chat.use` can join an open room, and posting in one joins it. A closed room can't be joined or posted in. Rooms are never shared with other masters.

Messages can be up to 2,000 characters. Each account can send 8 messages every 10 seconds. Muted accounts can't send until their mute ends.

# Website
The chat bar is `http-base/static/js/chat.js` and `chat.css`. `site_footer.lhp` adds it, along with a `data-avatar` URL template for headshots: `/fed/v1/headshot?handle={name}` on a master and `/emu-thumbnail?assetId={id}&type=AvatarHeadShot` on an emulator. People on other masters use their home master's headshot. Groups and rooms show up to four faces inside one circle.

| Endpoint | Use |
| --- | --- |
| `GET /v1/chat/state` | Everything the bar shows on load: conversations, rooms, friends and the warning. |
| `GET /v1/chat/messages?c=<id>&before=<id>` | One page of a conversation, newest last. |
| `POST /v1/chat/action` | Sending, reading, deleting, starting DMs and groups, adding, leaving, renaming, and managing rooms. |
| `GET /v1/chat/socket` | A WebSocket that receives events as they happen. |
| `POST /v1/chat/moderate` | Moderator actions. |

`/v1/chat/action` only takes a JSON body, which a plain cross-site form can't send. The socket only receives. Everything the bar sends goes through `action`.

# Real-time delivery
`Core/Source/Chat/ChatHub.cpp` keeps open sockets by key. Lua pushes a JSON event with `core.ChatPush(key, text)`, and a page opens a socket with `open_chat_socket(key)`. The hub refuses a socket whose `Origin` doesn't match `Host`. It allows 8 sockets per key and 4,096 in total, and closes any socket with more than 1 MB of output waiting.

Website events go to `user:<id>`, and the Roblox app's go to `rbx:user:<id>`. `chat.Push` sends both. The event types are `message`, `deleted`, `members`, `conversation`, `closed`, `read` and `typing`. The chat bar refreshes its list for anything other than a message or a deletion.

# Moderation
The Control Panel's Chat section (`cp_chat.lhp`) needs `chat.moderate`. It lists conversations and shows deleted messages. Opening a DM or group writes `chat.read` to the audit log. Moderators can delete messages, mute an account for a set number of minutes, unmute it, and close or reopen rooms. Each of these is audited too.

Messages can be reported like forum posts. Only members of the conversation can report one, because the report form shows an excerpt. `REPORT_TARGET`'s third argument is the person viewing, and staff pages pass `false`. The report links to the message in the Control Panel.

# Federation
DMs and groups can include people on other masters. `master-server/lua/chat_federation.lua` does this, and `chat.lua` calls it through `_G.NW_CHAT_FEDERATION`. Each master keeps its own copy of a conversation.

A conversation is identified the same way on every master. A DM uses `direct:<DirectKey>`. A group uses `group:<home domain>/<ID on its home master>`, where the home master is the one it was created on.

Everything goes through the outbound queue to `POST /fed/v1/chat`, signed by the sending master like other federated actions. The signed body is `chat`, the type, the conversation key and two values that depend on the type, one per line. There are four types:

- `message` carries the sender's message ID and body. The sender's own master signs it and sends it to every other master with members in the conversation, so no master can send messages as another master's users.
- `delete` removes the sender's own message everywhere. Deletions by moderators stay on their own server.
- `members` is sent by a group's home master whenever members or the title change. It lists every member and replaces the receiver's member list. Only the home master can send it.
- `request` asks the home master to add people, let the sender leave, or rename the group. The home master applies it and sends `members` to everyone.

A receiving master checks a few things before storing anything. In a DM, the sender has to be one of the two identities in the key, and the local account has to be their friend. In a group, the sender has to be a current member. Nobody here gets pulled into a group unless they're friends with someone already in it. Message IDs and action IDs are both remembered, so a retried delivery is stored once.

Peers with `AllowMessaging` turned off can't send chat here, and chat isn't sent to them.

# Roblox app
`http-base/lua/chat_roblox.lua` serves `/platform-chat-api/:version/:action` on the emulator through `http-base/src/api/chat/roblox.lhp`. The field names match what the app's AppChat scripts read. The supported endpoints are:

- `metadata`, `get-conversation-metadata` and `clear-global-unread-count`
- `get-user-conversations`, `get-conversations` and `get-conversation-messages`
- `send-messages`, `mark-conversations` and `update-typing-status`
- `create-conversations`, `update-conversations`, `add-users` and `remove-users`
- `get-chat-moderation-statuses`, `v2/get-modal-sequence`, `get-conversations-participants-metadata` and `record-modal-sequence-response`

When `metadata` reports chat as off, the app shows "Party is not available in your region". That happens when the request has no account behind it.

The app shows a conversation's `name` exactly as given, so every conversation gets the title this viewer would see on the website. `get-modal-sequence` returns the app's own empty value (`modal_variant = "none"` with an empty `modal_layout`), because an empty object crashes the chat screen. Names come from `user-profile-api/v1/user/profiles/get-profiles`, which accepts both `userIds` and the `UserIds` the app sends.

The app gets events through the SignalR hub at `/userhub` (`SignalRCoreHandler.cpp`). The hub finds who connected and forwards their `rbx:user:<id>` pushes as `notification` messages in the `CommunicationChannels` namespace: `MessageCreated`, `ChannelCreated`, `ParticipantsAdded`, `RemovedFromChannel`, `ChannelUpdated`, `ChannelMarkedRead` and `ParticipantTyping`. The app then fetches the details over HTTP.

The app's cookie is often stale. When the app is launched with auth on, `Engine.cpp` gives the Android runtime your cached login for the primary server, as long as it's a valid session on this emulator. If a request from this machine still has no valid session, the chat API uses `core.LaunchUser()`. With auth off that's the local player, and with auth on it's the account the emulator last launched. This only applies when the request has no `Origin` or `Referer` header, which browsers always send cross-site, so a web page can't use it to chat as you. The hub does the same for sockets without an `Origin`.

The app only knows numeric user IDs, so messages from people on other masters appear as system lines like `name@domain: text`. A deleted message stays visible in the app until it reloads the conversation.
