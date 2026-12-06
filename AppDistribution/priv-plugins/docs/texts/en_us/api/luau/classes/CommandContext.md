# CommandContext
Passed to a command registered with [Console:RegisterCommand](/api/luau/classes/Console). It holds what the user typed and lets the command answer.

# Properties
| Property | Type | Description |
| --- | --- | --- |
| `Args` | `{ string }` | The words typed after the command name, split on spaces. |
| `User` | `{ Id: number, Name: string, DisplayName: string, Rank: number }?` | The account the shell is signed in as, or `nil` for someone at the host machine itself. |

# Methods
## Reply
```luau
CommandContext:Reply(message: string)
```

Prints `message` in the shell the command was typed into.

## HasPermission
```luau
CommandContext:HasPermission(permission: string): boolean
```

Whether whoever typed the command has a permission under `emu.permissions`. Always true for someone at the host machine.
