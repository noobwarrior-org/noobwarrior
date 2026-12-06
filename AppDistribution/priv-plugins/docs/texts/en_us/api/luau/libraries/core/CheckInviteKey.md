```luau
core.CheckInviteKey(code: string): (boolean?, string)
```

# Description
Checks whether an invite key can be used to make an account right now. It can't if it has been used or has expired, and it stops working when whoever made it is banned or stopped from inviting.

# Arguments
1. `code: string`: the key, as typed.

# Returns
`true`, or `nil` and the reason, written to show to the person signing up.

# Example
```luau
local ok, reason = core.CheckInviteKey(_POST["invite"] or "")
if not ok then
    die(reason)
end
```
