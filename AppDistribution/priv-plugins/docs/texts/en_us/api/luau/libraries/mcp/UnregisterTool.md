```luau
mcp.UnregisterTool(name: string): boolean
```

# Description
Removes a tool from the MCP server. Needs the `Mcp` permission.

A user plugin can only remove tools it registered itself; trying to remove a Core, SDK, or other plugin's tool raises an error.

# Returns
`true` if the tool existed and was removed, or `false` if no tool had that name.
