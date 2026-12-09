```luau
core.RunConsoleCommand(command: string, userId: number?): (boolean, string)
```

# Description
Runs one or more noobWarrior console commands in a new [Console](/api/luau/classes/Console) and returns the captured output. Multiple lines in `command` run in order, skipping blank lines.

Each call starts with a fresh console, so a prompt opened by a command like `lua` is gone when the call returns. Use [core.OpenShellSession](/api/luau/libraries/core/OpenShellSession) when the next line should go to the same prompt.

When `emu.auth.enabled` is true and `userId` is passed, the console runs as that account and enforces each command's permission rank. If the account doesn't exist or is banned, the call fails without running the command.

# Arguments
1. `command: string`: the command line (or newline-separated lines) to run.
2. `userId: number?`: optional user id to run as when account authentication is enabled.

# Returns
1. `ok: boolean`: `true` if every command ran without error.
2. `output: string`: everything the commands printed.

# Example
```luau
local ok, output = core.RunConsoleCommand("help", 1)
if ok then
    print(output)
else
    print("Command failed:", output)
end
```
