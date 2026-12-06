# Shell
The shell is the command line you get in `noobwarrior-cli` and over SSH. Everything it runs goes through a `Console` (`Console/Console.h`), and each place that offers a shell makes its own: the CLI makes one for its terminal, and the SSH server makes one per session.

# Consoles
A console reads one line at a time through `SubmitLine()` and writes to whatever `std::ostream` it was given. It doesn't read input itself, so the program hosting it decides where lines come from. The CLI hands over lines from a thread reading stdin, and the SSH server hands over lines from the network.

A console starts out as the host, meaning someone at the machine itself, who may run anything. `SetUser()` signs it in as an account instead, and from then on each command checks that account's rank against the permission it was registered with. `help` only lists the commands the user can run.

`SetInteractive(false)` turns off the welcome text and prompts for scripts. `GetFailedCount()` counts lines that named an unknown command, were refused, or failed some other way, which is where the CLI's and SSH's exit codes come from.

A command can take over the console's input with `PushMode()` until it calls `PopMode()`. The Luau prompt works this way. A mode can also handle `Interrupt()` (Ctrl+C) to drop half-typed input, and `EndOfInput()` (Ctrl+D) leaves the current mode or, with none left, stops the console.

# Line editing
A terminal on the other end of an SSH connection sends each key as it's pressed and shows only what it's sent back. Nothing in between edits the line the way a local terminal does, so `LineEditor` (`Shell/LineEditor.h`) does it. It echoes typing and handles backspace, Delete, the arrow keys, Home and End, history, and Ctrl+A, E, K, U, W, C and D.

It never needs to know how long the prompt is. Every redraw moves the cursor left by however far it is into the line, rewrites the line and clears what's left over. A line wider than the terminal can redraw wrongly, since the editor doesn't know the terminal's width.

The editor only deals in bytes in and bytes out, so the browser terminal can use it too.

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
