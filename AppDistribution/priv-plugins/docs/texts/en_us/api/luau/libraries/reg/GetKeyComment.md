```luau
reg.GetKeyComment(key: string): string
```

# Description
Returns the comment attached to `key` with [reg.SetKeyComment](/api/luau/libraries/reg/SetKeyComment), or an empty string if it has none. Comments only exist while noobWarrior runs: whatever declares a setting attaches its comment each time it starts.

# Arguments
1. `key: string`: the dotted path of the key.

# Example
```luau
print(reg.GetKeyComment("emu.http_port"))
```
