```luau
core.SetEmailPassword(password: string): (string?, string)
```

# Description
Saves the password for the SMTP server. It goes in the system keychain, or in `email.smtp.password` when there isn't one. There's no way to read it back from Luau.

# Arguments
1. `password: string`: the password, or an empty string to remove it.

# Returns
Where it was kept, `"keychain"` or `"registry"`, or `nil` and a reason.

# Example
```luau
local where = core.SetEmailPassword("app-password-here")
print("Saved in the " .. where)
```
