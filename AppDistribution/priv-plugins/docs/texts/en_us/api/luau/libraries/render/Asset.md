```luau
render.Asset(id: number, options: { [string]: any }?): (string?, string?)
```

# Description
Renders an asset from the mounted databases, framed like a catalog thumbnail. Clothing, faces and body parts are worn by a grey mannequin. Accessories, gear, models, packages and meshes are drawn on their own, and a place is drawn whole. An image comes back as itself, fitted into the frame.

# Returns
PNG bytes, or `nil` and why it failed.

# Example
```luau
local png, err = render.Asset(1028826, { size = 256 })
if png == nil then print(err) end
```
