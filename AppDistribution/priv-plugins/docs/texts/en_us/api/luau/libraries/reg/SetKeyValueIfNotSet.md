```luau
reg.SetKeyValueIfNotSet(key: string, value: any)
```

# Description
Stores `value` at `key` only if the key has no value yet. Use it to declare a setting's default: the first run creates it, and later runs leave the user's choice alone.

# Arguments
1. `key: string`: the dotted path of the key.
2. `value: any`: the default value.

# Errors
Raises an error if `key` isn't a valid key. Each part between periods must be a name made of letters, digits and underscores that doesn't start with a digit.

Some settings decide who can do what: everything under `plugins`, `emu.auth`, `emu.permissions`, `emu.roles` and `shell`. Only built-in plugins can write those, or a parent of them such as `emu`. Another plugin's write is logged, or refused while `plugins.enforce_permissions` is on.

# Example
```luau
reg.SetKeyValueIfNotSet("myplugin.max_players", 12)
```
