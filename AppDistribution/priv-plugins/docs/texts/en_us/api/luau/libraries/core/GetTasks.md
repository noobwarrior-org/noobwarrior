```luau
core.GetTasks(): {Task}
```

# Description
Lists every scheduled task, built-in ones included. A task is a table shaped like the ones in `tasks.luau`, with snake_case keys: `id`, `name`, `description`, `enabled`, `trigger`, `action` (`"command"`, `"luau"` or `"builtin"`), `script`, `builtin`, `option`, `owner_id`, `created`, `last_run` and `last_ok`. `trigger` has a `kind` (`"interval"`, `"daily"`, `"startup"` or `"manual"`), `minutes` for an interval, and `hour`, `minute` and `days` (0 is Sunday) for a daily trigger. See [Task scheduler](/internals/task-scheduler). Each also has `trigger_text` (the schedule in words), `next_run` (a Unix time, or 0), `running`, `is_builtin`, and `owner_name` when the owner still exists.

# Returns
The tasks, without their run history.

# Example
```luau
for _, task in ipairs(core.GetTasks()) do
    print(task.name, task.trigger_text, task.enabled)
end
```
