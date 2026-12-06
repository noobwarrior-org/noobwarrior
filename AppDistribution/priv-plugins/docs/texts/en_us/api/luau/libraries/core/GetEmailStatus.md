```luau
core.GetEmailStatus(): table
```

# Description
Says whether email can be sent and lists the emails sent since noobWarrior started.

# Returns
A table with:

- `enabled`: whether `email.enabled` is on.
- `ready`: whether it's on and has a server and a from address.
- `has_password`: whether an SMTP password is saved.
- `recent`: the last 20 emails, newest first, each with `id`, `time`, `to`, `subject`, `done`, `ok` and `error`.

# Example
```luau
for _, email in ipairs(core.GetEmailStatus().recent) do
    print(email.to, email.subject, email.done and (email.ok and "sent" or email.error) or "sending")
end
```
