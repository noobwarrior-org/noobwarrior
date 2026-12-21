```luau
mcp.RegisterTool(definition: { [string]: any })
```

# Description
Adds a tool to noobWarrior's MCP server, or replaces one you already registered under the same name. Needs the `Mcp` permission.

| Key | Required | Meaning |
| --- | --- | --- |
| `Name` | yes | Unique tool name shown in `tools/list`. |
| `Description` | no | Plain-English summary of what the tool does. |
| `InputSchema` | no | JSON Schema table describing the `arguments` object. Defaults to an empty object schema. |
| `Annotations` | no | Optional MCP hints: `ReadOnlyHint`, `DestructiveHint`, `IdempotentHint`, `OpenWorldHint`. |
| `Async` | no | Set `true` if the tool answers later via a callback instead of returning right away. |
| `Handler` | yes | Called when a client runs the tool. |

# Returning a result
For a normal (synchronous) tool, `Handler(args)` receives the parsed JSON arguments as a Luau table and can return:

* A string — sent back as a single text block.
* A plain table — serialized as JSON and sent as both text and `structuredContent`.
* A result table carrying any of `Text`, `IsError`, `StructuredContent`, `Image`, or `Images`.

An image entry is `{ DataBytes = rawBytes, MimeType = "image/png" }` (noobWarrior base64-encodes it for you) or `{ Data = base64String, MimeType = "image/png" }`.

When `Async = true`, `Handler(args, reply)` gets a second `reply` function. Call `reply(result)` later with any of the same result shapes above.

# Permissions inside a handler
The handler keeps your plugin's own permissions, not the MCP server's. If your handler calls `core.GetMasterDatabase()` or `os.Screenshot()`, your plugin still needs `Database` or `ScreenRecord` in its manifest.

# Example
```luau
mcp.RegisterTool({
    Name = "avatar_preview",
    Description = "Renders a user's avatar headshot as a PNG.",
    InputSchema = {
        type = "object",
        properties = {
            user_id = { type = "integer" },
        },
        required = { "user_id" },
    },
    Annotations = { ReadOnlyHint = true },
    Handler = function(args)
        local png, err = render.Avatar({ user_id = args.user_id }, { view = "headshot", size = 256 })
        if not png then
            return { IsError = true, Text = tostring(err) }
        end
        return {
            Text = "Rendered avatar for user " .. tostring(args.user_id),
            Image = { DataBytes = png, MimeType = "image/png" },
        }
    end,
})
```
