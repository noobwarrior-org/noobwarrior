# Avatars
Players' avatars are built in `AvatarAppearance.cpp`, which the avatar endpoints share. What the server allows and what players look like by default come from the `emu.avatar.*` registry keys, which the control panel's Avatar section edits.

# Rules
`AvatarAppearance::BuildRulesJson()` serves `/v1/avatar-rules`. It starts from Roblox's own rules, kept in `FFlagJson/AvatarRules.json.inc.cpp`, and applies the server's:

| Key | What it changes |
| --- | --- |
| `emu.avatar.avatar_types` | `playerAvatarTypes`. With only `R6` or `R15`, every avatar-fetch also says that type, whatever the player picked. |
| `emu.avatar.scales.<scale>.min` / `.max` | The range of each body scale. `body_type` is the rules' `bodyType`. |
| `emu.avatar.limits` | `maxNumber` for each wearable type, keyed by the type's name in snake_case (`AssetTypeKey()`), like `hair_accessory`. Only types that differ from Roblox's are stored. |

Saving an avatar at `/emu/v1/avatar/mine` goes through `ApplyRules()`. Scales outside their range are clamped, and wearing more of a type than its limit refuses the save with a message saying which type. A worn asset's type comes from the mounted databases; an asset none of them knows counts as a hat.

# Default and guest avatars
`emu.avatar.default` and `emu.avatar.guest` each hold an `avatar_type`, a BrickColor name for each body part in `colors`, and asset ids in `items`. An account wears the default until its owner first saves an avatar. Saving always writes body colours, so an account with no rows in `UserCharacterBodyColor` has never been changed. Guests, who have negative ids, always wear the guest avatar.

`emu.avatar.emotes` lists the emotes on every player's emote wheel, as `{ position, asset_id, name }` with positions 1 to 8.

# Rendered pictures
An account with no picture imported from Roblox gets its headshot and full-body pictures drawn by noobWarrior's renderer, and the avatar editor previews unsaved changes the same way. See [Rendering](/internals/rendering).

# Profile pictures
With `emu.auth.enable_custom_pfp` on, players can upload a picture in Settings, and it replaces every picture of their avatar:

- `/emu-thumbnail` serves it for the headshot, bust and avatar types, and a grey placeholder for players without one. The placeholder is drawn in `ThumbnailHandler.cpp`, since Core has no image files to serve.
- The master server's `/fed/v1/headshot` hands out the picture instead of the avatar headshot.

The browser crops and scales the upload to a 420x420 PNG before sending it, because Core has no image library to do it. `api/account/picture.lhp` only accepts a PNG whose header says it is between 32 and 1024 pixels on each side, and at most 2 MB. Pictures are stored as blobs, with `User.ProfilePictureHash` pointing at them, and served with `X-Content-Type-Options: nosniff`.
