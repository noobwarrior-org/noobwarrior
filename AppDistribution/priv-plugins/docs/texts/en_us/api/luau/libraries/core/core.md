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
| [AcceptPluginPermissions](/api/luau/libraries/core/AcceptPluginPermissions) | Accepts every permission a user plugin asks for. |
| [GetPluginIcon](/api/luau/libraries/core/GetPluginIcon) | Returns an installed plugin's icon. |
| [SetPluginSelected](/api/luau/libraries/core/SetPluginSelected) | Enables or disables a plugin for the next launch. |
| [GetLogFiles](/api/luau/libraries/core/GetLogFiles) | Lists the log files, newest first. |
| [ReadLogFile](/api/luau/libraries/core/ReadLogFile) | Reads part of a log file. |
| [DeleteLogFile](/api/luau/libraries/core/DeleteLogFile) | Deletes an old log file. |
| [ResolveSession](/api/luau/libraries/core/ResolveSession) | Looks up the account behind a login session token. |
| [GetAccount](/api/luau/libraries/core/GetAccount) | Looks up an account in the master database by user id. |
| [HasPermission](/api/luau/libraries/core/HasPermission) | Checks whether an account's rank allows something. |
| [GetPermissionRank](/api/luau/libraries/core/GetPermissionRank) | Returns the lowest rank that has a permission. |
| [IsLoopback](/api/luau/libraries/core/IsLoopback) | Checks whether an IP address belongs to this machine. |
| [MintShellTicket](/api/luau/libraries/core/MintShellTicket) | Checks a password and returns a one-time ticket for opening the shell. |
| [RunConsoleCommand](/api/luau/libraries/core/RunConsoleCommand) | Runs one or more console commands and returns their output. |
| [OpenShellSession](/api/luau/libraries/core/OpenShellSession) | Opens a console that stays open between lines, so the Luau prompt keeps taking input. |
| [ListFiles](/api/luau/libraries/core/ListFiles) | Lists what's in a folder of the data or install folder. |
| [StatFile](/api/luau/libraries/core/StatFile) | Looks up one file or folder. |
| [SearchFiles](/api/luau/libraries/core/SearchFiles) | Finds files and folders by name. |
| [MeasureFiles](/api/luau/libraries/core/MeasureFiles) | Adds up a folder's size. |
| [CreateFolder](/api/luau/libraries/core/CreateFolder) | Makes a folder. |
| [RenameFile](/api/luau/libraries/core/RenameFile) | Renames a file or folder. |
| [DeleteFiles](/api/luau/libraries/core/DeleteFiles) | Deletes files and folders for good. |
| [CopyFiles](/api/luau/libraries/core/CopyFiles) | Copies files and folders into a folder. |
| [MoveFiles](/api/luau/libraries/core/MoveFiles) | Moves files and folders into a folder. |
| [SaveFile](/api/luau/libraries/core/SaveFile) | Writes a file. |
| [ZipFiles](/api/luau/libraries/core/ZipFiles) | Zips files and folders into a temporary file. |
| [GetTasks](/api/luau/libraries/core/GetTasks) | Lists the scheduled tasks. |
| [GetTask](/api/luau/libraries/core/GetTask) | One scheduled task, with its recent runs. |
| [SaveTask](/api/luau/libraries/core/SaveTask) | Creates or changes a scheduled task. |
| [DeleteTask](/api/luau/libraries/core/DeleteTask) | Deletes a scheduled task. |
| [RunTask](/api/luau/libraries/core/RunTask) | Runs a scheduled task straight away. |
| [BuildAvatarFetchJson](/api/luau/libraries/core/BuildAvatarFetchJson) | Builds a user's avatar description in the format Roblox clients expect. |
| [GetAvatarRulesJson](/api/luau/libraries/core/GetAvatarRulesJson) | Returns the avatar rules players are held to, as JSON. |
| [AvatarAssetTypeKey](/api/luau/libraries/core/AvatarAssetTypeKey) | Turns an asset type's name into its key in `emu.avatar.limits`. |
| [SendEmail](/api/luau/libraries/core/SendEmail) | Sends an email through the server's SMTP server. |
| [IsValidEmail](/api/luau/libraries/core/IsValidEmail) | Checks whether a string is an email address that can be sent to. |
| [GetEmailStatus](/api/luau/libraries/core/GetEmailStatus) | Says whether email works and lists recent emails. |
| [SetEmailPassword](/api/luau/libraries/core/SetEmailPassword) | Saves the SMTP server's password in the system keychain. |
| [GetRegistrationMode](/api/luau/libraries/core/GetRegistrationMode) | Says whether registration is open, invite only or closed. |
| [CheckInviteKey](/api/luau/libraries/core/CheckInviteKey) | Checks whether an invite key can be used. |
| [UseInviteKey](/api/luau/libraries/core/UseInviteKey) | Marks an invite key used by a new account. |
| [NormalizeInviteKey](/api/luau/libraries/core/NormalizeInviteKey) | Turns a typed invite key into its stored form. |

# Events
| Event | Description |
| --- | --- |
| [ConsoleAdded](/api/luau/libraries/core/ConsoleAdded) | Fires when a console is created, so a plugin can add commands to it. |
