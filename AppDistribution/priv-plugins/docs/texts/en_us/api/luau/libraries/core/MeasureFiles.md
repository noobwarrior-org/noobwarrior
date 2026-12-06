```luau
core.MeasureFiles(root: string, path: string): (table?, string)
```

# Description
Adds up a folder's size, for the file browser's Properties window. It stops counting after 200,000 files and folders.

# Arguments
1. `root: string`: `"data"` for the user data folder or `"install"` for the install folder, which can only be read.
2. `path: string`: a file or folder inside the root.

# Returns
A table with `Bytes`, `Files`, `Folders` and `Partial` (true if it stopped counting early), or `nil` and a reason that can be shown to the user.

# Example
```luau
local size = core.MeasureFiles("data", "databases")
print(size.Bytes, size.Files)
```
