```luau
core.IsLoopback(ip: string): boolean
```

# Description
Returns `true` if `ip` is a loopback address belonging to this machine, such as `127.0.0.1` or `::1`. Use it with `req.PeerIp` in an [HttpServer:AddHandler](/api/luau/classes/HttpServer#addhandler) callback when an endpoint should only answer local game servers.

# Arguments
1. `ip: string`: an IP address string, usually `req.PeerIp`.

# Returns
`true` if `ip` is a non-empty loopback address, `false` otherwise.

# Example
```luau
emu:AddHandler("/emu/v1/local-only", function(req)
    if not core.IsLoopback(req.PeerIp) then
        req:SendError(404, "Not Found")
        return
    end
    req:SendReplyString(200, nil, "ok")
end)
```
