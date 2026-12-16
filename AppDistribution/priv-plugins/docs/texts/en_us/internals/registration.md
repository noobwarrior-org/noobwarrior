# Registration and invites
Both websites make accounts in the same master database, so one setting decides who can register on either: `emu.auth.registration`.

| Value | Who can make an account |
| --- | --- |
| `open` | Anybody. |
| `invite` | People with an unused invite key. |
| `closed` | Nobody. Staff can still add accounts from the shell or the database. |

`lockdown.pause_signups`, the Emergency page's switch, still stops sign-ups whatever the mode.

The emulator makes accounts natively at `/emu/v1/create-account`, and the master server in Luau at `/v1/create-account`. Both check rules and keys with the same C++ in `AuthUtil`: `RegistrationMode()`, `GetRegistrationRules()`, `ValidateRegistration()`, `RecordRegistrationMetadata()`, `CheckInviteKey()` and `UseInviteKey()`. Luau calls them as [GetRegistrationMode](/api/luau/libraries/core/GetRegistrationMode), `GetRegistrationRules`, `ValidateRegistration`, `RecordRegistrationMetadata`, [CheckInviteKey](/api/luau/libraries/core/CheckInviteKey) and [UseInviteKey](/api/luau/libraries/core/UseInviteKey). A failed sign-up goes back to `/register` with the reason and the key it was given.

# Registration rules
Both websites share the rules configured under `emu.registration.*` (editable from the control panel's Registration page):

| Key | Default | Meaning |
| --- | --- | --- |
| `emu.registration.min_age` | `13` | Minimum age in years required to register. `0` disables the age check. |
| `emu.registration.age_verification` | `"checkbox"` | How age is checked: `"checkbox"` (confirmation checkbox), `"dob"` (date of birth picker, not stored), or `"dob_store"` (date of birth picker, stored in `User.BirthDate`). |
| `emu.registration.username_min_length` / `username_max_length` | `3` / `20` | Allowed username length range. |
| `emu.registration.username_pattern` | `"alnum_underscore"` | Allowed characters: `"alnum_underscore"`, `"alnum_dash_underscore"`, or `"any"`. |
| `emu.registration.blocked_usernames` | reserved names | Case-insensitive list of usernames that cannot be registered. |
| `emu.registration.password_min_length` | `8` | Minimum password length. |
| `emu.registration.require_email` | `false` | Requires a valid email address during registration. |
| `emu.registration.require_email_verification` | `false` | Sends an email confirmation link on sign-up when `require_email` is on and outbound email is configured. |
| `emu.registration.tos_enabled` / `tos_version` / `tos_text` | `false` / `1` / template | Terms of Service Markdown document served at `/terms` and required at sign-up. |
| `emu.registration.privacy_enabled` / `privacy_version` / `privacy_text` | `false` / `1` / template | Privacy Policy Markdown document served at `/privacy` and required at sign-up. |
| `emu.registration.rules_enabled` / `rules_text` | `false` / template | Custom server rules rendered on `/register` and required at sign-up. |

`{{site_name}}` in the Markdown templates is replaced with `emu.branding.title`. Accepted versions are stored in `User.TosAcceptedVersion` and `User.PrivacyAcceptedVersion`; bumping `tos_version` or `privacy_version` redirects signed-in users to `/accept-legal` until they accept the updated policy.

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
