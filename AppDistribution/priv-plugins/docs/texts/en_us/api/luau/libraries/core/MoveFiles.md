```luau
core.MoveFiles(root: string, paths: {string}, folder: string): (boolean?, string)
```

# Description
Moves files and folders into another folder in the same root. It won't overwrite anything, and a folder can't go inside itself.

# Arguments
1. `root: string`: `"data"` for the user data folder or `"install"` for the install folder, which can only be read.
2. `paths: {string}`: what to move.
3. `folder: string`: where to move them.

# Returns
`true`, or `nil` and a reason that can be shown to the user.

# Example
```luau
core.MoveFiles("data", { "a.txt", "b.txt" }, "notes")
```
