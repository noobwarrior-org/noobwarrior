```luau
reg.GetKeyValue(key: string): any
```

# Description
Returns the value stored at `key`. Reading a key never creates it, so asking for a missing key, or one whose parent table is missing, gives `nil`.

# Arguments
1. `key: string`: the dotted path of the key, such as `"emu.http_port"`.

# Returns
The key's value, or `nil` if it isn't set. A key that names a table returns a copy of it, so changing the copy doesn't change the setting. Use [SetKeyValue](/api/luau/libraries/reg/SetKeyValue) for that.

# Errors
Raises an error if `key` isn't a valid key. Each part between periods must be a name made of letters, digits and underscores that doesn't start with a digit.

# Example
```luau
local port = reg.GetKeyValue("emu.http_port")
print("The emulator listens on port " .. port)
```
