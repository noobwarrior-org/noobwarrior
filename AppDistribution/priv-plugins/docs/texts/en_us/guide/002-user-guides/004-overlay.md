# Using the in-game overlay
The `overlay` plugin adds an in-game admin console and server-side admin/spawning remotes to game servers hosted by noobWarrior.

## Opening and rebinding
Press `F1` while in a game to show or hide the console. You can change the toggle key by editing `overlay.toggle_key` in `registry.luau`.

## Moving and resizing
Drag the title bar to move the window, and the bottom-right corner to resize it. If the game window shrinks, the console shrinks with it so it stays reachable.

## Permissions
When `emu.auth.enabled` is false, local play grants full overlay access. With accounts enabled, each part of the overlay checks the player's rank against the registry:

| Registry key | Default | What it allows |
| --- | --- | --- |
| `emu.permissions.overlay` | 100 | Opening the overlay, using server admin commands, and calling spawn/tool remotes. |
| `emu.permissions.ban` | 100 | Kicking players from the server console. |
| `emu.permissions.shell` | 200 | Using the Shell tab to run host CLI commands. |
| `emu.permissions.control_panel.execute` | 255 | Running server Luau with the `lua` command. |

Players below `emu.permissions.overlay` never see the overlay.

## Console tabs
Each tab keeps its own output log and Up/Down command history.

1. Game Server (`server>`): runs in-game commands like `kick`, `tp`, `bring`, `goto`, `respawn`, `speed`, `god`, `give`, `time`, `gravity`, `undo`, `clean`, and `lua <code>`. Targets accept `me`, `all`, `others`, `random`, or a partial player name. Server output from `LogService` streams into this tab live.
2. Shell (`shell>`): runs commands on noobWarrior's own console and prints the result. `lua` on its own opens the Luau prompt, and the lines you send after it go there until you type `exit`. This tab only appears if your rank meets `emu.permissions.shell`.
