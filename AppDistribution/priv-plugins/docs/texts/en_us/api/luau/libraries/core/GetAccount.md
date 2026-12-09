```luau
core.GetAccount(userId: number): Account?
```

# Description
Looks up an account in the master database by its user id, which is how a game server identifies a player when it has no `.ROBLOSECURITY` cookie.

# Arguments
1. `userId: number`: the user id to look up.

# Returns
`nil` if no account with that id exists or the master database isn't open. Otherwise a table with these fields:

| Field | Type | Description |
| --- | --- | --- |
| `Id` | `number` | The user's id. |
| `Name` | `string` | The user's username. |
| `DisplayName` | `string` | The user's display name. |
| `Rank` | `number` | The user's rank on this server, from 0 to 255. |
| `IsGuest` | `boolean` | Whether the user is a guest without an account. |
| `IsFederated` | `boolean` | Whether the account comes from another master server. |
| `IsBanned` | `boolean` | Whether the account has an active ban. |

# Example
```luau
local acct = core.GetAccount(1)
if acct and not acct.IsBanned then
    print(acct.Name, "has rank", acct.Rank)
end
```
