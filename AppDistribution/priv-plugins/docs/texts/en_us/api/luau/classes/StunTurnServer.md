# StunTurnServer
A built-in STUN and TURN server backed by `libjuice`. The master server plugin uses it to help players behind strict NAT connect to each other when direct peer-to-peer hole punching fails.

Creating or starting a `StunTurnServer` requires the `net.server` permission. Any server a plugin starts is automatically stopped when that plugin unloads.

# Constructors
## StunTurnServer.new
```luau
StunTurnServer.new(): StunTurnServer
```

Creates a stopped STUN/TURN server.

# Static functions
## StunTurnServer.Token
```luau
StunTurnServer.Token(bytes: number): string
```

Generates `bytes` cryptographically random bytes (clamped to 32 bytes at most) and returns them as lowercase hexadecimal. Useful for room secrets, session IDs, and join codes.

# Methods
## Start
```luau
StunTurnServer:Start(options: {
    Host: string,
    Port: number,
    Begin: number,
    End: number,
    Max: number
}): boolean
```

Starts listening for STUN and TURN traffic on UDP `Port`, allocating media relay sockets between `Begin` and `End` (inclusive) and advertising `Host` in issued ICE URIs. `Max` sets the maximum number of simultaneous TURN allocations.

Returns `true` if the server started, or `false` if the port couldn't be bound, the options were invalid, or the build was compiled without ICE/TURN support.

## Stop
```luau
StunTurnServer:Stop()
```

Stops the server and drops all active allocations and credentials.

## Stats
```luau
StunTurnServer:Stats(): (boolean, number, number)
```

Returns three values: whether the server is currently running, the UDP port it bound to, and how many unexpired credentials are currently active.

## IssueCredentials
```luau
StunTurnServer:IssueCredentials(ttlSeconds: number, quota: number?): (string, string, { string })
```

Mints a fresh short-lived TURN username and password valid for `ttlSeconds` (1 to 86400), with an allocation limit of `quota` (1 to 64, defaults to 4). Returns `(username, password, iceUris)`, where `iceUris` holds `{ "stun:<host>:<port>", "turn:<host>:<port>?transport=udp" }`.

If the server isn't running or the active credential cap is reached, returns empty strings and an empty table.

# Example
```luau
local relay = StunTurnServer.new()
if relay:Start({
    Host = "play.example.org",
    Port = 3478,
    Begin = 49201,
    End = 49400,
    Max = 128,
}) then
    local user, pass, uris = relay:IssueCredentials(3600, 4)
    print("Issued TURN creds for", uris[2], "as", user)
end
```
