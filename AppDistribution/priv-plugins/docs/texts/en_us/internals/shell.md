# Shell
The shell is the command line you get in the CLI (`noobwarrior` on Linux and BSD, `noobwarrior-cli` elsewhere), over SSH and in the control panel. Everything it runs goes through a `Console` (`Console/Console.h`), and each place that offers a shell makes its own: the CLI makes one for its terminal, the SSH server one per session, and the control panel one per open terminal.

# Consoles
A console reads one line at a time through `SubmitLine()` and writes to whatever `std::ostream` it was given. It doesn't read input itself, so the program hosting it decides where lines come from. The CLI hands over lines from a thread reading stdin, and the SSH server hands over lines from the network.

A console starts out as the host, meaning someone at the machine itself, who may run anything. `SetUser()` signs it in as an account instead, and from then on each command checks that account's rank against the permission it was registered with. `help` only lists the commands the user can run.

`SetInteractive(false)` turns off the welcome text and prompts for scripts. `GetFailedCount()` counts lines that named an unknown command, were refused, or failed some other way, which is where the CLI's and SSH's exit codes come from.

A command can take over the console's input with `PushMode()` until it calls `PopMode()`. The Luau prompt works this way. A mode can also handle `Interrupt()` (Ctrl+C) to drop half-typed input, and `EndOfInput()` (Ctrl+D) leaves the current mode or, with none left, stops the console.

# Commands for running a server
`account`, `db` and `server` are registered in every console, so they work the same in the CLI, over SSH and in the control panel. Each is a single `Command` that picks a subcommand from its first argument. `Console` gates the whole command on one permission (`access.control_panel` for `account` and `server`, `control_panel.execute` for `db`), and each subcommand then checks its own permission. `account` follows the website's rules on top of that: you can only manage accounts below your own rank, and only give out ranks below it. The host skips those checks.

`account` writes to the master database directly and records each change in `AuditLog` under the actor's name, or "Shell" for the host. A ban or a new password also deletes the account's login sessions and auth tickets. `AuthUtil::SetLocalAccountPassword()` does the password part, so other code can use it too.

`db` goes through `EmuDbManager` and calls `SaveMountsToRegistry()` after each change, the way the Database dialog does. A database a plugin requires can't be unmounted.

# The control socket
The CLI listens on a Unix socket, `<userdata>/control.sock` by default, whenever it starts the emulator (in `--service` mode or with an interactive shell). This lets `-c` and `--attach` run commands in a server that's already running, instead of opening the same databases and registry in a second process.

The listener runs on the core's event loop like everything else. Each connection gets its own non-interactive console running as the host. The socket is created with mode 0660, so access to it is controlled by file permissions. The server reads newline-terminated lines, runs each one, and sends back its output followed by a line made of `\x1e` and the console's failure count so far. The client prints everything up to that line, then sends the next command. It exits with 1 if the last count it got was above zero. The server closes the connection once the console stops (after `exit`) and its output has been sent.

On startup, if the socket file exists and something answers on it, the new process leaves it alone and runs without one. If nothing answers, it's a leftover from a crash, so it's deleted and replaced. The file is removed on a clean shutdown. Windows builds have no control socket.

# systemd
`--service` sends `READY=1` to `$NOTIFY_SOCKET` once the core is up, and `STOPPING=1` when it begins to shut down. That's all `Type=notify` needs, and it's done with one datagram, so there's no dependency on libsystemd. If `WATCHDOG_USEC` is set, a timer on the event loop sends `WATCHDOG=1` at half that interval. A loop that gets stuck stops sending, and systemd restarts the service. SIGHUP calls `Core::RestartServerEmulator()`. `--print-systemd-unit` writes a unit with the executable's real path, read from `/proc/self/exe` on Linux.

# Line editing
A terminal on the other end of an SSH connection sends each key as it's pressed and shows only what it's sent back. Nothing in between edits the line the way a local terminal does, so `LineEditor` (`Shell/LineEditor.h`) does it. It echoes typing and handles backspace, Delete, the arrow keys, Home and End, history, and Ctrl+A, E, K, U, W, C and D.

It never needs to know how long the prompt is. Every redraw moves the cursor left by however far it is into the line, rewrites the line and clears what's left over. A line wider than the terminal can redraw wrongly, since the editor doesn't know the terminal's width.

The editor only deals in bytes in and bytes out, so the SSH server and the control panel both use it.

# The SSH server
`SshServer` (`Shell/SshServer.h`) uses libssh 0.12. It's left out of Android builds. Core starts it when `shell.ssh.enabled` is set and the emulator is set to start (so `--no-shell` scripts don't start it). It listens on `shell.ssh.address` and `shell.ssh.port`, 2222 by default.

## Sharing the event loop
Like the HTTP servers, it runs on the core's libevent loop and has no thread of its own. libevent's listener accepts each connection and hands the socket to libssh with `ssh_bind_accept_fd`. The session is non-blocking, and an event on the socket, plus a timer every 250 ms, calls `Connection::Pump()`. That polls libssh without waiting and then does whatever the callbacks asked for.

The callbacks only set flags, and `Service()` acts on them once libssh has returned. That way libssh has already queued its reply to a shell or exec request before the shell starts writing. A session closed from inside a callback would also leave libssh holding freed memory.

Output goes into a buffer and is written no faster than the client's window allows. Whatever doesn't fit waits for libssh's "won't block" callback. Writing more than the window would make libssh wait for the client inside the call, which would stall every server in the process. A client that stops reading is disconnected once 4 MB is waiting for it.

## Signing in
Only password logins are offered. `AuthUtil::CheckPassword()` looks the account up in the master database the same way the website does. The account mustn't be banned, and its rank must meet `emu.permissions.shell` (200 by default). The console is then signed in as that account, so each command still checks the rank on its own.

A refused login shows its reason as an SSH banner, which clients print above the password prompt. libssh can't send an empty list of sign-in methods, so the server then offers only `hostbased`, which clients don't try unless told to. They give up and disconnect themselves. Hanging up from this end instead could reset the connection before the refusal arrives, because Windows resets a socket that's closed with unread data.

Each connection gets three passwords, then `hostbased` only. An address with ten wrong passwords in 15 minutes has its connections closed as soon as they're accepted until that window runs out. A connection that hasn't signed in after 60 seconds is closed. Looking up a name that doesn't exist still runs the hash, so how long a refusal takes doesn't reveal which names exist.

## Sessions
Each session channel gets its own console. What it does depends on what the client asked for:

- **A terminal (`ssh host`)**: an interactive console with a `LineEditor`. Output has `\n` turned into `\r\n`, since nothing on the other end does that.
- **No terminal (`ssh -T host < script`)**: the quiet mode `--no-shell` uses. Lines are split on newlines, and the session ends when the input does.
- **A command (`ssh host help`)**: runs that one line.

When a console stops, the server finishes sending its output, then sends an exit status of 1 if anything failed (0 otherwise) and closes the channel. Port forwarding, SFTP and agent forwarding are all refused.

## Host key
The first start makes an Ed25519 key at `<userdata>/ssh/host_ed25519_key`. Every start logs its SHA256 fingerprint, which people can compare with what their client shows the first time it connects. Deleting the file makes a new key, and every client will warn that the key changed.

# The shell in the control panel
The control panel's Shell section is the same shell in an [xterm.js](https://xtermjs.org/) terminal, which `http-base` ships in `static/vendor/xterm/` so it works without internet access. It's on both the emulator's site and the master server's, since both use `http-base`'s control panel.

## Opening one
The user confirms their password first. The page posts it to `/v1/shell/ticket`, which calls `core.MintShellTicket()`. That checks the password, bans and `emu.permissions.shell` the same way the SSH server does, and returns a ticket that opens one shell and expires after 60 seconds. Someone holding a stolen session cookie still can't get a shell without the password.

The page then opens a WebSocket to `/v1/shell/socket?ticket=...`. That route also needs a signed-in session, and its page calls `open_shell(ticket)`. That reaches `OpenShell` on the request in `RootHandler`, which hands the request to `WebShell::Open()` (`Shell/WebShell.h`). `WebShell` uses libevent's own WebSocket support (`evws_new_session`). It also refuses a handshake whose `Origin` doesn't match its `Host`, since browsers send cookies with WebSocket handshakes from any site.

Upgrading frees the request on the spot. `RootHandler` marks the request as answered, and after that `AddHeader`, `RemoveHeader` and the reply functions do nothing, so the rest of the page can't touch freed memory.

## Talking to it
The browser sends keys as text messages, exactly as xterm.js reports them. They go through a `LineEditor` into the console, like an SSH session with a terminal. Output goes back as binary messages, because a flush can split a UTF-8 character and a text message has to be whole UTF-8. xterm.js decodes the bytes itself.

`exit` or Ctrl+D closes the socket with code 1000. If the browser stops reading and 4 MB of output is waiting, the shell is closed. At most 16 can be open at once.

A command can stop the HTTP server the socket belongs to, which frees the socket while that command is still running. The session is marked busy while it handles a message, and is only removed once the message is done.
