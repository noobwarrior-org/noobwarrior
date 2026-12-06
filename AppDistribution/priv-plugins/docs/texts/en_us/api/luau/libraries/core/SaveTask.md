```luau
core.SaveTask(task: Task, ownerId: number?): (string?, string)
```

# Description
Creates a task when `id` is missing, or changes the one with that id. A task is a table shaped like the ones in `tasks.luau`, with snake_case keys: `id`, `name`, `description`, `enabled`, `trigger`, `action` (`"command"`, `"luau"` or `"builtin"`), `script`, `builtin`, `option`, `owner_id`, `created`, `last_run` and `last_ok`. `trigger` has a `kind` (`"interval"`, `"daily"`, `"startup"` or `"manual"`), `minutes` for an interval, and `hour`, `minute` and `days` (0 is Sunday) for a daily trigger. See [Task scheduler](/internals/task-scheduler). A built-in task only takes `enabled`, `trigger` and `option`; what it does can't change.

# Arguments
1. `task: Task`: the task.
2. `ownerId: number?`: whose rank its commands run with, normally the account saving it. Leaving it out makes it run as the host, with no limits.

# Returns
The task's id and an empty string, or `nil` and a reason that can be shown to the user.

# Example
```luau
local id = core.SaveTask({
    name = "Nightly hello",
    action = "command",
    script = "help",
    trigger = { kind = "daily", hour = 2, minute = 30, days = { 1, 2, 3, 4, 5 } },
}, _USER.Id)
```
