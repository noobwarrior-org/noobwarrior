```luau
core.GetPlugins(): { PluginInfo }
```

# Description
Lists every plugin installed in the install and user plugin folders, loaded or not. Each call reads the plugins' manifests again.

# Returns
A list of tables with these fields:

| Field | Type | Description |
| --- | --- | --- |
| `FileName` | `string` | The plugin's file or folder name, as stored in `plugins.selected`. |
| `Identifier` | `string` | The manifest's `identifier`. |
| `Title` | `string` | The manifest's `title`. |
| `Version` | `string` | The manifest's `version`. |
| `Description` | `string` | The manifest's `description`. |
| `Authors` | `{ string }` | The manifest's `authors`. |
| `Privileged` | `boolean` | Whether it is a built-in plugin from `priv-plugins`, which always loads. |
| `Mounted` | `boolean` | Whether it is loaded right now. |
| `HasIcon` | `boolean` | Whether it has an icon. See [GetPluginIcon](/api/luau/libraries/core/GetPluginIcon). |

# Example
```luau
for _, p in ipairs(core.GetPlugins()) do
    print(p.Title, p.Mounted and "loaded" or "not loaded")
end
```
