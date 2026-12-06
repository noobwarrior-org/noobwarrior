```luau
core.SendEmail(message: table, callback: ((ok: boolean, error: string) -> ())?): (boolean?, string)
```

# Description
Sends an email through the SMTP server set up in the control panel's Email section. The email is queued and sent in the background, so this returns straight away.

# Arguments
1. `message: table`: `to` (the address), `subject`, `text` (the plain text body) and, optionally, `html`, sent alongside the text for email programs that show HTML.
2. `callback: function?`: called once the SMTP server has answered, with whether it was sent and, if not, why.

# Returns
`true` if the email was queued, or `nil` and a reason: email is turned off or not set up, the address isn't valid, or too many emails are already waiting.

# Example
```luau
local ok, reason = core.SendEmail({
    to = "player@example.com",
    subject = "Server restart",
    text = "The server restarts at 6 PM.",
}, function(sent, err)
    print(sent and "Sent" or ("Not sent: " .. err))
end)
if not ok then
    print(reason)
end
```
