```luau
core.NormalizeInviteKey(code: string): string
```

# Description
Turns an invite key as somebody typed it into the form it's stored in: letters and digits only, in upper case.

# Arguments
1. `code: string`: the key as typed.

# Returns
The normalized key.

# Example
```luau
print(core.NormalizeInviteKey("abcd-efgh-jkmn-pqrs")) -- ABCDEFGHJKMNPQRS
```
