# Hosting for friends
If you just want to hop into a game with a few friends, you don't have to touch your router settings or figure out your public IP address. Pick **Automatic** when you start a server and noobWarrior uses a master server to introduce the two computers to each other directly, falling back to a relay if your router won't play along.

# Starting a game without port forwarding
1. Open **Host Server**, pick the place you want to run, and select a **Master Server**. If that master asks you to sign in, click the sign-in button right there in the dialog.
2. Leave **Connectivity** on **Automatic** (no port forwarding).
3. Pick who should be allowed to join under **Visibility**:
   - **Private (Invite Code Only)** keeps your room off the server list and out of everyone's history. Only people you hand the link or code to can get in.
   - **Friends Only** lets anyone you've added as a friend on that master server see you're playing and click **Join** from their **Friends** tab.
   - **Public (Listed on Master Server)** puts your room on the master's server browser so anyone can jump in.
4. Click **Start Server**.

Once the server is up, the **Server Status** window shows a **Join Code** (something like `NW-K7P4-M9X2`) along with **Copy Code** and **Copy Invite Link** buttons. Send the link to your friends and have them paste it into **Online > Direct Connect**, or open it in their browser and click **Launch noobWarrior**.

Sending just the code works too, as long as your friend has the same master server selected in the Online window, since different master servers can hand out the same code for different games.

On the **Players** tab of the status window, each connected friend shows whether their traffic is going **P2P** (straight between your two computers) or **Relayed** (through the master server's TURN relay), along with their ping and traffic counts.

Keep in mind that your game's own account and guest rules still apply. If a friend gets past the room check and then gets prompted to sign in, check whether guests are enabled in your Server Emulator settings.

# Joining a friend's game
There are four ways to join a room:

- **Invite link:** Click the link in your browser and hit **Launch noobWarrior**, or paste the `https://.../room/...` or `noobwarrior://join?...` link straight into **Online > Direct Connect**.
- **Join code:** Open **Online > Direct Connect** while the right master server is selected and paste `NW-XXXX-XXXX`.
- **Friends tab:** Open **Friends** under your master server in the Online window. Any friend currently hosting a **Friends Only** or **Public** room gets a **Join** button next to their name.
- **Server browser:** Public tunneled rooms show up alongside direct servers with a `[Tunnel]` tag. Double-click one to join.

If you're signed in on a different master server that federates with the room's master, noobWarrior automatically asks your home master for a short-lived voucher so the room's master knows who you are without ever sharing your login cookie.

# When to use Direct mode instead
Automatic mode is built for the desktop app. Switch **Connectivity** to **Direct** in two cases:

- **You're on the same local network (LAN party):** Direct servers send out a small UDP beacon on port `53649` every few seconds so anyone on the same Wi-Fi or Ethernet shows up automatically under **LAN** in the Online window. If your router blocks broadcasts, they can still enter your local IP and HTTPS port (like `192.168.1.12:53640`) in **Direct Connect**.
- **Someone is joining from a web browser:** The WebAssembly browser client connects over WebTransport straight to the host's UDP port, so it can't go through a desktop peer tunnel. Direct mode shows the exact ports to forward in the Host Server dialog.

Choosing **Unlisted** in Direct mode keeps your server off the master server's public list while still letting people on your LAN discover it.

# Running a master server with a relay and real HTTPS
Every master server allows room codes and peer-to-peer hole punching out of the box (`master.tunnel.enabled = true`). Most home routers let peers connect straight to each other using public STUN servers, which costs the master server almost no bandwidth.

Some networks (phone hotspots, carrier-grade NAT, or strict campus/office routers) won't allow direct peer-to-peer UDP. For those players to connect, turn on the built-in TURN relay on your master server. It's off by default because relayed game traffic flows through your server's network connection.

Stop noobWarrior, open `registry.luau` in its data directory, and add these settings inside the `master` table (using your own domain and certificate paths):

```lua
master = {
    autostart = true,
    domain = "play.example.org",
    public_url = "https://play.example.org",
    ssl = {
        cert = "/etc/letsencrypt/live/play.example.org/fullchain.pem",
        key = "/etc/letsencrypt/live/play.example.org/privkey.pem",
    },
    tunnel = {
        enabled = true,
        turn_enabled = true,
        turn_host = "play.example.org",
        turn_port = 3478,
        relay_port_begin = 49201,
        relay_port_end = 49400,
    },
},
```

A few things to watch out for:

- **TLS certificates:** Point `master.ssl.cert` at your full certificate chain (for example Let's Encrypt's `fullchain.pem`) and `master.ssl.key` at its matching private key. Leave both blank if you want to reuse the emulator's self-signed certificate for local testing.
- **Firewall ports:** Open TCP `443` (and `80` if you serve HTTP) for the website, plus UDP `3478` **and** the full relay range UDP `49201-49400` for TURN. If you run the local voice relay on the same machine and it already uses UDP `3478`, change `master.tunnel.turn_port` to another free port like `34783` and open that one instead.
- **Control panel:** Once restarted, check **Tunnels / TURN**, **Live Servers & Rooms**, and **Volunteers** in the master server's control panel to see live rooms, close stuck ones, delist direct emulators, or manage verified Workshop hashes.

# If a friend can't connect
- **"This room has closed or the invite is invalid."** Make sure your friend has the right master server selected and ask the host for a fresh code, since rooms disappear as soon as the host stops the game.
- **"Access denied."** For a **Friends Only** room, double-check that the friend request was accepted and that your friend is signed in to the right account.
- **"Too many requests."** The master server rate-limits room creation and signaling bursts. Wait a few seconds and try again.
- **Room resolves, then times out while hole punching:** Both networks are probably behind strict NAT and the master server doesn't have TURN enabled. Try a master with TURN turned on, or switch to Direct mode and forward ports.
