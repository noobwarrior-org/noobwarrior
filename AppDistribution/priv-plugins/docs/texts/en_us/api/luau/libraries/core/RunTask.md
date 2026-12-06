```luau
core.RunTask(id: string): (table?, string)
```

# Description
Runs a task straight away, whether it's enabled or not, and waits for it to finish. The run goes in its history like any other.

# Arguments
1. `id: string`: the task's id.

# Returns
A table with `ok`, `output`, `duration_ms` and `started`, or `nil` and a reason if the task doesn't exist or is already running.

# Example
```luau
local run = core.RunTask("builtin.temp")
print(run.output)
```
