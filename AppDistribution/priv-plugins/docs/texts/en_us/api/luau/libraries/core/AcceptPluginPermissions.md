```luau
core.AcceptPluginPermissions(fileName: string): boolean
```

# Description
Accepts every permission a user plugin's manifest lists, including ones an update added. It applies at once, also to the running copy of the plugin. Call `reg.Save()` afterwards to write it to disk. Needs the `ManagePlugins` permission.

# Arguments
1. `fileName: string`: the plugin's `FileName` from [GetPlugins](/api/luau/libraries/core/GetPlugins).

# Returns
`false` if no user plugin has that file name, otherwise `true`. Built-in plugins need no approval, so they return `false`.

# Example
```luau
for _, p in ipairs(core.GetPlugins()) do
    if p.HasPendingPermissions then
        print(p.Title .. " is waiting for permissions")
    end
end
```
