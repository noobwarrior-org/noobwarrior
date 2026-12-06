# core
Functions for reaching noobWarrior's own systems: its folders, its databases and the accounts on this server.

# Functions
| Function | Description |
| --- | --- |
| [GetVersion](/api/luau/libraries/core/GetVersion) | Returns noobWarrior's version string. |
| [GetInstallDataDir](/api/luau/libraries/core/GetInstallDataDir) | Returns the file system for the install folder. |
| [GetUserDataDir](/api/luau/libraries/core/GetUserDataDir) | Returns the file system for the user's data directory. |
| [GetPluginDataDir](/api/luau/libraries/core/GetPluginDataDir) | Returns the file system for plugin data. |
| [GetEmuDbManager](/api/luau/libraries/core/GetEmuDbManager) | Returns the object that holds every mounted database. |
| [GetMasterDatabase](/api/luau/libraries/core/GetMasterDatabase) | Returns the master database. |
| [GetPlugins](/api/luau/libraries/core/GetPlugins) | Lists every installed plugin. |
| [GetPluginIcon](/api/luau/libraries/core/GetPluginIcon) | Returns an installed plugin's icon. |
| [SetPluginSelected](/api/luau/libraries/core/SetPluginSelected) | Enables or disables a plugin for the next launch. |
| [GetLogFiles](/api/luau/libraries/core/GetLogFiles) | Lists the log files, newest first. |
| [ReadLogFile](/api/luau/libraries/core/ReadLogFile) | Reads part of a log file. |
| [DeleteLogFile](/api/luau/libraries/core/DeleteLogFile) | Deletes an old log file. |
| [ResolveSession](/api/luau/libraries/core/ResolveSession) | Looks up the account behind a login session token. |
| [HasPermission](/api/luau/libraries/core/HasPermission) | Checks whether an account's rank allows something. |
| [GetPermissionRank](/api/luau/libraries/core/GetPermissionRank) | Returns the lowest rank that has a permission. |
| [MintShellTicket](/api/luau/libraries/core/MintShellTicket) | Checks a password and returns a one-time ticket for opening the shell. |
| [BuildAvatarFetchJson](/api/luau/libraries/core/BuildAvatarFetchJson) | Builds a user's avatar description in the format Roblox clients expect. |

# Events
| Event | Description |
| --- | --- |
| [ConsoleAdded](/api/luau/libraries/core/ConsoleAdded) | Fires when a console is created, so a plugin can add commands to it. |
