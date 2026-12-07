```luau
render.Avatar(avatar: { [string]: any }, options: { [string]: any }?): (string?, string?)
```

# Description
Renders an avatar. Pass `{ user_id = id }` for an account's saved avatar, or describe one:

| Key | Meaning |
| --- | --- |
| `avatar_type` | `"R6"` or `"R15"`. |
| `colors` | `head`, `torso`, `left_arm`, `right_arm`, `left_leg` and `right_leg`, each `"#RRGGBB"` or a number like `0xF5CD30`. |
| `worn` | Asset ids. Hats, clothing, faces, heads, body parts and gear are recognised from what they contain. |
| `scales` | `height`, `width`, `depth` and `head`, for R15. |

# Returns
PNG bytes, or `nil` and why it failed.

# Example
```luau
local png = render.Avatar({ avatar_type = "R6", worn = { 1028826 } }, { view = "headshot", size = 150 })
header("Content-Type: image/png")
echo(png)
```
