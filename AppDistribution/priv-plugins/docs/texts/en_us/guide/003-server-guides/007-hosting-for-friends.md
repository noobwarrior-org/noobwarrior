# Hosting for friends
If you just want to hop into a game with a few friends, you don't have to touch your router settings or figure out your public IP address. Pick **Automatic** when you start a server and noobWarrior uses a master server to introduce the two computers to each other directly, falling back to a TURN or WebSocket relay if your routers won't cooperate.

# Starting a game without port forwarding
1. Open **Host Server**, pick the place you want to run, and select a **Master Server**. If that master asks you to sign in, click the sign-in button right there in the dialog.
2. Leave **Connectivity** on **Automatic** (no port forwarding).
3. Pick who should be allowed to join under **Visibility**:
   - **Private (Invite Code Only)** keeps your room off the server list and out of everyone's history. Only people you hand the link or code to can get in.
   - **Friends Only** lets anyone you've added as a friend on that master server see you're playing and click **Join** from their **Friends** tab.
   - **Public (Listed on Master Server)** puts your room on the master's server browser so anyone can jump in.
4. Click **Start Server**.

Once the server is up, the **Server Status** window shows a **Join Code** (something like `NW-K7P4-M9X2@play.example.org`) along with **Copy Code** and **Copy Invite Link** buttons. Send either one to your friends and have them paste it into **Online > Direct Connect**, or open the invite link in their browser and click **Launch noobWarrior**.

Because the join code includes the master server's domain after `@`, your friends can paste it straight into **Direct Connect** even if their account is on a different federated master server or they don't have your master server selected. Bare codes without `@domain` (like `NW-K7P4-M9X2`) still work against whichever master server is currently selected in the Online window.

On the **Players** tab of the status window, each connected friend shows how they are connected: **P2P** (straight between your two computers), **TURN** (through a UDP/TLS TURN relay), or **WS Relay** (through the master server's WebSocket relay over HTTPS), along with their traffic counts.

Keep in mind that your game's own account and guest rules still apply. If a friend gets past the room check and then gets prompted to sign in, check whether guests are enabled in your Server Emulator settings.

# Joining a friend's game
There are four ways to join a room:

- **Invite link:** Click the link in your browser and hit **Launch noobWarrior**, or paste the `https://.../room/...` or `noobwarrior://join?...` link straight into **Online > Direct Connect**.
- **Join code:** Open **Online > Direct Connect** and paste the code (`NW-XXXX-XXXX@play.example.org`). If you omit `@domain`, it looks up the code on whichever master server is currently selected.
- **Friends tab:** Open **Friends** under your master server in the Online window. Any friend currently hosting a **Friends Only** or **Public** room gets a **Join** button next to their name.
- **Server browser:** Public tunneled rooms show up alongside direct servers with a `[Tunnel]` tag. Double-click one to join.

If you're signed in on a different master server that federates with the room's master, noobWarrior automatically asks your home master for a short-lived voucher so the room's master knows who you are without ever sharing your login cookie.

# When to use Direct mode instead
Automatic mode is built for the desktop app. Switch **Connectivity** to **Direct** in two cases:

- **You're on the same local network (LAN party):** Direct servers send out a small UDP beacon on port `53649` every few seconds so anyone on the same Wi-Fi or Ethernet shows up automatically under **LAN** in the Online window. If your router blocks broadcasts, they can still enter your local IP and HTTPS port (like `192.168.1.12:53640`) in **Direct Connect**.
- **Someone is joining from a web browser:** The WebAssembly browser client connects over WebTransport straight to the host's UDP port, so it can't go through a desktop peer tunnel. Direct mode shows the exact ports to forward in the Host Server dialog.

Choosing **Unlisted** in Direct mode keeps your server off the master server's public list while still letting people on your LAN discover it.

# Running a master server behind Cloudflare Tunnel or a proxy
Every master server allows room codes, direct P2P hole punching, and WebSocket relay fallback out of the box (`master.tunnel.enabled = true` and `master.tunnel.ws_relay_enabled = true`).

Because both room signaling and the WebSocket relay fallback run over normal HTTPS/WSS, a master server sitting behind Cloudflare Tunnel (`cloudflared`), ngrok, Caddy, or Nginx works with zero open UDP ports:

```lua
master = {
    autostart = true,
    domain = "play.example.org",
    public_url = "https://play.example.org",
    trusted_proxies = { "127.0.0.1", "::1" },
    tunnel = {
        enabled = true,
        turn_enabled = false,
        ws_relay_enabled = true,
    },
},
```

Most home routers connect straight P2P over UDP using public STUN servers, costing the master server almost no bandwidth. When two players are behind strict networks (phone hotspots, CGNAT, or firewalls that block UDP), noobWarrior automatically switches to the WebSocket relay over HTTPS.

## Adding Cloudflare Realtime TURN or an external TURN server
WebSocket relays travel over TCP, which works everywhere but can feel stuttery if someone has packet loss. If you run a public master behind Cloudflare Tunnel and want real UDP TURN without exposing your home IP, you can connect Cloudflare's Realtime TURN service (their free tier includes 1,000 GB/month of global UDP and TLS 443 TURN):

```lua
master = {
    tunnel = {
        cloudflare_turn_token_id = "your-turn-key-id",
        cloudflare_turn_api_token = "your-turn-api-token",
    },
},
```

You can also point the master at your own `coturn` server on a VPS using a shared HMAC secret (or static `external_turn_username` and `external_turn_password`):

```lua
master = {
    tunnel = {
        external_turn_urls = {
            "turn:turn.example.org:3478?transport=udp",
            "turns:turn.example.org:5349?transport=tcp",
        },
        external_turn_secret = "your-coturn-static-auth-secret",
    },
},
```

## Running the built-in UDP TURN relay and direct HTTPS
If your master server runs directly on a VPS or home server with forwarded ports, you can run the built-in TURN server and load Let's Encrypt certificates directly instead of putting a reverse proxy in front of it:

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
- **Control panel:** Once restarted, check **Tunnels / TURN**, **Live Servers & Rooms**, and **Volunteers** in the master server's control panel to see live rooms, WebSocket relay counts, TURN status, or verified Workshop hashes.

# If a friend can't connect
- **"This room has closed or the invite is invalid."** Make sure your friend has the right master server selected and ask the host for a fresh code, since rooms disappear as soon as the host stops the game.
- **"Access denied."** For a **Friends Only** room, double-check that the friend request was accepted and that your friend is signed in to the right account.
- **"Too many requests."** The master server rate-limits room creation and signaling bursts. Wait a few seconds and try again.
- **Room resolves, then times out:** Make sure either `master.tunnel.ws_relay_enabled` is on or a TURN relay is configured on the master server, or switch to Direct mode and forward ports.
