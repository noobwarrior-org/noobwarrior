```luau
mcp.RegisterResource(definition: { [string]: any })
```

# Description
Adds a readable resource to noobWarrior's MCP server, or replaces one you already registered under the same URI. Needs the `Mcp` permission.

| Key | Required | Meaning |
| --- | --- | --- |
| `Uri` | yes | Resource URI such as `"nw://myplugin/status"`. |
| `Name` | no | Short display name. Defaults to `Uri`. |
| `Description` | no | What the resource contains. |
| `MimeType` | no | MIME type returned on `resources/read`. Defaults to `"application/json"`. |
| `Handler` | yes | `function()` returning a string, a table (encoded as JSON), or `nil` when unavailable. |

# Example
```luau
mcp.RegisterResource({
    Uri = "nw://myplugin/stats",
    Name = "My Plugin Stats",
    Description = "Counters kept by this plugin.",
    Handler = function()
        return { requests = 12, active = true }
    end,
})
```
