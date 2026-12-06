```luau
core.GetTask(id: string): Task?
```

# Description
One task, the same as from `GetTasks`, plus `runs`: its last 10 runs, newest first, each with `started`, `duration_ms`, `ok`, `reason` and `output`.

# Arguments
1. `id: string`: the task's id.

# Returns
The task, or `nil` if there's no task with that id.

# Example
```luau
local task = core.GetTask("builtin.backup")
print(task.runs and task.runs[1].output)
```
