```luau
core.SetPluginSelected(fileName: string, selected: boolean): boolean
```

# Description
Adds a plugin to `plugins.selected` or removes it, the same as ticking it in the desktop app's plugin list. The change applies the next time noobWarrior starts. Call `reg.Save()` afterwards to write it to disk.

Enabling a plugin also accepts every permission its manifest lists, the same as in the desktop app. Built-in plugins always load, so they can't be changed this way.

# Arguments
1. `fileName: string`: the plugin's `FileName` from [GetPlugins](/api/luau/libraries/core/GetPlugins).
2. `selected: boolean`: `true` to load it from the next launch, `false` to stop loading it.

# Returns
`false` if no user plugin has that file name, otherwise `true`.
