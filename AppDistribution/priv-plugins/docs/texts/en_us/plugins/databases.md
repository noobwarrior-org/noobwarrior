# Databases
A plugin can ship `.nwdb` databases with games, items or anything else noobWarrior stores.

```luau
databases = {
    { url = "/databases/game.nwdb", required = true, writable = true, version = 2, migrations = "databases/game" },
}
```

| Field | Description |
| --- | --- |
| `url` | The file, relative to your plugin's root. |
| `required` | Mounts whenever the plugin is enabled. Otherwise the user chooses. |
| `writable` | Players can change it, for example by saving data stores. |
| `version` | Your own version number for a writable database. Starts at `1`. |
| `migrations` | The folder with the SQL files that update older copies. |

# Updating a writable database
Everyone who installs your plugin gets their own copy of a writable database. An update never replaces that copy, because it holds things players made. To change it, raise `version` and add an SQL file for each new version:

```
databases/
    game.nwdb
    game/
        2.sql
        3.sql
```

Someone on version 1 gets `2.sql` and then `3.sql`. Someone new gets the database you ship, so make sure it already has those changes.

Inside a migration, the database you ship is called `shipped`. Copy from it to add new content:

```sql
INSERT OR IGNORE INTO Asset SELECT * FROM shipped.Asset;
```

If any migration fails, noobWarrior undoes all of them, keeps using the old version and logs what went wrong. After an update that works, the old copy stays next to the database as `game.nwdb.v1.bak`.

Migrations can't attach other databases, begin or end transactions, or use pragmas other than `defer_foreign_keys`.
