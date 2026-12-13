```luau
reg.ListKeys(): { string }
```

# Description
Returns the dotted path of every key that holds a value, sorted. The control panel's Registry section uses it to list every setting.

A table whose keys are all plain names, like `emu.auth`, is a group rather than a value, so its keys are listed instead of it. Any other table counts as one value: a list like `emu.roles`, or a table keyed by something other than a name. An empty table is listed only if it has a comment, since the registry drops empty tables when it saves.

# Example
```luau
for _, key in ipairs(reg.ListKeys()) do
    if key:sub(1, 9) == "myplugin." then
        print(key, reg.GetKeyValue(key))
    end
end
```
