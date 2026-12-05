# EmuDbManager
Holds every mounted [EmuDb](/api/luau/classes/EmuDb) and looks items up across all of them. Get it from [core.GetEmuDbManager](/api/luau/libraries/core/GetEmuDbManager) or the [emu_db_mgr](/api/luau/globals/emu_db_mgr) global.

Databases are searched in the order they were mounted, and the first one that has an item wins. That lets one database override an item that also exists in another.

# Finding databases
## GetMasterDatabase
```luau
EmuDbManager:GetMasterDatabase(): EmuDb
```

Returns the master database, which holds users, login sessions and forum posts.

## GetMountedDatabases
```luau
EmuDbManager:GetMountedDatabases(): { EmuDb }
```

Returns every mounted database, in the order they are searched. The master database is first.

## GetFirstDbWhereItemExists
```luau
EmuDbManager:GetFirstDbWhereItemExists(itemType: ItemType, id: number): EmuDb?
```

Returns the first database in search order that has the item, or `nil` if none does.

## GetDbFromFileName
```luau
EmuDbManager:GetDbFromFileName(name: string): EmuDb?
```

Returns the mounted database with this file name, such as `"master.nwdb"`.

# Looking up items
These work like the [EmuDb](/api/luau/classes/EmuDb) methods of the same name, but search every mounted database and use the first answer found.

| Method | Returns |
| --- | --- |
| `GetItemName(itemType, id)` | `string?` |
| `GetCreatorUserId(itemType, id)` | `number?` |
| `GetUniverseIdForPlace(placeId)` | `number?` |
| `GetStartPlaceIdForUniverse(universeId)` | `number?` |
| `GetAssetSummary(id)` | `AssetSummary?` |
| `SearchAssetIds(assetType, keyword, limit, offset)` | `{ number }` |
| `RetrieveImageData(itemType, id)` | `string` |
| `RetrieveUserHeadshotData(userId)` | `string` |
| `RetrieveAssetData(id, version)` | `(SqlResponse, string, string)` |

# Managing mounts
These change which databases are mounted and in what order. Changes apply at once; call `SaveMountsToRegistry()` and then `reg.Save()` to keep them for the next launch.

| Method | Returns | Description |
| --- | --- | --- |
| `GetMountInfo(db)` | `{ OwnerPluginId: string, SourceUrl: string, Locked: boolean }?` | Where a mounted database came from. `OwnerPluginId` is empty when the user chose it, and `Locked` means a plugin requires it. |
| `IsLocked(db)` | `boolean` | Whether a plugin requires the database, so it can't be unmounted. |
| `GetAvailableDatabaseFiles()` | `{ string }` | Paths of `.nwdb` files in the install and user `databases` folders that are not mounted. |
| `MountDatabaseFile(path)` | `boolean` | Mounts one of the paths `GetAvailableDatabaseFiles()` returned, last in search order. It refuses any other path. |
| `GetOfferedDatabases()` | `{ { SourceUrl: string, OwnerIdentifier: string, OwnerTitle: string, Writable: boolean } }` | Optional databases that enabled plugins offer and that are not mounted. |
| `MountOfferedDatabase(sourceUrl)` | `boolean` | Mounts one of the offered databases, last in search order. |
| `UnmountDatabase(db)` | `boolean` | Unmounts and closes a database, so `db` can't be used afterwards. It refuses a locked database. |
| `MoveDatabase(db, position)` | `boolean` | Moves a mounted database to a new place in search order, counting from 1. Moving one into position 1 makes it the master database. |
| `SaveMountsToRegistry()` | | Writes the mount order to `databases.mounted`, leaving out databases plugins require. |
| `GetDatabaseIcon(path)` | `string` | The icon of a mounted database or of a file `GetAvailableDatabaseFiles()` lists. Any other path, or a database without an icon, gets the default database icon. |
| `ExportDatabase(path)` | `string` | A complete copy of a mounted database's file, taken through SQLite's backup API so it includes recent writes. Empty if the database is not mounted or the copy failed. |

# Example
```luau
local db = emu_db_mgr:GetFirstDbWhereItemExists(ItemType.Universe, 1)
if db then
    print("Game 1 comes from " .. db:GetTitle())
end
```
