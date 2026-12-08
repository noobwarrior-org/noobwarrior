# Task scheduler
`TaskScheduler` (`TaskScheduler.h`) runs shell commands, Luau and noobWarrior's own upkeep on a schedule. Core makes it at the end of startup, after the servers and plugins, so startup tasks find everything running. Like the servers, it doesn't start for a `--no-shell` script. It runs on the event loop, ticking every 10 seconds, so it works the same in the desktop app and the CLI.

The control panel's Task Scheduler section manages it through `/v1/tasks/*` and the `core` task functions, such as [GetTasks](/api/luau/libraries/core/GetTasks). It needs `emu.permissions.control_panel.execute`.

# tasks.luau
Tasks and their last 10 runs are kept in `<userdata>/tasks.luau`, a Luau file that returns a table, like `registry.luau`. Its keys are snake_case, and the `core` task functions use the same tables:

```luau
return {
    tasks = {
        {
            id = "task.3f9a1c2b7d4e",
            name = "Nightly hello",
            enabled = true,
            action = "command",
            script = "help",
            owner_id = 1,
            trigger = { kind = "daily", hour = 2, minute = 30, days = { 1, 2, 3, 4, 5 } },
        },
    },
}
```

The file is read in an empty environment, so it can only describe data and can't call anything. It's written with `serpent`, to a temporary file that's then moved into place, so a crash while saving can't leave half a file. Built-in tasks only save their settings and history. Their names, descriptions and what they do come from the code.

# Triggers
- `interval` runs every `minutes`. A task that's overdue, say because noobWarrior was closed, runs about 30 seconds later rather than once for every time it missed.
- `daily` runs at `hour`:`minute` local time on the `days` listed, where 0 is Sunday. The next time is worked out with `mktime`, so month ends and daylight saving changes come out right. If a run was missed while noobWarrior was closed, it runs at startup, like Windows' "run as soon as possible after a missed start".
- `startup` runs once each time noobWarrior starts.
- `manual` only runs from Run in the control panel or `core.RunTask`.

# Actions
A `command` task runs its script through a `Console`, one shell command per line, skipping blank lines and lines starting with `#`. A `luau` task runs the whole script as one chunk with `LuaCommand::RunScript()`, in the same environment as the shell's Luau prompt and with the same time limit. Feeding it line by line like the prompt would lose `local`s between lines. Either way, a run fails if any command or line of Luau failed, and its output is whatever the console printed, cut off at 32 KB.

The console runs as the task's owner, the account that last saved it, looked up again on every run. Their rank decides what each command may do, so taking away their rank or banning them also stops their tasks, and a ban stops the task from running at all. The save endpoint refuses to save without a signed-in account, because owner 0 means the host, who may run anything.

# Built-in tasks
These can be turned off or rescheduled, but not deleted:

| Task | Default | What it does |
| --- | --- | --- |
| Clear expired logins | Hourly, on | Deletes `LoginSession` rows unused for longer than `emu.auth.session_ttl_days`, in every database that allows runtime writes. This used to happen on every login. |
| Clear temporary files | Hourly, on | Deletes the file browser's download zips in `cache/zips` once they're an hour old. This used to happen every time a zip was made. |
| Delete old log files | Daily at 4:00, off | Deletes `.log` files older than its option, 30 days by default. The current session's log is never deleted. |
| Back up databases | Daily at 3:00, off | Copies the master database and every database the user mounted into `backups/<date and time>/`, keeping as many backups as its option, 7 by default. |

The backup uses SQLite's online backup API, which copies a consistent snapshot of a database even while it's being written to. It runs on the event loop, so a very large database pauses the servers while it's copied.

Other timed work stays where it is because the emulator needs it whether or not anyone schedules anything: stale game instances are swept whenever the list is read, and idle on-demand game servers are stopped when their own player reports show they're empty.
