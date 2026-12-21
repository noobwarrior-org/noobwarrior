```luau
mcp.UnregisterResource(uri: string): boolean
```

# Description
Removes a resource from the MCP server. Needs the `Mcp` permission.

A user plugin can only remove resources it registered itself.

# Returns
`true` if the resource existed and was removed, or `false` if nothing was registered under that URI.
