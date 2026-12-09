# ShellSession
A console that stays open between lines. Open one with [core.OpenShellSession](/api/luau/libraries/core/OpenShellSession) when the next line should reach the same prompt.

# Methods
## Run
```luau
ShellSession:Run(command: string): (boolean, string)
```

Feeds one or more newline-separated lines to the console. Returns whether every line succeeded and what they printed; output from earlier calls is not repeated.

## InMode
```luau
ShellSession:InMode(): boolean
```

`true` while an input mode is waiting for more input, such as the Luau prompt opened by `lua`.

## IsRunning
```luau
ShellSession:IsRunning(): boolean
```

`false` after the shell exits or [Close](#close).

## Close
```luau
ShellSession:Close()
```

Stops the session. Later calls to [Run](#run) return `false` and `"Shell session is closed."`.

# Example
```luau
local session = core.OpenShellSession()
if not session then
    return
end

session:Run("lua")
session:Run("total = 40 + 2")
local ok, output = session:Run("print(total)")
print(output)        -- 42
print(session:InMode()) -- true
session:Close()
```
