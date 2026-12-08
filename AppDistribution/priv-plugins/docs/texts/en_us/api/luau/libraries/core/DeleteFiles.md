```luau
core.DeleteFiles(root: string, paths: {string}): (boolean?, string)
```

# Description
Deletes files and folders for good, folders with everything in them. A link inside a folder is removed as a link, so nothing it points at is touched. The root itself can't be deleted.

# Arguments
1. `root: string`: `"data"` for the user data folder or `"install"` for the install folder, which can only be read.
2. `paths: {string}`: what to delete.

# Returns
`true`, or `nil` and a reason that can be shown to the user.

# Example
```luau
core.DeleteFiles("data", { "cache/old.zip" })
```
