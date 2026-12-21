# mcp
Lets a plugin add its own tools and resources to noobWarrior's Model Context Protocol (MCP) server, so external AI clients and tools can call into your plugin alongside the built-in Core and SDK tools.

Reading state (`IsRunning`, `HasTool`, `HasResource`, `GetToolCount`, `GetResourceCount`) needs no permission. Adding or removing tools and resources needs the [Mcp](/api/luau/enums/Permission) permission in your manifest.

Every tool and resource remembers which plugin registered it. A user plugin can replace or remove its own entries, but it cannot overwrite or unregister tools owned by noobWarrior, the SDK, or another plugin. When your plugin is unmounted, everything it registered is removed automatically.

MCP handlers run on the same event loop as the rest of noobWarrior, so each call has a 10-second execution limit. If a tool needs to wait on the network or a running game server, set `Async = true` and call the `reply` callback once the answer comes back. See [MCP Server](/internals/mcp) for how the server itself works.

# Functions
| Function | Description |
| --- | --- |
| [RegisterTool](/api/luau/libraries/mcp/RegisterTool) | Adds or replaces a tool on the MCP server. |
| [UnregisterTool](/api/luau/libraries/mcp/UnregisterTool) | Removes a tool by name. |
| [RegisterResource](/api/luau/libraries/mcp/RegisterResource) | Adds or replaces a resource on the MCP server. |
| [UnregisterResource](/api/luau/libraries/mcp/UnregisterResource) | Removes a resource by URI. |
| [HasTool](/api/luau/libraries/mcp/HasTool) | Reports whether a tool with that name is registered. |
| [HasResource](/api/luau/libraries/mcp/HasResource) | Reports whether a resource with that URI is registered. |
| [IsRunning](/api/luau/libraries/mcp/IsRunning) | Reports whether the HTTP MCP server is currently listening. |
| [GetToolCount](/api/luau/libraries/mcp/GetToolCount) | Returns how many tools are registered right now. |
| [GetResourceCount](/api/luau/libraries/mcp/GetResourceCount) | Returns how many resources are registered right now. |

# Example
```luau
mcp.RegisterTool({
    Name = "greet_player",
    Description = "Builds a short greeting for a player name.",
    InputSchema = {
        type = "object",
        properties = {
            name = { type = "string", description = "Player name." },
        },
        required = { "name" },
    },
    Annotations = { ReadOnlyHint = true, IdempotentHint = true },
    Handler = function(args)
        return { message = "Hello, " .. tostring(args.name or "world") .. "!" }
    end,
})
```
