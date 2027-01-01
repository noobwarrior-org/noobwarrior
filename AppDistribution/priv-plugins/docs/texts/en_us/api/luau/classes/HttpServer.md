# HttpServer
A web server. Plugins create one to serve their own site, as the master server plugin does. The [emu](/api/luau/globals/emu) global is a [ServerEmulator](/api/luau/classes/ServerEmulator), which is an HttpServer, so everything here works on it too.

The server only runs while noobWarrior's event loop is running, which the desktop app takes care of.

# Constructors
## HttpServer.new
```luau
HttpServer.new(logName: string): HttpServer
```

Creates a stopped server. `logName` labels its messages in the log.

# Methods
## Start
```luau
HttpServer:Start(port: number): number
```

Starts serving plain HTTP on `port`, on every network interface. Returns 1 if it started and 0 if it was already running.

## StartSecure
```luau
HttpServer:StartSecure(port: number): number
```

Starts serving HTTPS on `port`, using the paths configured by [SetTlsCertificates](#settlscertificates) or falling back to `cert.pem` and `key.pem` in the `ssl` folder of the user's data directory. Returns 1 if it started, 0 if it was already running, and a negative number if the certificate or key couldn't be loaded or the port couldn't be bound.

## SetTlsCertificates
```luau
HttpServer:SetTlsCertificates(certPath: string, keyPath: string): boolean
```

Overrides the PEM certificate chain (including intermediates) and matching private key used by [StartSecure](#startsecure). Pass empty strings for both to go back to the default emulator certificate. Must be called while HTTPS is stopped, and requires a privileged plugin. Returns `false` if HTTPS is already running or only one of the two paths is empty.

## OnMaintenance
```luau
HttpServer:OnMaintenance(callback: () -> ())
```

Registers a periodic maintenance callback that runs on Core's event loop every five seconds until the plugin unloads. Used by the master server to sweep expired rooms, listings, and rate-limit buckets. Requires a privileged plugin.

## Stop
```luau
HttpServer:Stop(): number
```

Stops serving plain HTTP. `StopSecure()` does the same for HTTPS.

## MountVolume
```luau
HttpServer:MountVolume(root: string, path: string)
```

Serves the files in `path` under the URL path `root`. A relative `path` is resolved against your plugin, so `"/static"` means the `static` folder in your plugin. Several plugins can mount at the same `root`: their files are layered together.

Raises an error if the folder can't be mounted.

## UnmountVolume
```luau
HttpServer:UnmountVolume(root: string, path: string)
```

Stops serving a folder mounted with [MountVolume](#mountvolume). Pass the same `root` and `path`.

## GetVfs
```luau
HttpServer:GetVfs(): VirtualFileSystem
```

Returns the layered [VirtualFileSystem](/api/luau/classes/VirtualFileSystem) of everything mounted on the server.

## AddHandler
```luau
HttpServer:AddHandler(route: string, callback: (req: HttpRequest) -> ())
```

Registers a Lua handler for `route`, such as `"/emu/v1/overlay/auth"` or `"/items/:id"`. Route handlers run after built-in C++ handlers and before [OnRequest](#events) listeners, so a plugin can add routes to a shared server like [emu](/api/luau/globals/emu) without being shadowed by another plugin's catch-all listener.

Named `:param` segments in `route` are passed to `callback` in `req.Params`. If `callback` returns without sending a reply, the server answers with an empty `200 OK`.

# Events
Each of these is a [Signal](/api/luau/classes/Signal).

| Event | Parameters | Fires |
| --- | --- | --- |
| `OnRequest` | [HttpRequest](/api/luau/classes/HttpRequest) | For each request that no built-in handler answered. |
| `PreStart` | `secure: boolean` | Just before the server starts. |
| `PostStart` | `secure: boolean` | Just after the server starts. |
| `PreStop` | `secure: boolean` | Just before the server stops. |
| `PostStop` | `secure: boolean` | Just after the server stops. |

`secure` is `true` for the HTTPS side and `false` for plain HTTP.

# Example
```luau
local server = HttpServer.new("MyServer")
server:MountVolume("/", "/static")

server.OnRequest:Connect(function(req)
    if req.Uri == "/time" then
        req:AddHeader("Content-Type", "text/plain")
        req:SendReplyString(200, nil, os.date("%c"))
    end
end)

server:Start(8090)
```

Most plugins pass the server to the `http-base` plugin instead of handling `OnRequest` themselves. It adds routing, sessions, cookies and LHP pages.
