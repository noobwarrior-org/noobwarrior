```luau
core.RenameFile(root: string, path: string, newName: string): (boolean?, string)
```

# Description
Renames a file or folder where it is. To move it somewhere else, use `MoveFiles`.

# Arguments
1. `root: string`: `"data"` for the user data folder or `"install"` for the install folder, which can only be read.
2. `path: string`: what to rename.
3. `newName: string`: its new name, without a folder.

# Returns
`true`, or `nil` and a reason that can be shown to the user.

# Example
```luau
core.RenameFile("data", "backups", "old backups")
```
