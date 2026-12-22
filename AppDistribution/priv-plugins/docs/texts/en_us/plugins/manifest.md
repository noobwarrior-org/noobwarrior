# The manifest
Every plugin has a `manifest.luau` at its root that returns a table. Only `identifier` and `title` are required.

```luau
return {
    identifier = "my_game@example.com",
    title = "My Game",
    version = "v1.0",
    api_version = 1,
    dependencies = { "http-base@noobwarrior.org" },
    autorun = { "luau/main.luau" },
}
```

| Field | Description |
| --- | --- |
| `identifier` | A unique name like `name@domain`. It's used in `plugin://` URLs and as a folder name, so it can't contain spaces, `..` or any of `/ \ : * ? " < > \|`. |
| `title`, `version`, `description`, `icon`, `authors` | Shown in plugin lists. |
| `api_version` | The plugin API your plugin was written for. The current one is `1`, which is also the default. An older noobWarrior refuses a plugin that needs a newer API. |
| `dependencies` | Other plugins yours needs. See [Dependencies](#dependencies). |
| `autorun` | Luau files that run when the plugin loads. |
| `engine_autorun` | Luau files that run inside the engine: `client`, `server` and `shared` lists. |
| `databases` | Databases your plugin ships. See [Databases](/plugins/databases). |
| `datamodel` | Folders to put into the places of hosted game servers. Each has a `dir`, a `side` (`"Server"` or `"Shared"`) and an optional `predicate`. |
| `styles` | Color styles. See [Styles](/plugins/styles). |
| `permissions` | The permissions your plugin asks for. See [Permission](/api/luau/enums/Permission). |

# Dependencies
List a plugin by its identifier, or use a table to ask for a version or make it optional:

```luau
dependencies = {
    "http-base@noobwarrior.org",
    { identifier = "maps@example.com", min_version = "v1.2" },
    { identifier = "chat@example.com", optional = true },
}
```

noobWarrior loads dependencies before your plugin, even if the user put them in a different order. If one is missing, disabled or older than `min_version`, your plugin doesn't load, and the log says why. Your plugin still loads without an `optional` dependency, but not with one that's too old. Users have to enable dependencies themselves.

# Finding mistakes
noobWarrior checks a plugin's manifest when it loads. If you misspelled a field or listed a file that isn't there, the log tells you which line to look at. In the SDK, the Problems panel shows the same list plus any syntax errors in your Luau files. Double-click a problem to jump to it.

# Working on a plugin
You can keep your plugin anywhere on your computer. Open its folder in the SDK and choose Enable Plugin, and noobWarrior runs it from there. To remove it from the list, right-click it in the Plugins window and choose Unlink. Your files stay where they are.

Save & Reload (F5) restarts the plugin and any plugin that depends on it. To have that happen whenever a file changes, even from another editor, turn on "Reload when files change" on the Overview tab.

Before a restart, noobWarrior removes what the plugin set up: HTTP servers, request handlers, mounted volumes, signal connections, console commands in open consoles, MCP tools, `require` modules and databases. Values it put in `_G` stay, so set them again when your plugin starts instead of checking whether they exist.
