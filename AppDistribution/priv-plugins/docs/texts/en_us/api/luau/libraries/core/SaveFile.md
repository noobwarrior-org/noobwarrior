```luau
core.SaveFile(root: string, folder: string, name: string, data: string, overwrite: boolean?): (boolean?, string)
```

# Description
Writes a file, as the file browser does for uploads.

# Arguments
1. `root: string`: `"data"` for the user data folder or `"install"` for the install folder, which can only be read.
2. `folder: string`: the folder to write into.
3. `name: string`: the file's name.
4. `data: string`: what goes in it.
5. `overwrite: boolean?`: whether to replace a file with that name. Off by default.

# Returns
`true`, or `nil` and a reason that can be shown to the user.

# Example
```luau
core.SaveFile("data", "", "notes.txt", "Remember to back up", true)
```
