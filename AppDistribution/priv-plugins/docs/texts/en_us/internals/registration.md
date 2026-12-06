# Registration and invites
Both websites make accounts in the same master database, so one setting decides who can register on either: `emu.auth.registration`.

| Value | Who can make an account |
| --- | --- |
| `open` | Anybody. |
| `invite` | People with an unused invite key. |
| `closed` | Nobody. Staff can still add accounts from the shell or the database. |

It replaced `emu.auth.allow_registration`, which is only read once to choose its first value. `lockdown.pause_signups`, the Emergency page's switch, still stops sign-ups whatever the mode.

The emulator makes accounts natively at `/emu/v1/create-account`, and the master server in Luau at `/v1/create-account`. Both check keys with the same C++ in `AuthUtil`: `RegistrationMode()`, `CheckInviteKey()` and `UseInviteKey()`. Luau calls them as [GetRegistrationMode](/api/luau/libraries/core/GetRegistrationMode), [CheckInviteKey](/api/luau/libraries/core/CheckInviteKey) and [UseInviteKey](/api/luau/libraries/core/UseInviteKey). A failed sign-up goes back to `/register` with the reason and the key it was given.

# Keys
Keys are 16 characters from an alphabet without look-alikes (no `0`/`O` or `1`/`I`), shown as `ABCD-EFGH-JKMN-PQRS`. Typed keys are compared after `NormalizeInviteKey()` drops everything but letters and digits and makes them upper case. They live in `InviteKey`:

| Column | Meaning |
| --- | --- |
| `Code` | The key, normalized. |
| `CreatedBy` | The account that made it. Empty for keys made without an account. |
| `ExpiresAt` | When it stops working, or empty for never. |
| `UsedBy`, `UsedAt` | The account made with it. A key works once. |
| `Note` | Staff's note, like who the key is for. |

Using a key also sets `User.InvitedBy` to the key's maker, which is what the invite tree is drawn from. A key stops working when its maker is banned or has `User.CanInvite` set to 0, and deleting an account deletes its unused keys.

`InvitedBy`, `CreatedBy` and `UsedBy` aren't foreign keys. `EmuDb::DeleteItem` follows foreign keys when it deletes, so deleting an account would also delete everybody it invited.

# Who can make keys
Players make keys from their Settings page while registration is invite only. They need the `invites.create` permission (rank 1 and up by default) and are held to `emu.invites.*`:

| Key | Default | |
| --- | --- | --- |
| `emu.invites.max_unused` | 3 | Unused keys a player can have at once. |
| `emu.invites.min_account_age_days` | 7 | How old an account must be to invite. |
| `emu.invites.expire_days` | 14 | How long a player's key works. 0 means it doesn't expire. |

Staff with `invites.manage` (rank 100 and up) have no limits and can make up to 20 keys at a time, with a note and any expiry, from the control panel's Invites page.

# The Invites page
The tree starts from each account that invited somebody without being invited itself, 20 to a page, largest branches first. A search finds players on any page and shows only the branches leading to them. Pictures come from `/emu-thumbnail` on the emulator and `/fed/v1/headshot` on the master server, so they follow the profile picture setting.

Staff can take away a player's right to invite, revoke unused keys, and ban a branch: the account and everybody below it, up to 1000 accounts, in the same way `api/moderation/ban.lhp` bans one. Banning a branch needs the `ban` permission too, and accounts whose rank is too high for whoever asks are left alone and listed.
