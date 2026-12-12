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

Peers expose their listings at `/fed/v1/workshop`, `/fed/v1/workshop/item`, `/fed/v1/workshop/thumbnail`, and accept signed remote comments at `POST /fed/v1/workshop/comment`. `fed.AggregatePeerWorkshop` merges peer listings when `AllowWorkshop` is on for that peer, and the desktop Workshop tab (`QtGui/OnlineWindow/WorkshopPage.cpp`) can filter between local, federated, and all submissions.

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

Volunteer hosting is pull-based. An emulator opts in with `emu.volunteer.enabled` and lists the master URLs it trusts in `emu.volunteer.masters` (matching accounts saved in `MasterKeychain`). Every four seconds `VolunteerManager` posts its capacity, installed server eras, HTTP port, and HTTPS port to `POST /v1/volunteer/register`, then polls `GET /v1/volunteer/poll` for assigned jobs.

When a player clicks Play, the client posts to `POST /v1/workshop/play`:

1. Unless `PrivateServer` is true, the master looks for an already-running volunteer server for the same `(Hash, PlaceId, EngineDate)` with open player slots, preferring matching regions and verified hosts.
2. Otherwise it picks an eligible volunteer, reserves a slot, and creates a `pending` job. The client polls `GET /v1/workshop/play-status?job=<jobId>` until the server is `ready` or fails.
3. On the volunteer side, `VolunteerManager::AcceptJob` checks its local quotas (`emu.volunteer.max_concurrent_servers`, `emu.volunteer.max_db_size_mb`), server engine availability, `emu.volunteer.trust_mode` (`master_only`, `verified_only`, or `federated`), `emu.volunteer.allowed_uploaders`, and required plugins.
4. It reconstructs the `nw-workshop1` canonical string from the job fields, verifies the Ed25519 signature against the pinned key, downloads the `.nwdb` into `<userdata>/cache/volunteer/`, and verifies its SHA-256 hash.
5. It mounts the `.nwdb` read-only with a non-user `MountInfo` so it never enters `databases.mounted` or takes index 0, starts the game server, and reports `ready` with its game port.
6. Once the server has zero players for `emu.volunteer.idle_shutdown_secs` (180 seconds by default, `0` disables), `VolunteerManager` stops the server, unmounts and frees the database if no other job uses it, and reports `stopped`.

The master hands the volunteer's HTTPS port (`emu.https_port`) back to the player so `JoinPlace` connects over HTTPS. The loading dialog displays the volunteer's `HostIdentity` and whether the account holds `volunteer.verified`, along with a reminder that DataStore saves on volunteer servers are temporary.

# Registry keys
| Key | Default | Meaning |
| --- | --- | --- |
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
