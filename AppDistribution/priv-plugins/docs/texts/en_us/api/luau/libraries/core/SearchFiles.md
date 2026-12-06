```luau
core.SearchFiles(root: string, folder: string, query: string, limit: number?): ({Entry}?, string)
```

# Description
Finds files and folders in or under a folder whose names contain the query, ignoring case. It doesn't go into links.

# Arguments
1. `root: string`: `"data"` for the user data folder or `"install"` for the install folder, which can only be read.
2. `folder: string`: where to start.
3. `query: string`: part of a name.
4. `limit: number?`: the most results to return, 500 by default and at most 5000.

# Returns
The matching entries or `nil` and a reason that can be shown to the user.

# Example
```luau
local found = core.SearchFiles("data", "", ".nwdb")
```
