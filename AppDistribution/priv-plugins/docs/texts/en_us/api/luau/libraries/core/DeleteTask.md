```luau
core.DeleteTask(id: string): boolean
```

# Description
Deletes a task and its history. Built-in tasks can't be deleted, only turned off, and a task that's running has to finish first.

# Arguments
1. `id: string`: the task's id.

# Returns
Whether it was deleted.

# Example
```luau
core.DeleteTask(id)
```
