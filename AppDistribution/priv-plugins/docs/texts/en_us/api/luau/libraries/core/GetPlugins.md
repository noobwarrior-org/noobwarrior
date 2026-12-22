```luau
core.GetPlugins(): { PluginInfo }
```

# Description
Lists every plugin in the install and user plugin folders and every linked plugin, loaded or not. Each call reads the plugins' manifests again.

# Returns
A list of tables with these fields:

| Field | Type | Description |
| --- | --- | --- |
| `FileName` | `string` | The plugin's file or folder name, as stored in `plugins.selected`. For a linked plugin it's the whole path. |
| `Identifier` | `string` | The manifest's `identifier`. |
| `Title` | `string` | The manifest's `title`. |
| `Version` | `string` | The manifest's `version`. |
| `Description` | `string` | The manifest's `description`. |
| `Authors` | `{ string }` | The manifest's `authors`. |
| `Privileged` | `boolean` | Whether it is a built-in plugin from `priv-plugins`, which always loads. |
| `Linked` | `boolean` | Whether it runs from a folder outside the plugins folders, linked from the SDK. |
| `Mounted` | `boolean` | Whether it is loaded right now. |
| `HasIcon` | `boolean` | Whether it has an icon. See [GetPluginIcon](/api/luau/libraries/core/GetPluginIcon). |
| `Permissions` | `{ { Name: string, Dangerous: boolean, Accepted: boolean, Pending: boolean } }` | The manifest's `permissions`, as [Permission](/api/luau/enums/Permission) names. Unknown names are left out. `Dangerous` is true for permissions that amount to full control. `Accepted` is true once the user accepted it, and `Pending` when an update added it and it's still waiting. A plugin that was never enabled has neither. |
| `HasPendingPermissions` | `boolean` | Whether any of its permissions is `Pending`. |

# Example
```luau
for _, p in ipairs(core.GetPlugins()) do
    print(p.Title, p.Mounted and "loaded" or "not loaded")
end
```
