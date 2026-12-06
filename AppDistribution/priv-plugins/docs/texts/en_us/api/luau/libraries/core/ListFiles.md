```luau
core.ListFiles(root: string, folder: string): ({Entry}?, string)
```

# Description
Lists what's in a folder. Each entry is a table with `Name`, `Path` (inside the root, with `/` between folders), `Folder`, `Size` in bytes, `Modified` as a Unix time, and `HasSubfolders`.

# Arguments
1. `root: string`: `"data"` for the user data folder or `"install"` for the install folder, which can only be read.
2. `folder: string`: the folder's path inside the root. `""` is the root itself.

# Returns
The entries, in no particular order, or `nil` and a reason that can be shown to the user.

# Example
```luau
local entries = core.ListFiles("data", "databases")
for _, entry in ipairs(entries or {}) do
    print(entry.Name, entry.Size)
end
```
