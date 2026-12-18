```luau
reg.SetKeyValue(key: string, value: any)
```

# Description
Stores `value` at `key`, replacing whatever was there. Tables along the path are created as needed. The change is not written to disk until the registry is [saved](/api/luau/libraries/reg/Save).

To give a setting a default without overwriting what the user chose, use [SetKeyValueIfNotSet](/api/luau/libraries/reg/SetKeyValueIfNotSet) instead.

# Arguments
1. `key: string`: the dotted path of the key.
2. `value: any`: the value to store. Strings, numbers, booleans and tables are saved; functions and userdata are not.

# Errors
Raises an error if `key` isn't a valid key. Each part between periods must be a name made of letters, digits and underscores that doesn't start with a digit.

Some settings decide who can do what: everything under `plugins`, `emu.auth`, `emu.permissions`, `emu.roles` and `shell`. Only built-in plugins can write those, or a parent of them such as `emu`. Another plugin's write is logged, or refused while `plugins.enforce_permissions` is on.

# Example
```luau
reg.SetKeyValue("myplugin.last_run", os.time())
reg.Save()
```
