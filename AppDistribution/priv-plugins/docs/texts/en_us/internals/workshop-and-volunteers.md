# Workshop and volunteer hosting
Master servers host `.nwdb` databases and `.nwp` plugins in the Workshop (`AppDistribution/priv-plugins/master-server/src/api/workshop/`). Submissions carry a version number, a SHA-256 content hash, optional `EngineDate` and `PlaceId` metadata, and an Ed25519 `ManifestSignature`.

Compatibility dates are optional UTC dates. A Workshop override takes priority over the archived place date, universe date, last update and creation date, in that order. The host picks the earliest installed server built on or after that date, falling back to its newest dated build. Older version pins are ignored. The active server reports its actual build for player selection. Browser joins through a master require its WebClient and an announced emulator HTTP endpoint.

# Signed manifests and federated workshop
Whenever a submission is uploaded or updated through `/v1/workshop/end-upload`, the master signs the canonical string:

```
nw-workshop1
<id>
<version>
<hash>
<sizeBytes>
date:<UTC Unix seconds>
<placeId>
```

Empty strings stand in for missing `EngineDate` or `placeId` values. `GET /v1/workshop/manifest?id=<id>` returns the metadata, signature, and the master's `PublicKey` so clients and volunteer hosts can verify both the manifest and the downloaded bytes before mounting anything.

Peers expose their listings at `/fed/v1/workshop`, `/fed/v1/workshop/item`, `/fed/v1/workshop/thumbnail`, `/fed/v1/workshop/game` and `/fed/v1/workshop/image`, and accept signed remote comments at `POST /fed/v1/workshop/comment`. `fed.AggregatePeerWorkshop` merges peer listings when `AllowWorkshop` is on for that peer, and the desktop Workshop tab (`QtGui/OnlineWindow/WorkshopPage.cpp`) can filter between local, federated, and all submissions.

# Comments
Workshop comments live in `WorkshopComment` on the master that hosts the submission. A reply stores the top-level comment it belongs under in `ParentId`. Replying to a reply files it under the same top-level comment, so threads are one level deep. Deleting a comment deletes its replies.

A peer's comment is signed over `workshop-comment`, the submission ID and the body. A reply is signed over `workshop-comment-reply`, the submission ID, the parent ID and the body, so a relay can't move it under a different comment. Masters that predate replies still accept top-level comments but reject replies.

# Games directory
The Games tab (`/games`) lists playable Workshop databases: submissions with a `PlaceId`, from this master and from peers with `AllowWorkshop`. When a peer republishes a file this master already has, the master shows its own copy. `AppDistribution/priv-plugins/master-server/lua/games.lua` builds the list.

## Place hashes
A game is matched to the hosts running it by its place hash: the SHA-256 of the root place's latest version, which every `.nwdb` already stores in `AssetData.DataHash`. Saving DataStores doesn't change it and editing the place does, so a modified copy that keeps the original `PlaceId` stays a separate game. A hash of the whole file wouldn't work, because subscribed databases are mounted read-write and change as soon as a game saves.

- Emulators send `PlaceHash` for each game in `POST /v1/emu-games`.
- The master keeps each upload's place hash in `WorkshopSubmission.PlaceHash`. It reads the hash from the stored file (opened read-only, so the signed bytes never change) when an upload finishes, when the file or `PlaceId` changes, and the first time an older submission is listed. `NULL` means the hash hasn't been read yet, and `''` means the file has no such place.
- Peers include `PlaceHash` in their Workshop listings.

## Game pages
A game's page is `/games/<placeId>/<name>`. It uses the same template as the emulator's game page (`http-base/src/game_preview.lhp`), fed with data that `http-base/lua/game_view.lua` reads from the uploaded `.nwdb`. For a peer's game the master fetches that data from `/fed/v1/workshop/game` and keeps only known fields with the expected types. Images inside the database come from `/v1/workshop/game-image`, which proxies them from the peer for a peer's game.

The URL adds `?submission=<id>` when two local games share a `PlaceId`, and `?origin=<domain>&submission=<id>` for a peer's game. Without either, the newest local game with that `PlaceId` opens, and the master's own mounted place is the fallback. Votes and comments on a game page are keyed to the submission (`Workshop`, or `Workshop@<domain>` for a peer's), not to the universe.

The desktop Online window lists the same games under Games (`QtGui/OnlineWindow/GamesPage.cpp`) from `GET /v1/games/list`.

## Server-only listings
A closed-source game can have a Games page without its file being uploaded. On the Servers page, a game a signed-in emulator advertises with no matching Workshop game gets a List on Games link for that emulator's account. `POST /v1/workshop/list-server` checks that the emulator is advertising that place right now under the same account, then stores a submission with `ServerOnly = 1`, an empty `Hash`, and the advertised `PlaceHash`. Listing again after the place changes updates the existing listing to the new hash.

A server-only game is only playable on a live host. The manifest and download endpoints return 404 for it, volunteers never receive it, and its page shows Offline when no host is running it. Uploading a file to the listing turns it into a normal submission.

# Workshop URI links
`Application::HandleLaunchUrl` in `QtGui/Application.cpp` handles three workshop link forms alongside `noobwarrior://join`:

| Link | Behavior |
| --- | --- |
| `noobwarrior://play/<id>@<domain>` | Requests a volunteer server from `<domain>` and joins it. Offers Play Solo if no volunteer is available. |
| `noobwarrior://play-solo/<id>@<domain>` | Downloads the `.nwdb` into the solo cache, mounts it read-only, starts a local game server, and joins it. |
| `noobwarrior://subscribe/<id>@<domain>` | Downloads the item into `databases/` (or `plugins/` for plugins), mounts databases persistently, and records the subscription. |

Any of the three links may include `?hash=<sha256>`. Before downloading from an unfamiliar master, the app fetches `/fed/v1/info` and `/v1/workshop/manifest`, checks that the domain and key match, asks the user to trust and pin the master's key in `MasterServerStore`, verifies the Ed25519 manifest signature, and checks the downloaded file's SHA-256 hash before moving it into place.

Subscribed items are recorded in `<userdata>/workshop_subscriptions.luau` as a `snake_case` Luau table read in an empty environment and written atomically through a `.tmp` file. Play Solo downloads live under `<userdata>/cache/workshop_solo/` and are pruned by `workshop.solo_cache_max_mb` (4096 MB by default) so trying games does not clutter `databases/`.

# Volunteer hosting
Players who do not want to self-host can play a workshop database on a consenting volunteer's emulator. The master side lives in `AppDistribution/priv-plugins/master-server/lua/volunteer.lua` and `/v1/volunteer/*`; the emulator side lives in `Core/Source/HttpServer/Emulator/VolunteerManager.cpp`.

Volunteer hosting is pull-based. An emulator opts in with `emu.volunteer.enabled` and lists the master URLs it trusts in `emu.volunteer.masters` (matching accounts saved in `MasterKeychain`). Every four seconds `VolunteerManager` posts its capacity, installed server eras, HTTP port, HTTPS port (or the host and port from `emu.public_url` when set), the SHA-256 of up to 64 `.nwdb` files in its cache (`CachedHashes`) and the place IDs it is running (`RunningPlaceIds`) to `POST /v1/volunteer/register`, then polls `GET /v1/volunteer/poll` for assigned jobs.

When choosing a volunteer, the master scores hosts by free slots, +1000 for a matching region, +500 for a verified host when the player prefers one, and +700 when the host already has the file cached. It skips a host that is running the job's `PlaceId`, or that the master has just given another job for that `PlaceId`, because an emulator can't run two places with the same ID at once.

When a player clicks Play, the client posts to `POST /v1/workshop/play`:

1. Unless `PrivateServer` or `RequireVerified` is set, the master looks for a community host advertising the game's place hash with room under the submission's `MaxPlayers`. It picks the fullest one, preferring this master's hosts over peers', and answers `ready` with `Source = "community"` and `GamePort = 0`, so the client joins through the host's emulator and lets it choose the server. A server-only game stops here with `no_servers_online` when no host has room.
2. Otherwise, unless `PrivateServer` is true, the master looks for an already-running volunteer server for the same `(Hash, PlaceId, EngineDate)` with open player slots, preferring matching regions and verified hosts.
3. Otherwise it picks an eligible volunteer, reserves a slot, and creates a `pending` job. The client polls `GET /v1/workshop/play-status?job=<jobId>` until the server is `ready` or fails.
4. On the volunteer side, `VolunteerManager::AcceptJob` checks its local quotas (`emu.volunteer.max_concurrent_servers`, `emu.volunteer.max_db_size_mb`), server engine availability, `emu.volunteer.trust_mode` (`master_only`, `verified_only`, or `federated`), `emu.volunteer.allowed_uploaders`, and required plugins.
5. It reconstructs the `nw-workshop1` canonical string from the job fields, verifies the Ed25519 signature against the pinned key, downloads the `.nwdb` into `<userdata>/cache/volunteer/`, and verifies its SHA-256 hash.
6. It mounts the `.nwdb` read-only with a non-user `MountInfo` so it never enters `databases.mounted` or takes index 0, starts the game server, and reports `ready` with its game port.
7. Once the server has zero players for `emu.volunteer.idle_shutdown_secs` (180 seconds by default, `0` disables), `VolunteerManager` stops the server, unmounts and frees the database if no other job uses it, and reports `stopped`.

In the desktop settings, the Server Emulator page keeps the two hosting roles apart in its Hosting for others section. List my hosted games publicly (`emu.master.announce`) lists the databases the user mounted and never downloads anything. Volunteer to host Workshop games on demand (`emu.volunteer.enabled`) lets the masters in `emu.volunteer.masters` send it signed Workshop games to run.

The master hands the volunteer's HTTPS port (`emu.https_port`) back to the player so `JoinPlace` connects over HTTPS. The loading dialog displays the volunteer's `HostIdentity` and whether the account holds `volunteer.verified`, along with a reminder that DataStore saves on volunteer servers are temporary.

# Registry keys
| Key | Default | Meaning |
| --- | --- | --- |
| `emu.master.announce` | `false` | Lists this emulator's mounted games and running servers on the master in `emu.auth.master`. |
| `emu.public_url` | `""` | Public web/API URL advertised to master servers when behind a reverse proxy or tunnel (for example `https://emu.example.com`). |
| `emu.volunteer.enabled` | `false` | Opts this emulator into polling for volunteer jobs. |
| `emu.volunteer.masters` | `{}` | Master base URLs allowed to assign jobs to this host. |
| `emu.volunteer.trust_mode` | `"master_only"` | `master_only`, `verified_only`, or `federated`. |
| `emu.volunteer.allowed_uploaders` | `{}` | Optional allowlist of `user@domain` uploaders. |
| `emu.volunteer.max_concurrent_servers` | `2` | Maximum simultaneous volunteer game servers. |
| `emu.volunteer.max_db_size_mb` | `512` | Largest `.nwdb` this volunteer will download. |
| `emu.volunteer.cache_max_mb` | `4096` | Disk cap for `<userdata>/cache/volunteer/`. |
| `emu.volunteer.idle_shutdown_secs` | `180` | Seconds an empty volunteer server stays up (`0` disables). |
| `emu.volunteer.region` | `""` | Optional region tag used for matchmaking. |
| `workshop.solo_cache_max_mb` | `4096` | Disk cap for `<userdata>/cache/workshop_solo/`. |
| `workshop.volunteer_preference` | `"verified_first"` | `verified_first`, `verified_only`, or `any`. |
