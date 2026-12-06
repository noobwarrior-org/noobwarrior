```luau
core.CreateFolder(root: string, folder: string, name: string): (boolean?, string)
```

# Description
Makes a new folder. The name can't contain `\ / : * ? " < > |` or end in a space or dot, since Windows refuses those.

# Arguments
1. `root: string`: `"data"` for the user data folder or `"install"` for the install folder, which can only be read.
2. `folder: string`: where to make it.
3. `name: string`: what to call it.

# Returns
`true`, or `nil` and a reason that can be shown to the user.

# Example
```luau
core.CreateFolder("data", "", "backups")
```
