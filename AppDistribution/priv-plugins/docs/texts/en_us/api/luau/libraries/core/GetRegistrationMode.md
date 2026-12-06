```luau
core.GetRegistrationMode(): string
```

# Description
Says who can make an account on this server's websites, from `emu.auth.registration`.

# Returns
`"open"`, `"invite"` (only with an invite key) or `"closed"`.

# Example
```luau
if core.GetRegistrationMode() == "invite" then
    print("New players need an invite key.")
end
```
