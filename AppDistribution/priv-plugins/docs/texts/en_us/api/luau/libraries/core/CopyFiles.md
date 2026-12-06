```luau
core.CopyFiles(fromRoot: string, paths: {string}, toRoot: string, folder: string): (boolean?, string)
```

# Description
Copies files and folders into a folder, possibly from the other root. A copy that would land on its own name is called `name - Copy`, then `name - Copy (2)`, like Explorer. Links aren't copied.

# Arguments
1. `fromRoot: string`: the root the files are in.
2. `paths: {string}`: what to copy.
3. `toRoot: string`: the root to copy into. It can't be `"install"`.
4. `folder: string`: the folder to copy into.

# Returns
`true`, or `nil` and a reason that can be shown to the user.

# Example
```luau
core.CopyFiles("install", { "priv-plugins/docs" }, "data", "plugins")
```
