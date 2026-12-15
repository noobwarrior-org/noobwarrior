# Running a dedicated server
You don't need the desktop app to host. The command-line app runs the same server with no window, so you can leave it on a spare PC or a VPS, start it at boot with systemd, and make accounts or mount databases without ever opening the website.

On Linux and the BSDs the command-line app is called `noobwarrior` and the desktop app `noobwarrior-gui`. On Windows and macOS they're `noobwarrior-cli` and `noobwarrior`. The examples here use the Linux names.

# Trying it out
Run it with no options and you get the server plus a shell in your terminal:

```sh
./noobwarrior
```

Type `help` to see what you can run. `exit` or Ctrl+D stops the server.

# Installing from a package
The Arch, Debian and Fedora packages install the program to `/opt/noobwarrior` and put `noobwarrior` on your PATH, so leave out the `./` in the examples below. The system service and its `noobwarrior` account are already set up. To start the server:

```sh
sudo systemctl enable --now noobwarrior
```

# Running it as a service
`--service` is the mode meant for running in the background. It starts the server without a shell and logs to stderr. SIGTERM stops it, and SIGHUP restarts the emulator without restarting the whole program. It also tells systemd when it's ready, so `systemctl start` doesn't return until the server is actually up.

The program can write its own unit file, with the right path to itself already filled in. For a server that runs on its own account and starts at boot:

```sh
sudo useradd --system --home-dir /var/lib/noobwarrior --shell /usr/sbin/nologin noobwarrior
./noobwarrior --print-systemd-unit | sudo tee /etc/systemd/system/noobwarrior.service
sudo systemctl daemon-reload
sudo systemctl enable --now noobwarrior
```

Its data (the registry, databases, logs and engines) goes in `/var/lib/noobwarrior`. To configure the server, edit `/var/lib/noobwarrior/registry.luau` and restart it.

If you'd rather run it as yourself and keep your usual noobWarrior folder, make a user unit instead:

```sh
mkdir -p ~/.config/systemd/user
./noobwarrior --print-systemd-unit=user > ~/.config/systemd/user/noobwarrior.service
systemctl --user daemon-reload
systemctl --user enable --now noobwarrior
loginctl enable-linger "$USER"   # keeps it running after you log out
```

From then on it's an ordinary service:

```sh
sudo systemctl status noobwarrior
sudo systemctl reload noobwarrior    # restarts the emulator
sudo systemctl restart noobwarrior
journalctl -u noobwarrior -f          # follow the log
```

A few lines in the unit are commented out because they depend on your setup:

- `WatchdogSec=120` makes systemd restart the server if it stops responding for two minutes. It's off by default because launching a big engine can hold things up for a while.
- `AmbientCapabilities=CAP_NET_BIND_SERVICE` lets the server use ports below 1024, like 80 and 443, without running as root.

# Running commands on a live server
A server started with `--service`, or with no options, also listens on a control socket at `control.sock` in its data folder. Run `noobwarrior -c` while it's up and the command goes to the running server, so you don't need to stop it first:

```sh
sudo -u noobwarrior ./noobwarrior --user-data-dir /var/lib/noobwarrior -c "server status"
```

You can pass `-c` more than once. The exit code is 1 if any of them failed, so this also works in scripts. If no server is running, the commands run in a new process that exits when they're done, without starting the emulator. `--local` always does that, even when a server is running.

`--attach` opens a shell on the running server instead:

```sh
sudo -u noobwarrior ./noobwarrior --user-data-dir /var/lib/noobwarrior --attach
```

Anyone who can open the socket gets full control of the server, the same as if they were sitting at the machine. Only the server's own user and group can use it. To let someone else in, add them to the `noobwarrior` group. You can also put the socket somewhere else with `--socket`, as long as the path stays under about 100 characters.

On Windows, `-c` always runs in a new process and `--attach` isn't available.

# Managing accounts
`account` works in every shell: this one, SSH and the control panel. Name an account by its name, or by `#` and its id (`#12`).

```sh
account create alice                  # makes an account and prints a random password
account create alice hunter2 admin    # picks the password and rank
account rank alice moderator
account password alice                # sets a new random password and prints it
account password alice --blank        # they log in with the password box left empty
account password alice --none         # they can't log in until they get a new one
account ban alice 7d spamming the forums
account unban alice
account info alice
account list
account delete alice
```

You can give a rank by its number or by its name from `emu.roles`. The start of a name is enough if it's the only one that matches, so `admin` means Administrator and `mod` means Moderator. `account ranks` lists them. With no rank, a new account gets `emu.ranks.default_rank`.

A ban can last a number of hours (`12h`, or just `12`), days (`7d`) or weeks (`2w`), or `permanent`. With no length it's permanent. Everything after the length is the reason. Banning someone, or changing their password, signs them out everywhere. `account logout alice` does just that without banning them.

Passwords with spaces in them can't be typed on the command line. Leave the password out and use the random one it prints. `account list` marks accounts that have no password.

Every change shows up in the control panel's audit log under the name "Shell".

## Staff using the command
Over SSH or in the control panel, `account` follows the same rules as the website. You need `emu.permissions.users.rank` to change ranks and `emu.permissions.ban` to ban. You can only manage people below your own rank and only give out ranks below it. Creating, deleting and setting passwords need `emu.permissions.control_panel.execute`. The local terminal and the control socket count as the host, so they can do everything.

## Your first admin
On a fresh server, make yourself an account and give it the top rank:

```sh
noobwarrior -c "account create yourname - operator"
```

For the system service, run it as the service's user and point it at the service's data, like the examples above: `sudo -u noobwarrior ./noobwarrior --user-data-dir /var/lib/noobwarrior -c "..."`. Then sign in on the website and change the password to one you'll remember.

# Managing databases
`db` controls which databases are mounted. The one at the top of the list, index 0, is the master database, where accounts live.

```sh
db list                    # what's mounted, in order
db available               # .nwdb files in the databases folders that aren't mounted
db mount mygame            # mounts databases/mygame.nwdb, creating it if it doesn't exist
db mount /path/to/x.nwdb 1 # mounts a file at index 1
db move mygame 0           # makes it the master database
db info mygame
db vacuum master           # shrinks the file after deleting a lot
db unmount mygame
```

A database can be named by its index, its file name, or its file name without `.nwdb`. Mounting, moving and unmounting are saved to `databases.mounted` in your registry, so they last after a restart.

If you change mounts with `--local` while the server is running, the server overwrites them when it stops, because it saves its own copy of the registry. Change them through the running server instead.

# Checking on it
`server` (or `status`) shows whether the emulator is running and on which ports, the master database, how many accounts there are, and which game servers and Studios the server has started. `server restart`, `server stop` and `server start` control the emulator without restarting the program.

# Reverse proxies and tunnels
If you put the server emulator behind a reverse proxy or an HTTP tunnel like Cloudflare Tunnel, set `emu.public_url` to the address players and master servers should reach it at (for example `https://emu.example.com`). You can set it in `registry.luau` or in the desktop app under **Settings > Server Emulator > Public URL**. When the emulator announces itself to a master server or registers as a Workshop volunteer, it advertises that host and port instead of your detected IP and `emu.https_port`. Leave it blank if you expose the emulator directly.

If your master server also sits behind a reverse proxy or tunnel, set `master.domain` and `master.public_url` to its public address, and add the proxy's address to `master.trusted_proxies` (for a local proxy or `cloudflared`, `{ "127.0.0.1", "::1" }`). Otherwise the master sees every announcing emulator as coming from the proxy's IP.

HTTP tunnels only carry the website and API traffic. Roblox game servers talk over UDP, so players still need a UDP route to the game ports: either forward them on your router or use a UDP-capable tunnel, and set `emu.public_ip` to the address players should connect to.

# Options
| Option | What it does |
| --- | --- |
| `-c`, `--command <line>` | Runs a shell command and exits. You can pass it more than once. |
| `--attach` | Opens a shell on the running server. |
| `--local` | Runs `-c` commands in a new process even if a server is running. |
| `--service` | Runs in the background for systemd. |
| `--no-shell` | Reads commands from stdin without prompts, and doesn't start the emulator. |
| `--user-data-dir <dir>` | Where to keep data. You can also set `NOOBWARRIOR_USER_DATA_DIR`. |
| `--install-data-dir <dir>` | Where to find the files that ship with noobWarrior. Defaults to the program's own folder. |
| `--socket <path>` | Where the control socket goes. |
| `--print-systemd-unit[=system\|user]` | Prints a systemd unit and exits. |
| `-v`, `--version` | Prints the version. |
| `-h`, `--help` | Lists these options. |
