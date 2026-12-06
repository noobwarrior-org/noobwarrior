```luau
core.AvatarAssetTypeKey(name: string): string
```

# Description
Turns an asset type's name from the avatar rules into its key in `emu.avatar.limits`.

# Arguments
1. `name: string`: the type's name, like `"Hair Accessory"`.

# Returns
The snake_case key, like `"hair_accessory"`.

# Example
```luau
reg.SetKeyValue("emu.avatar.limits." .. core.AvatarAssetTypeKey("Hair Accessory"), 2)
```
