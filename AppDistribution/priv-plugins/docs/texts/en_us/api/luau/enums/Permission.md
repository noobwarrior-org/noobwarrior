# Permission
Things a plugin can ask to be allowed to do. A plugin lists the names it needs in its manifest's `permissions` array, and the control panel's Plugins page shows them. Unknown names are logged and ignored.

Enabling a plugin accepts every permission on its list. Built-in plugins get theirs without asking. If an update adds permissions, the plugin keeps running with the ones you accepted before, and the new ones wait on the Plugins page (or the desktop app's plugin list) until you accept them.

A plugin can only use a permission it declares and you accepted. Any other call that needs one raises an error. Turn off the `plugins.enforce_permissions` registry setting to let those calls through and only log them, which helps while writing a plugin. Luau typed into the shell and scheduled Luau tasks don't use these permissions; they're checked against the account that runs them.

```lua
return {
    identifier = "myplugin@example.org",
    title = "My Plugin",
    permissions = { "Database", "NetServer" },
}
```

| Name | Value | Description |
| --- | --- | --- |
| `AccessAllPluginDataUrl` | 0 | Use `data://` URLs or `core.GetPluginDataDir()`. They reach every plugin's data folder; use `plugin:GetDataVfs()` to stay inside your own folder without a permission. |
| `AccessAllPluginUrl` | 1 | Use another plugin's `plugin://` files through `url.GetVfs`, `HttpServer:MountVolume`, `lhp.RenderFile` or `include()`. `require` doesn't need it. |
| `AccessLocalFile` | 2 | Read files anywhere on the user's computer, through `file://` URLs or `StdFileSystem` and `ZipFileSystem`. Dangerous. |
| `Database` | 3 | Open the mounted databases, including the master database with its accounts, sessions and forums. |
| `Registry` | 4 | Change registry settings. Dangerous. |
| `Accounts` | 5 | Look up accounts and handle registration, invite keys, legal acceptance and shell tickets. |
| `Email` | 6 | Send email and set the outgoing mail password. |
| `FileBrowser` | 7 | List, read and change files in the data and install folders, and read the logs. Also covers `user://` and `install://` URLs. Dangerous, because `registry.luau` is in the data folder. |
| `ManagePlugins` | 8 | Enable and disable plugins. |
| `Engine` | 9 | Launch Roblox engine processes. |
| `NetServer` | 10 | Create HTTP servers, add routes, and start or stop existing servers such as `emu`. |
| `NetClient` | 11 | Make network requests. |
| `OsShell` | 12 | Run operating system shell commands. Dangerous. |
| `NoobShell` | 13 | Run noobWarrior's own shell commands and scheduled tasks. Dangerous. |
| `ScreenRecord` | 14 | Take screenshots of the desktop or a program. |
| `AudioRecord` | 15 | Record audio from the desktop or a program. |
| `Mcp` | 16 | Register and remove tools and resources on the noobWarrior MCP server. |
