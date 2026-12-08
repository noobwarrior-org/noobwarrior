```luau
core.StatFile(root: string, path: string): (Entry?, string)
```

# Description
Looks up one file or folder, in the same shape `ListFiles` returns.

# Arguments
1. `root: string`: `"data"` for the user data folder or `"install"` for the install folder, which can only be read.
2. `path: string`: its path inside the root.

# Returns
The entry or `nil` and a reason that can be shown to the user.

# Example
```luau
local entry = core.StatFile("data", "registry.luau")
print(entry and entry.Modified)
```
