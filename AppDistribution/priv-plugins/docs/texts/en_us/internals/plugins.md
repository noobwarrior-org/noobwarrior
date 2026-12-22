# Plugins
A plugin is a folder or `.zip` with a manifest at its root. The loading code is `Plugin` (one plugin) and `PluginManager` (all of them), in `Core/Source/Plugin.cpp` and `PluginManager.cpp`.

# Where plugins come from
Built-in plugins sit in `priv-plugins/` in the install folder. They load in the order listed by `priv-plugins/loadlist.lua`, which returns an array of folder names: `http-base`, `emu-frontend`, `master-server`, `docs`, `overlay` and `bundled-styles`. A plugin counts as privileged when its parent folder is the install folder's `priv-plugins`. Built-in plugins always load, get the permissions they declare without asking, and can access protected and secret registry keys.

User plugins load after the built-in ones, in the order of the `plugins.selected` registry key. Each entry is a file name, looked up first in `<userdata>/plugins/` and then in the install folder's `plugins/`. The user's copy wins, which makes it easy to override a shipped plugin. Order matters because later plugins overwrite what earlier ones put into a place, so enabling a plugin adds it to the end of the list and disabling one leaves the others where they were. Read the list by index: iterating a Luau table with `pairs` loses the order.

A plugin can also be linked from anywhere on disk with `PluginManager::LinkPlugin()`, which is what the SDK does when you enable a plugin outside the plugins folder. Linked paths are listed in `plugins.linked`, and in `plugins.selected` such a plugin goes by its whole path. Any other absolute path there is ignored unless it's in a plugins folder. For both kinds, `Plugin::Properties::FileName` is the name `SetPluginSelected()` takes.

# The manifest
`Plugin`'s constructor opens the plugin through `VirtualFileSystem::New()`, which handles folders and zips alike, then runs `manifest.luau`, or `manifest.lua` if there is no `.luau` file. The manifest must return a table. These fields are read:

| Field | Required | Read by |
| --- | --- | --- |
| `identifier` | Yes | Everything. It is also the host in the plugin's `plugin://` URLs. |
| `title` | Yes | The plugin list. |
| `version`, `description`, `icon`, `authors` | No | The plugin list. |
| `autorun` | No | `Plugin::Execute()`. |
| `databases` | No | Database mounting. |
| `datamodel` | No | Studio server place preparation. |
| `engine_autorun` | No | Studio server place preparation. |
| `styles` | No | `Plugin::GetDeclaredStyles()`, for the desktop app's Theme list. |
| `permissions` | No | The plugin list. See the `Permission` enum. |
| `api_version` | No | `Plugin`'s constructor, which refuses a number above `kPluginApiVersion`. |
| `dependencies` | No | `PluginManager::Mount()`. |

Unknown fields are ignored, but `CheckPluginManifest()` in `PluginManifestCheck.cpp` reports them, along with wrong types and missing files. `Mount()` logs its results and the SDK's Problems panel shows them. A new manifest field has to be added to its list of known fields. Raise `kPluginApiVersion` only for a change that would break existing plugins.

`Mount()` refuses a plugin whose required dependencies aren't mounted. `MountPlugins()` keeps the order of `plugins.selected`, except that it mounts a plugin's dependencies before it.

`permissions` is parsed once, when the manifest loads, by `Plugin::ParseDeclaredPermissions()`. Names map to the `Permission` enum in `Core/Include/NoobWarrior/Permission.h`, and unknown ones are logged and skipped. The result goes into `Plugin::Properties::DeclaredPermissions` and out through `core.GetPlugins()`. A plugin that calls an API without the matching permission can be refused; see Permission checks below.

The manifest runs before the `emu` global exists, because the server emulator is created later in startup. Manifests are plain tables, so they don't need it.

# Permission checks
At the end of `LuaState::Open()`, `LuaState::GateFunction()` wraps each library function listed in `kGatedApis` so it calls `LuaState::RequirePermission()` before the real function. Functions a build doesn't bind are skipped. Usertype constructors and methods (`HttpServer`, `ServerEmulator`, `SqlDb`, `EmuDbManager`, `NetClient`, `Console`, `StdFileSystem` and `ZipFileSystem`) call `RequirePermission()` directly in their C++ bindings, because sol2's C++ method table takes precedence over Lua-side replacements.

To know whose code is calling, every environment that runs plugin code carries an owner tag. It's stored under a light userdata key, which Luau code can't create:

- `Plugin::OpenEnv()` tags the plugin's environment.
- `LuaScript::Execute()` tags each script's environment with the plugin its URL belongs to, so a module required from another plugin runs as the plugin it came from.
- `Lhp::Render()` tags a page with the page file's plugin, and restores the previous tag after an `include()`.
- `LuaCommand` tags the shell's environment as the host.

`GetEnvOwner()` follows `__index` fallbacks, so environments built on a tagged one, like `Script.new` or `lhp.Render`, inherit its owner. The check looks for the nearest Luau function on the stack, so `pcall(core.X)` is checked against the code that called `pcall`.

A plugin passes if it declares the permission and has it accepted (`Plugin::HasGrantedPermission`). The host always passes, and code with no owner always fails. With `plugins.enforce_permissions` on, the default, a failed check raises a Luau error. With it off, the check logs `[plugin] api would be refused: reason` once per plugin and API and lets the call run.

# Accepted permissions
`plugins.accepted_permissions` maps each user plugin's identifier to the permission names the user accepted. `PluginManager::ApplyAcceptedPermissions()` sets them on every plugin it mounts. Built-in plugins get everything they declare. A user plugin with no record gets its declared list, which is then recorded, since a plugin only mounts once someone enabled it. Whatever a plugin declares beyond its record is pending: it's logged at startup and listed on the Plugins page, and calls that need it fail.

`PluginManager::AcceptDeclaredPermissions()` writes the whole declared list as the record, and updates the mounted copy so the change applies without a restart. `SetPluginSelected(..., true)` calls it, and so does the desktop dialog for plugins that weren't enabled before. A plugin that stays enabled never gets new permissions this way; it takes `core.AcceptPluginPermissions`, the control panel's Accept permissions button, or Accept new permissions in the desktop dialog's right-click menu. There are no per-permission switches, because a plugin that's missing a permission it was written to rely on simply breaks.

`url.GetVfs`, `HttpServer:MountVolume`, `lhp.RenderFile`, `include()`, `SqlDb.new`, `EmuDb.new` and `EmuDb:SaveAs` go through `RequireUrlAccess()`, which picks the permission from the URL's protocol. A VFS from `url.GetVfs` covers the whole folder behind the protocol, so `data://` needs `AccessAllPluginDataUrl`, whatever the host. A plugin's own data folder is reachable through `plugin:GetDataVfs()` without a permission, and its own `plugin://` files need nothing. `Lhp::Render()` also refuses to elevate a user plugin's owner tag to a built-in plugin when it renders another plugin's `.lhp` file. `require` isn't checked: reading another plugin's code is how http-base gets used.

Registry access has two more rules. `LuaState::RequireProtectedKey()` keeps `plugins`, `emu.auth`, `emu.permissions`, `emu.roles`, `shell`, `mcp`, `email.smtp.password` and `internet.store_logins_in_file` (and their parents) for the host and built-in plugins, even when a plugin holds `Registry`. `LuaState::RequireSecretKeyRead()` stops user plugins from reading `mcp.token` and `email.smtp.password`, and table copies from `reg.GetKeyValue` drop those fields. The registry table itself sits in a private environment inside `BaseRegistry`, so no plugin can reach it as a global, and `reg.GetKeyValue` hands out copies of tables.

# Plugin globals
Plugin environments fall back to `LuaState::GetPluginGlobals()`, which `PluginManager::ExecutePlugins()` seals just before any plugin code runs. Sealing copies every global into a read-only table whose `__index` is the real globals, freezes the library tables (`core`, `reg`, `hash`, `string` and the rest), and replaces `__newindex` on every usertype metatable (`HttpServer`, `EmuDb`, `SqlDb`, `EmuDbManager` and the rest) so plugins can't overwrite methods on them. Names that existed at sealing time can't be replaced for other plugins: `_G.hash = mine` only affects code with no plugin. Names added later, like the `_G.NW_*` tables plugins share, still go through the real globals. `getfenv` and `setfenv` are removed in `LuaState::Open()`, before any manifest runs.

Manifests run in an empty environment with no globals, so a manifest can only return a plain table. Owner tags on environments are checked against `PluginManager::HasMountedPlugin()`, so an unmounted plugin's tag never resolves to a freed pointer.

# Startup
`Core`'s constructor splits plugin loading in two, with databases in between:

1. `PluginManager::MountPlugins()` reads every manifest. It doesn't run any plugin code.
2. The user's databases are mounted. A database entry in `databases.mounted` can point at a plugin with a `plugin://` URL, which only resolves once the manifests have been read.
3. `MountRequiredDatabases()` mounts the databases plugins mark as `required`.
4. The server emulator, keychains and certificate are set up.
5. `PluginManager::ExecutePlugins()` runs each plugin's `autorun` scripts.

Plugin code runs last so it finds its databases mounted and `emu` available. `MountPlugins()` must not call `ExecutePlugins()`.

# Unloading and reloading
`PluginManager::Unmount()` undoes what a plugin set up while running. Bindings that leave something behind in the host (a server, a listener, a route, a volume, a console command) register a cleanup with `LuaState::OnPluginRelease()`, and `LuaState::ReleasePlugin()` runs them newest first. If you add a binding like that without a cleanup, the old copy keeps running after a reload. Cleanups hold weak references, because the server or console may be gone first.

A cleanup belongs to the outermost user plugin on the Luau stack, not the nearest one, so a server a plugin makes through `http-base` goes away with that plugin. Callbacks waiting on a worker thread are emptied, but the work itself still finishes.

After that, `Plugin::Detach()` and `LuaState::DropModules()` take `script`, `plugin`, `print` and `require` out of the plugin's script environments and clear their owner tags, since functions from them can live on in other plugins or `_G`. The plugin's databases are unmounted too, except the master database. `_G` isn't cleaned.

`Reload()` constructs the plugin once more first and gives up if that fails, so a broken manifest never takes down a running plugin. It reloads everything that depends on the plugin as well, and keeps the load order.

# The script environment
Each plugin gets one `sol::environment` whose fallback is `LuaState::GetPluginGlobals()`, with `plugin` set to the plugin. Every script that plugin runs gets its own environment on top of that one, holding `script`, `plugin`, `print` and `require` (see `LuaScript::Execute()`). Writing a global from a script stays in that script's environment, while `_G` is shared by everything.

`require()` caches modules by resolved URL in `LuaState`, so a module runs once however many plugins require it. A module that requires itself, directly or through others, raises an error.

What plugins can call from C++ is whatever `LuaState::Open()` binds, in `Core/Source/Lua/LuaState.cpp`. New C++ features have to be bound there before Luau can reach them. The API Reference documents the current bindings.

# Plugin databases
Each entry in `databases` has a `url`, `required` and `writable`. A relative URL means a file inside the plugin.

SQLite can't open a file inside a zip, and a plugin shouldn't change its own files, so the manager turns each entry into a path it can open. A read-only database inside a folder plugin is opened in place. Anything else is copied to `<userdata>/data/<identifier>/db/` first.

A writable copy is made once and never replaced, because it holds what players created, such as DataStore values and published places, and a plugin update must not wipe that. When the manifest's `version` for it is higher than the copy's, `UpgradePluginDatabase()` runs the plugin's migrations on it instead. The copy's version is the `PluginVersion` key in its `Meta` table, and a copy without one is version 1. Migrations run behind an SQLite authorizer, since the plugin may not have the `Database` permission. Read-only copies are replaced whenever the plugin file is newer. If a database's `Mutable` flag is off, it opens read-only even when the manifest asks for `writable`.

Databases marked `required` mount whenever the plugin is enabled, and the user can't unmount them. Others are offered to the user, and an accepted one is stored in `databases.mounted` as its `plugin://` URL.

A plugin database that is out of date and opened read-only fails to mount, and the log suggests setting `writable = true` or opening it once so it can be upgraded.

# Styles
`Plugin::GetDeclaredStyles()` reads the `styles` array, loads each file through `ReadFile()` and runs it in an empty `sol::environment`, so a style file can't reach any global. `ParseStyleTable()` in `Core/Source/PluginStyle.cpp` turns the returned table into a `DeclaredStyle`. Core keeps every color name it's given. QtGui checks the names against the base style in `FluentTheme::FromPluginStyle()` and `DarculaTheme::FromPluginStyle()`, because Core doesn't link Qt.

`Application::ApplyStyle()` looks up the style named by `gui.theme`, picks a color scheme from `gui.color_scheme` and the variants the style has, and builds a new `QStyle` only when the style or scheme changed. The format plugin authors write is described in [Styles](/plugins/styles).

The websites read styles through `core.GetDeclaredStyle()` and `core.GetDeclaredStyles()`. Each site routes `/css/theme.css` to a small `theme_css.lhp` that calls http-base's `lua/web_theme.lua`. That module picks the visitor's `nw_style` cookie if it names a declared style, otherwise the site's `emu.web_style` or `master.web_style`, then writes CSS variables from the style's colors and appends its `web` stylesheet. The variables and their defaults live at the top of http-base's `static/css/main.css`, and the picker is `src/style_picker.lhp`, included on the Settings page. The page chrome is http-base's `src/site_header.lhp` and `src/site_footer.lhp`, which both sites include with their own logo and nav links. `<target>.web_background` adds a background block to the top of `theme.css`.

Switching styles while the app runs unpolishes and repolishes every widget while Qt iterates over its widget list, so a style's `unpolish()` must never delete a widget. `FluentStyle` hides its focus rings there and reuses them on the next polish.

# Language strings
`PluginManager::Mount()` registers each plugin with the `Language` system, which then looks for strings in the plugin's `lang/` folder. Sources registered later win when two define the same key, so a plugin can override noobWarrior's own strings.

# Content for game servers
`datamodel` and `engine_autorun` put a plugin's content into the place a Studio team test runs. Each `datamodel` entry names a `dir` laid out like a Rojo project, a `side`, and an optional `predicate` function that decides per place whether to include it. The predicate gets a table with `PlaceId`, `UniverseId`, `Side` and `Headless`, which is true when the server runs hidden with a status window (see [Headless game servers](/internals/headless-servers)). Only `server` and `shared` entries are used; client entries are skipped.

`engine_autorun` lists Luau scripts by side (`shared`, `server`, `client`). Each one is wrapped so it runs in its own sandbox inside the engine, without access to `script`, `getfenv` or `setfenv`. See [Studio server places](/internals/roblox-files#studio-server-places) for how both are added to the place.
