```luau
core.OpenShellSession(userId: number?): (ShellSession?, string?)
```

# Description
Opens a shell console that stays alive until you call [ShellSession:Close](/api/luau/classes/ShellSession#close) or the shell stops. Lines sent with [ShellSession:Run](/api/luau/classes/ShellSession#run) go to the same console, so an interactive prompt opened by `lua` keeps its mode, globals and unfinished input between calls. Typing `exit` inside that prompt only leaves the prompt; it does not close the session.

When `emu.auth.enabled` is true and `userId` is passed, the session runs as that account and re-checks the account's rank and ban before each line. Without a user id, or with auth off, it runs as the host.

# Arguments
1. `userId: number?`: the account to run as when account authentication is enabled.

# Returns
1. `session: ShellSession?`: the session, or `nil` if the account can't be used.
2. `reason: string`: why the session couldn't be opened, or `nil` on success.

# Example
```luau
local session, err = core.OpenShellSession(1)
if not session then
    print("Couldn't open a shell:", err)
    return
end

session:Run("lua")
session:Run("print('hello')")
print(session:InMode()) -- true, the Luau prompt is still waiting
session:Close()
```
