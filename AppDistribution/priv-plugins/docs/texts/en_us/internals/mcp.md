# MCP Server
noobWarrior includes a built-in Model Context Protocol server (`Mcp/McpServer.h`) so external AI tools and scripts can inspect and drive a running instance over local HTTP without scraping logs or touching files behind its back.

It is off by default. Turn it on in Settings (`mcp.enabled`) or in `registry.luau`; by default it listens at `http://127.0.0.1:9090/mcp`.

# Transport and security
The server speaks the stateless Streamable HTTP profile of MCP `2026-07-28`: every call is a single JSON-RPC 2.0 `POST /mcp` request carrying an `MCP-Protocol-Version: 2026-07-28` header. `GET` and `DELETE` are rejected with 405, and `server/discover` replaces session negotiation.

Because MCP tools can run SQL, launch engines and drive the shell, the server locks down who can reach it:

* Listening on a non-loopback address is refused unless `mcp.token` is set.
* When `mcp.token` is set, every request must send `Authorization: Bearer <token>`, compared in constant time.
* Requests that send a browser `Origin` header are rejected with 403 unless the origin is `localhost`, `127.0.0.1` or `[::1]` (DNS rebinding guard).
* `registry_get` refuses to read secret keys (`mcp.token`, `email.smtp.password`), `registry_list` redacts them, and `registry_set` refuses to change protected keys.
* `db_query` and `sdk_query_sql` default to `read_only = true`, enforced through SQLite's own `sqlite3_set_authorizer` so stacked statements, writes and mutating PRAGMAs are rejected before execution.

# Where tools come from
`McpServer` is created by `Core` before plugins execute, and three layers register onto it:

* **Core** (`McpServer.cpp` and `McpCoreTools.cpp`): emulator lifecycle, databases, structured asset queries, `.rbxl`/`.rbxm` DataModel inspection and editing, engine launches, live game server listings, 3D rendering (`render_asset`, `render_place`, `render_avatar`, returning MCP `image` blocks), logs, registry, plugins and a `shell_run` escape hatch.
* **The Qt SDK** (`QtGui/Sdk/SdkMcp.cpp`): registers while the SDK window is open and unregisters when it closes. Covers open `.nwdb` and plugin projects, undo/redo, open script editor tabs, and docked Studio preview files with `ChangeHistory` undo/redo.
* **Plugins** (through the [mcp](/api/luau/libraries/mcp) Luau library): any plugin granted the `Mcp` permission can register sync or async tools and resources. For example, the built-in `overlay` plugin bridges running Roblox game servers over HTTP so agents can inspect live DataModels, list players and evaluate Luau on a running server.

# Async tools and the event loop
Like the other HTTP servers, `McpServer` runs on Core's libevent loop. Synchronous tools reply right away inside `HandleHttpRequest()`. Tools that need to wait on something outside the loop (such as a running game server polling back) register an `AsyncHandler` instead. `McpServer` keeps track of the pending `evhttp_request`, watches its connection for disconnects, and sends the reply back on the event loop once the handler calls its `reply` callback - or drops it cleanly if the client hung up or the server stopped first.

# Plugin ownership and cleanup
Every tool and resource carries an `Owner` pointer. Non-privileged plugins can only update or remove their own entries, so a user plugin cannot hijack `server_status` or an SDK tool. `PluginManager::Unmount()` calls `UnregisterByOwner()` before freeing the plugin, so no stale Luau callback is ever left behind.
