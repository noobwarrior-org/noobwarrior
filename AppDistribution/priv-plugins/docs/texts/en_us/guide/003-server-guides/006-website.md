# Running your website
The emulator and the master server each have a website, and most of what you'll do to run it happens in its control panel. This page covers the Overview, resetting people's passwords, editing items, pinning chat rooms, deciding which pages exist and who sees them, editing the header, and changing any setting from the browser.

Both sites work the same way. Settings for the emulator's site start with `emu.` and the master server's with `master.`, so the two can look different even when they run on the same machine.

# Overview
The control panel opens on **Overview**, a summary of what's happening on the server. Everyone who can open the control panel sees the basics: whether the emulator is running, lockdown and registration status, how many players are in game, the game servers that are running, and how many accounts there are.

Higher ranks see more. Moderators also get the open reports, the newest accounts and recent staff activity from the audit log. Anyone with `emu.permissions.control_panel.status` (Administrator by default) also sees how busy the machine is: how long noobWarrior has been running, CPU load, memory and free disk space. Load and memory can't be measured on every system, and anything that can't is left out.

The server's name, tagline, icon and favicon (the little picture in the browser tab) are in **Branding**, under Server Settings. Without a favicon, the icon is used instead.

# Passwords
## Resetting someone's password
Open **Users** in the control panel and press **Password** next to the account. You get three choices:

- **A random password.** The new password is shown to you once, at the top of the page. Copy it and pass it on, because reloading the page hides it for good.
- **A blank password.** They log in with the password box left empty. This is useful when you set up accounts for friends who will pick their own password right after.
- **No password.** They can't log in at all until someone gives them a new one. Unlike a ban, they aren't told why, and nothing expires on its own.

Whichever you pick, they're signed out everywhere straight away. Accounts with no password show a "No password" badge in the list.

You need `emu.permissions.users.password` (Administrator by default), and you can only do it to accounts below your own rank. Your own password is changed from your Settings page instead. The same three options are on the command line as `account password`, `account password --blank` and `account password --none`.

**Sign out**, next to it, ends all of an account's sessions without touching the password. It needs `emu.permissions.users.signout` (Moderator by default).

## Letting people change their own
Anyone signed in can change their password from **Settings**. They have to type the current one first. Two settings control it:

- `emu.auth.allow_password_change` turns it on or off. It's on by default. When it's off, the Password box disappears from Settings and only staff can change passwords.
- `emu.auth.password_change_email_confirm` makes a change wait for an email. It's on by default. The player gets a link at their confirmed address, and the new password only works once they open it. Until then the old one keeps working, so someone who has their session but not their inbox can't lock them out.

The email step is skipped when it can't work: when the server has no email set up (see [Setting up email](/guide/003-server-guides/002-email)), or when the player hasn't confirmed an address. Then the change happens straight away. Settings tells the player which of the two to expect before they press the button.

# Pages
**Pages**, under Server Settings, lists every page of the site with a box for who can open it. Pick a rank to let in that rank and everyone above it, "Everyone" to include guests, or "No one" to turn the page off.

Someone who can't open a page also stops seeing its link in the header. A guest who tries anyway is told to log in, a member whose rank is too low is told so, and a page that's turned off answers as if it didn't exist.

Every page starts open to everyone except Avatar, which starts at rank 1, so guests have to make an account before they can open the avatar editor.

A page covers everything under it: turning off Games also turns off each game's own page and the Play page. Profiles are listed apart from the Users list, so you can hide the list of everyone and still let people open each other's profiles.

Logging in, Settings and the control panel aren't listed, so you can't lock yourself out by accident. These settings live under `emu.pages` and `master.pages` in the registry, one entry per page.

It needs `emu.permissions.site.pages` (Administrator by default), and so does Header.

# The header
**Header**, also under Server Settings, chooses what the bar across the top of every page shows:

- **Page links.** Untick any you don't want. A page can stay open without a link to it, for example if you'd rather people find the Develop page from your forums.
- **The line under the name,** like "Server Emulator". It only appears while the server still has its default name.
- **Settings and Register.** Register only shows while registration is open or invite only, even when it's ticked.
- **Extra links,** shown after the page links. Each one can point to a page on your site, like `/forums?category=2`, or to another website, like your Discord invite. You can also choose the lowest rank that sees it, so staff can have a link to a staff forum that nobody else sees.

Login, Logout, your own profile and the Control Panel link always show to the people they're for.

# Editing items
In **Items**, pressing any item opens it for editing, the same way as the editor in the desktop app's SDK. Each kind of item has its own sections, listed down the left side:

- Everything has a **General** section with its name, and most have **Details** with a description, creation and update dates and who made it.
- Assets also have **Visibility**, **Sale** (price, currency and whether it's limited), **Statistics** and **Files**. Places add **Place** (max players, direct access and which gear is allowed) and **Engine**.
- Universes have their genre, avatar type, access, age rating, voice chat and the list of places in them.
- Bundles, sets and outfits have the list of assets in them, and users have their character and what they're wearing.

Lists of assets or places are edited as ids, one per line. Under the box you can see what each id is, and any id the database doesn't have is marked so you can catch typos. Ids such as a creator or a start place also show the name they point to.

An item's icon can be set to an existing Image asset by its id, or you can upload a picture, which becomes a new Image asset. An asset's **Files** section lists every version of its file with a download link. Uploading a file adds a new version and makes it the current one, and ticking **Remove** on a version deletes it when you save.

Dates are in UTC, so they mean the same thing whatever time zone the server is in.

**Delete**, at the bottom, removes the item along with everything that only belongs to it, like an asset's files and its place settings. It can't be undone.

Items in a read-only database can be looked at but not changed. For accounts, the Users section's rules still apply: you can only edit or delete accounts below your own rank. You can edit your own account but not delete it. Rank, password and bans aren't in the item editor at all. They stay in **Users**.

Editing needs `emu.permissions.items.edit` (Administrator by default), and uploading new items still needs `emu.permissions.items.write`.

# The home feed
Above the feed on the home page, players can choose whose posts they see: **Everyone**, their **Friends**, people they **Follow**, people in their **Groups**, or on a master server **This server**, which leaves out posts from federated servers. Their choice is remembered on that browser. Anyone can follow an account from its profile.

You choose what new visitors see with `emu.feed.default_filter` (and `master.feed.default_filter` for the master server), and which of the choices exist with `emu.feed.filters`. Take every choice but one out of that list and the choices disappear.

# Pinned chat rooms
Staff with `emu.permissions.chat.rooms` can pin a chat room, either with **Pin** at the top of the room in the chat panel or from the control panel's **Chat** section. A pinned room is listed first in everyone's Rooms tab and at the top of their Chats tab, even if they haven't joined it yet, so it's a good place for announcements.

Whoever made a group chat or a room can rename it, and give a room a description, from **Edit** at the top of the chat. They can also remove people from a group chat. Staff can do the same to any chat: `emu.permissions.chat.moderate` for group chats, and `emu.permissions.chat.rooms` or `emu.permissions.chat.moderate` for rooms.

# The registry
Everything noobWarrior can be configured with lives in `registry.luau` in its data folder. **Registry**, under System Administration, shows all of it with each setting's description, so you can change things without opening the file or restarting.

It's laid out like a registry editor. The tree on the left holds the groups settings are filed under, like `emu` and inside it `auth`, and clicking one shows its settings on the right with their descriptions. The bar at the top shows where you are, and each part of it goes back to that group. Searching by name or by words in a description lists every match across the whole registry instead.

A setting that's true or false gets a dropdown, a number gets a number box, and lists like `emu.roles` are edited as JSON. The colored badge beside each name shows its type. Settings that look like passwords, secrets or tokens are never shown. Leave one empty to keep it as it is, or type a new value to replace it.

Saving writes the file at once. Some settings, like ports, only take effect after a restart, and their description says so. The **×** button deletes a setting, and noobWarrior puts back its default the next time it starts, which makes it the easiest way to undo a change you're unsure about. **Add a setting here**, at the bottom, starts the name with the group you're in. It's for settings that don't exist yet, such as ones a plugin reads but never writes a default for.

This is host access: a wrong value can stop the server from starting or lock people out. That's why it needs `emu.permissions.control_panel.execute`, which only rank 255 has by default.

Every change made in Users, Items, Pages, Header and Registry is written to the **Audit Log**, with the value for registry changes unless it's a secret.

# Master server sections
On a master server, the control panel adds four sections for running an online community:

- **Federation** manages peer master servers, automatic federation, and per-peer policies (feed, forums, workshop, servers, joins, DMs).
- **Volunteers** shows active volunteer hosts, running jobs, and lets you add or remove SHA-256 hashes in `master.volunteer.verified_hashes`.
- **Live Servers & Rooms** lists currently announced direct emulators and open NAT-traversed rooms, with buttons to delist a direct server or close a room.
- **Tunnels / TURN** shows room signaling counts, whether TURN (built-in, Cloudflare Realtime, or external `coturn`) is active, and how many peers are currently using the WebSocket relay fallback.

If you're putting a master server on a public domain, you can point `master.ssl.cert` and `master.ssl.key` at a real PEM certificate chain and key (such as Let's Encrypt) without replacing the emulator's self-signed certificate. See [Hosting for friends](/guide/003-server-guides/007-hosting-for-friends) for the full setup. Public endpoints on the master server (logins, signups, pings, room signaling, uploads, and federation) are also automatically rate-limited per IP.
