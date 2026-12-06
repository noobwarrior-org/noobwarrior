```luau
core.UseInviteKey(code: string, newUserId: number): boolean
```

# Description
Marks an invite key as used by a new account and records who invited that account, for the invite tree. Check the key with [CheckInviteKey](/api/luau/libraries/core/CheckInviteKey) before making the account.

# Arguments
1. `code: string`: the key, as typed.
2. `newUserId: number`: the account just made with it.

# Returns
`false` if the key was already used.

# Example
```luau
core.UseInviteKey(invite, newUser.Id)
```
