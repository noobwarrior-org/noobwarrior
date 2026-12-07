# render
Draws avatars, places, models and assets with noobWarrior's renderer. Every function waits for the picture and returns PNG bytes as a string, or `nil` and a reason. The rendering itself happens on the renderer's own thread, but the call blocks the script until it is done, so keep sizes modest in pages that are served often. See [Rendering](/internals/rendering) for how it works.

Every function takes an optional `options` table:

| Key | Default | Meaning |
| --- | --- | --- |
| `size` | 420 | Width and height together. |
| `width`, `height` | `size` | Set them separately for a non-square picture. |
| `supersample` | `render.supersample` | How many times larger to draw before shrinking, 1 to 4. |
| `camera` | `"thumbnail"` | `"saved"` looks through a place's own camera. |
| `transparent` | depends | `true` for a transparent background, `false` for the sky. |
| `view` | `"full"` | For [Avatar](/api/luau/libraries/render/Avatar): `"headshot"` frames the head. |

# Functions
| Function | Description |
| --- | --- |
| [Avatar](/api/luau/libraries/render/Avatar) | Renders an account's avatar, or one described in a table. |
| [Asset](/api/luau/libraries/render/Asset) | Renders an asset the way the catalog shows it. |
| [File](/api/luau/libraries/render/File) | Renders a place, model or mesh file's contents. |
| [GetBackend](/api/luau/libraries/render/GetBackend) | Says what is doing the drawing. |
