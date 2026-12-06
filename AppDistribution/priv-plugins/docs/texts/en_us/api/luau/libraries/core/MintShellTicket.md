```luau
core.MintShellTicket(name: string, password: string): (string?, string)
```

# Description
Checks an account's password and, if the account may use the shell, returns a one-time ticket for opening it. The control panel uses this so that someone holding a stolen session cookie still can't get a shell without the password.

A ticket opens one shell, through `open_shell` in an LHP page, and expires after 60 seconds. The account mustn't be banned, and its rank must meet `emu.permissions.shell`.

# Arguments
1. `name: string`: the account's name.
2. `password: string`: its password.

# Returns
The ticket and an empty string, or `nil` and a reason that can be shown to the user.

# Example
```luau
local ticket, reason = core.MintShellTicket(_USER.Name, _POST["password"] or "")
if ticket == nil then
    die(json.stringify({ Error = reason }))
end
```
