```luau
render.File(data: string, options: { [string]: any }?): (string?, string?)
```

# Description
Renders the contents of a `.rbxl`, `.rbxlx`, `.rbxm`, `.rbxmx` or `.mesh` file. A place is lit by its `Lighting` and drawn against the sky; pass `camera = "saved"` to look through its own camera. Content the file refers to comes from the mounted databases.

# Returns
PNG bytes, or `nil` and why it failed.

# Example
```luau
local data = buffer.tostring(core.GetUserDataDir():ReadFile("places/my_place.rbxl"))
local png = render.File(data, { width = 768, height = 432, camera = "saved" })
```
