```luau
core.ZipFiles(root: string, paths: {string}): (string?, string)
```

# Description
Zips files and folders into a temporary file under `cache/zips` in the data folder. The Task Scheduler's built-in "Clear temporary files" task deletes them once they're an hour old. Links aren't followed.

# Arguments
1. `root: string`: `"data"` for the user data folder or `"install"` for the install folder, which can only be read.
2. `paths: {string}`: what to put in the zip. Each goes in at the top level under its own name.

# Returns
The zip's path inside the `"data"` root, or `nil` and a reason that can be shown to the user.

# Example
```luau
local zip = core.ZipFiles("data", { "databases" })
-- In an LHP page:
send_file("data", zip, false, "databases.zip")
```
