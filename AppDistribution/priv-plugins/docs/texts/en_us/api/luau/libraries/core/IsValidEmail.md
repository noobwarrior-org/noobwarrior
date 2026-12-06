```luau
core.IsValidEmail(address: string): boolean
```

# Description
Checks whether a string looks like an email address that [SendEmail](/api/luau/libraries/core/SendEmail) would accept: one `@`, a domain without empty parts, and no spaces, control characters or `<>(),;:"[]\`.

# Arguments
1. `address: string`: the address to check.

# Returns
`true` if it can be used.

# Example
```luau
print(core.IsValidEmail("player@example.com")) -- true
print(core.IsValidEmail("player@")) -- false
```
