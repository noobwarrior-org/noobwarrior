```luau
core.GetAvatarRulesJson(robloxDefaults: boolean?): string
```

# Description
Returns the avatar rules that `/v1/avatar-rules` serves, as JSON: which avatar types players may use, the range of each body scale, how many of each kind of item can be worn and the body colour palette. The server's `emu.avatar.*` settings are applied.

# Arguments
1. `robloxDefaults: boolean?`: if `true`, Roblox's own rules without the server's settings.

# Returns
The rules as a JSON string.

# Example
```luau
local rules = json.parse(core.GetAvatarRulesJson())
for _, t in ipairs(rules.wearableAssetTypes) do
    print(t.name, t.maxNumber)
end
```
