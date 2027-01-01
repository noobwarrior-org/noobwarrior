-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Master Server
-- File: main.lua
-- Description: Main entrypoint for Master Server plugin
-- Started by: Hattozo
-- Started on: 1/3/2026
-- ////////////////////////////////////////////////////////////////////////////////
reg.SetKeyValueIfNotSet("master.autostart", false)
reg.SetKeyComment("master.autostart", "Set to true to automatically make the master server start listening on startup.")

reg.SetKeyValueIfNotSet("master.ssl.cert", "")
reg.SetKeyComment("master.ssl.cert", "PEM certificate chain for this master, including intermediates. Set master.ssl.key too.")
reg.SetKeyValueIfNotSet("master.ssl.key", "")
reg.SetKeyComment("master.ssl.key", "PEM private key matching master.ssl.cert. Leave both blank to use the emulator certificate.")

reg.SetKeyValueIfNotSet("master.http_port", 80)
reg.SetKeyComment("master.http_port", "Port the master server HTTP webserver binds to.")

reg.SetKeyValueIfNotSet("master.https_port", 443)
reg.SetKeyComment("master.https_port", "Port the master server HTTPS webserver binds to.")

reg.SetKeyValueIfNotSet("master.web_style", "")
reg.SetKeyComment("master.web_style", "Style for the master server website: \"\" for the default look, \"app\" to match gui.theme, or a plugin style id such as \"plugin/style\"")

reg.SetKeyValueIfNotSet("master.web_background", "")
reg.SetKeyComment("master.web_background", "Image shown behind the master server website, as a URL the browser can load (e.g. \"/img/bg.png\"). Leave \"\" for the plain look")
reg.SetKeyValueIfNotSet("master.web_background_mode", "cover")
reg.SetKeyComment("master.web_background_mode", "How master.web_background fills the window: \"cover\", \"contain\" or \"tile\"")

reg.SetKeyValueIfNotSet("master.branding.title", "noobWarrior Master Server")
reg.SetKeyValueIfNotSet("master.branding.icon", "/img/icon1024.png")
reg.SetKeyValueIfNotSet("master.branding.tagline", "My noobWarrior server")
reg.SetKeyComment("master.branding", "The branding that people will see when they connect to your master server.")

reg.SetKeyValueIfNotSet("master.domain", "localhost")
reg.SetKeyComment("master.domain", "This master server's domain name. Online user identities are formed as username@<domain> (e.g. alice@example.com). Set this to the public hostname other master servers and clients reach you at.")

reg.SetKeyValueIfNotSet("master.public_url", "")
reg.SetKeyComment("master.public_url", "This server's public base URL that other master servers reach you at (e.g. https://example.com). If blank, https://<master.domain> is assumed.")

reg.SetKeyValueIfNotSet("master.online_id_32bit", true)
reg.SetKeyComment("master.online_id_32bit", "Keep online user ids inside a signed 32-bit integer so older Roblox clients that store user ids as 32-bit don't overflow.")

reg.SetKeyValueIfNotSet("master.federation.auto", true)
reg.SetKeyComment("master.federation.auto", "When true, federation is automatic: any server that contacts you is accepted as a peer, and peers-of-peers are discovered as your feed refreshes. Turn off (in the control panel's Federation tab) to only federate with peers you add by hand.")

reg.SetKeyValueIfNotSet("master.federation.banned", {})
reg.SetKeyComment("master.federation.banned", "List of defederated (banned) master server domains. Banned masters cannot federate, message, post, or have their users join servers that trust you. Managed from the control panel's Federation tab.")

reg.SetKeyValueIfNotSet("master.federation.voucher_ttl_secs", 120)
reg.SetKeyComment("master.federation.voucher_ttl_secs", "How many seconds a federated join voucher stays valid after it is minted.")

reg.SetKeyValueIfNotSet("master.federation.presence_max_age_secs", 60)
reg.SetKeyComment("master.federation.presence_max_age_secs", "How old a signed presence query may be before it is refused as stale.")

reg.SetKeyValueIfNotSet("master.federation.action_max_age_secs", 300)
reg.SetKeyComment("master.federation.action_max_age_secs", "How old a signed federated action (message, friend action, forum post, status reply, key rotation) may be before it is refused as stale.")

reg.SetKeyValueIfNotSet("master.federation.max_peers", 500)
reg.SetKeyComment("master.federation.max_peers", "The most peer masters automatic federation and gossip may add.")

reg.SetKeyValueIfNotSet("master.federation.max_gossip_per_peer", 25)
reg.SetKeyComment("master.federation.max_gossip_per_peer", "The most peers accepted from one peer's gossip response at a time.")

reg.SetKeyValueIfNotSet("master.federation.prune_dead_days", 14)
reg.SetKeyComment("master.federation.prune_dead_days", "Peers not heard from in this many days are dropped. Banned peers are kept.")

reg.SetKeyValueIfNotSet("master.federation.allow_private_peers", false)
reg.SetKeyComment("master.federation.allow_private_peers", "Allow peer URLs on loopback, link-local and private addresses. Turn this on only for testing multiple masters on one machine or LAN.")

reg.SetKeyValueIfNotSet("master.trusted_proxies", {})
reg.SetKeyComment("master.trusted_proxies", "IP addresses of reverse proxies whose X-Forwarded-For header may be trusted for emulator announcements.")

reg.SetKeyValueIfNotSet("master.servers.verify_reachable", true)
reg.SetKeyComment("master.servers.verify_reachable", "Probe an announced emulator's /emu/v1/auth-info before marking its servers reachable in the server list.")

reg.SetKeyValueIfNotSet("master.volunteer.enabled", true)
reg.SetKeyComment("master.volunteer.enabled", "Accept volunteers that host workshop games on demand, and let players start workshop games through them.")

reg.SetKeyValueIfNotSet("master.volunteer.job_ttl_secs", 45)
reg.SetKeyComment("master.volunteer.job_ttl_secs", "How long a volunteer has to claim and start a dispatched workshop game before it is reassigned.")

reg.SetKeyValueIfNotSet("master.volunteer.max_retries", 2)
reg.SetKeyComment("master.volunteer.max_retries", "How many other volunteers a failed workshop job is tried on before it is reported as unavailable.")

reg.SetKeyValueIfNotSet("master.volunteer.stale_secs", 20)
reg.SetKeyComment("master.volunteer.stale_secs", "A volunteer that has not polled in this many seconds is dropped from the pool.")

reg.SetKeyValueIfNotSet("master.volunteer.verified_hashes", {})
reg.SetKeyComment("master.volunteer.verified_hashes", "Workshop .nwdb SHA-256 hashes this master marks as verified for volunteers that only accept verified games.")

reg.SetKeyValueIfNotSet("master.auth.require_for_hosting", true)
reg.SetKeyComment("master.auth.require_for_hosting", "If true, a server emulator must be signed in to an account on this master server before it may announce itself and appear in the server list. Turn off to let anyone list a server here.")

reg.SetKeyValueIfNotSet("master.auth.require_for_joining", false)
reg.SetKeyComment("master.auth.require_for_joining", "If true, only signed-in accounts may use this master server as their identity when joining a game server that trusts it. Turn off to let people join through this master without an account (the game server still decides whether it admits guests).")

reg.SetKeyValueIfNotSet("master.workshop.max_upload_mb", 4096)
reg.SetKeyComment("master.workshop.max_upload_mb", "Maximum size in megabytes of a single .nwdb file uploaded to the workshop.")

core.ConsoleAdded:Connect(function(console)
    console:RegisterCommand("master", function(ctx)
        local sub = tostring(ctx.Args[1] or ""):lower()
        if sub == "rotate-key" then
            local ok, sentOrErr = _G.MASTERSERVER_FEDERATION.RotateOwnKey()
            if not ok then
                ctx:Reply("Could not rotate the federation key: " .. tostring(sentOrErr))
                return
            end
            ctx:Reply(string.format("Rotated the federation key and notified %d peer(s).", sentOrErr))
            return
        end
        ctx:Reply("Hello from master server! Commands: rotate-key")
    end, "Master server commands.", "federation.manage")
end)

local createDirSuccess = core.GetPluginDataDir():CreateDirectories("master")
if not createDirSuccess then
    print("Failed to create directory \"master\" in the data folder")
end
_G.MASTERSERVER_PLUGINDATA = "data://master"
_G.MASTERSERVER_DB = SqlDb.new(_G.MASTERSERVER_PLUGINDATA .. "/master.nwdb", "MasterServerDb")

function _G.MASTERSERVER_FIRST_ROW(result)
    return type(result) == "table" and result[1] or nil
end

function _G.MASTERSERVER_BLANK(s)
    return s == nil or tostring(s):match("^%s*$") ~= nil
end

function _G.MASTERSERVER_DOMAIN()
    local d = reg.GetKeyValue("master.domain")
    return _G.MASTERSERVER_BLANK(d) and "localhost" or tostring(d)
end

function _G.MASTERSERVER_FULL_IDENTITY(username, domain)
    return tostring(username) .. "@" .. (domain or _G.MASTERSERVER_DOMAIN())
end

-- "/@name" for a local identity, "/@name@domain" for a remote one.
function _G.MASTERSERVER_PROFILE_URL(identity)
    identity = tostring(identity or "")
    local uname, domain = identity:match("^(.-)@([^@]+)$")
    if uname and domain and domain:lower() == _G.MASTERSERVER_DOMAIN():lower() then
        return "/@" .. uname
    end
    return "/@" .. identity
end

function _G.MASTERSERVER_ONLINE_USER_ID(identifier)
    -- Master servers have no public-facing user id; the id is a hash of the full handle "@user@domain".
    local handle = tostring(identifier)
    if handle:sub(1, 1) ~= "@" then handle = "@" .. handle end
    -- 52 bits of the SHA-256 (exact in a double). Build it from two <=32-bit halves: LuaJIT's
    -- tonumber(hex, 16) SATURATES at 0xFFFFFFFF for >32-bit values, so tonumber(sub(1,13),16) would
    -- collapse almost every handle to the same id.
    local hex = hash.Sha256(handle)
    local hi = tonumber(hex:sub(1, 5), 16) or 0    -- 20 bits
    local lo = tonumber(hex:sub(6, 13), 16) or 0   -- 32 bits
    local n = hi * 4294967296 + lo                 -- 52-bit value
    local floor = 1000000000
    -- Default to a signed-32-bit-safe ceiling for older clients; the wider 53-bit space is opt-in.
    local ceiling = (reg.GetKeyValue("master.online_id_32bit") == false) and (2 ^ 53) or (2 ^ 31)
    return floor + (n % (ceiling - floor))
end

function _G.MASTERSERVER_HTML_ESCAPE(s)
    return (tostring(s or ""):gsub("[&<>\"']", {
        ["&"] = "&amp;", ["<"] = "&lt;", [">"] = "&gt;", ["\""] = "&quot;", ["'"] = "&#39;",
    }))
end

_G.MASTERSERVER_ICON_TYPES = {
    { ext = "png",  mime = "image/png",  test = function(b) return b:sub(1, 4) == "\137PNG" end },
    { ext = "jpg",  mime = "image/jpeg", test = function(b) return b:sub(1, 3) == "\255\216\255" end },
    { ext = "gif",  mime = "image/gif",  test = function(b) return b:sub(1, 4) == "GIF8" end },
    { ext = "bmp",  mime = "image/bmp",  test = function(b) return b:sub(1, 2) == "BM" end },
    { ext = "webp", mime = "image/webp", test = function(b) return b:sub(1, 4) == "RIFF" and b:sub(9, 12) == "WEBP" end },
}

function _G.MASTERSERVER_ICON_TYPE(bytes)
    for _, candidate in ipairs(_G.MASTERSERVER_ICON_TYPES) do
        if candidate.test(bytes) then
            return candidate
        end
    end
    return nil
end

function _G.MASTERSERVER_URL_ENCODE(s)
    return (tostring(s or ""):gsub("[^%w%-_%.~]", function(c)
        return string.format("%%%02X", string.byte(c))
    end))
end

function _G.MASTERSERVER_HUMAN_SIZE(bytes)
    bytes = tonumber(bytes) or 0
    local units, i = { "B", "KB", "MB", "GB", "TB" }, 1
    while bytes >= 1024 and i < #units do
        bytes = bytes / 1024
        i = i + 1
    end
    return string.format(i == 1 and "%d %s" or "%.1f %s", bytes, units[i])
end

-- Looks up an item's name in whichever mounted EmuDb holds it
local function resolveItemName(itemType, tableName, id)
    id = tonumber(id)
    if not id then return nil end
    local ok, name = pcall(function()
        local mgr = core.GetEmuDbManager()
        local db = mgr and mgr:GetFirstDbWhereItemExists(itemType, id)
        local row = db and _G.MASTERSERVER_FIRST_ROW(db:QueryTyped("SELECT Name FROM " .. tableName .. " WHERE Id = ?;", id))
        return row and row.Name
    end)
    return (ok and not _G.MASTERSERVER_BLANK(name)) and tostring(name) or nil
end

function _G.MASTERSERVER_RESOLVE_UPLOADER_NAME(uploaderId)
    return resolveItemName(ItemType.User, "User", uploaderId) or "Unknown"
end

function _G.MASTERSERVER_RESOLVE_PLACE_NAME(placeId)
    if not tonumber(placeId) then return "Unknown Game" end
    return resolveItemName(ItemType.Asset, "Asset", placeId) or ("Place " .. tostring(tonumber(placeId)))
end

_G.EMU_SERVERS = {}

local EMU_SERVER_TIMEOUT = 30 -- seconds before a server we haven't heard from is swept

function _G.MASTERSERVER_SWEEP_EMU_SERVERS()
    if _G.TUNNEL then _G.TUNNEL.Sweep() end
    local now = os.time()
    for key, srv in pairs(_G.EMU_SERVERS) do
        if now - srv.LastSeen > EMU_SERVER_TIMEOUT then
            _G.EMU_SERVERS[key] = nil
        end
    end
end

-- Game directory: games each emulator chose to publish, keyed like EMU_SERVERS. Emulators republish
-- every minute. Icons are stored by sha256 and dropped once no listed game uses them.
_G.EMU_GAMES = {}
_G.EMU_GAME_ICONS = {}
_G.MASTERSERVER_PRESENCE = {} -- user id -> { Seen, Game }, from /v1/presence

local EMU_GAMES_TIMEOUT = 180

function _G.MASTERSERVER_SWEEP_EMU_GAMES()
    local now = os.time()
    local used = {}
    for key, node in pairs(_G.EMU_GAMES) do
        if now - node.LastSeen > EMU_GAMES_TIMEOUT then
            _G.EMU_GAMES[key] = nil
        else
            for _, game in ipairs(node.Games) do
                if game.IconHash ~= "" then used[game.IconHash] = true end
            end
        end
    end
    for hash in pairs(_G.EMU_GAME_ICONS) do
        if not used[hash] then _G.EMU_GAME_ICONS[hash] = nil end
    end
    return used
end

-- Resolves the real client IP, honoring X-Forwarded-For only when the immediate peer is listed in master.trusted_proxies.
function _G.MASTERSERVER_CLIENT_IP(serverEnv)
    local env = serverEnv or {}
    local remoteAddr = tostring(env.REMOTE_ADDR or "")
    local clientIp = remoteAddr
    local trustedProxies = reg.GetKeyValue("master.trusted_proxies")
    local trustedSet = {}
    if type(trustedProxies) == "table" then
        for _, proxy in ipairs(trustedProxies) do
            trustedSet[tostring(proxy):lower()] = true
        end
    end
    if trustedSet[remoteAddr:lower()] then
        local forwarded = tostring(env.HTTP_X_FORWARDED_FOR or "")
        local hops = {}
        for hop in forwarded:gmatch("[^,]+") do
            hop = hop:gsub("^%s*(.-)%s*$", "%1")
            if hop:match("^[%x%.:%[%]]+$") then
                hops[#hops + 1] = hop
            end
        end
        for i = #hops, 1, -1 do
            if not trustedSet[hops[i]:lower()] then
                clientIp = hops[i]
                break
            end
        end
    end
    return clientIp
end

-- Resolves an announced emulator's public host and port, falling back to the observed IP and local port.
function _G.MASTERSERVER_PUBLIC_ENDPOINT(body, clientIp, localPort)
    local publicHost = tostring(body.PublicHost or "")
    if publicHost ~= "" then
        local bare = publicHost:gsub("^%[", ""):gsub("%]$", "")
        local validHost = #publicHost <= 253 and (
            publicHost:match("^%[[%x:]+%]$") or
            bare:match("^[%w%.%-]+$")
        )
        if not validHost then
            publicHost = ""
        end
    end
    local publicPort = tonumber(body.PublicPort)
    if not publicPort or publicPort <= 0 or publicPort > 65535 then
        publicPort = localPort
    end
    local advertisedIp = publicHost ~= "" and publicHost or clientIp
    return advertisedIp, publicPort
end

-- Whether an emulator with this session may announce, and the account it announces as.
function _G.MASTERSERVER_ANNOUNCING_HOST(session)
    local host = _G.MASTERSERVER_RESOLVE_SESSION_USER(session)
    return host ~= nil or reg.GetKeyValue("master.auth.require_for_hosting") == false, host
end

_G.WORKSHOP_UPLOADS = {} -- in-progress upload sessions
local WORKSHOP_UPLOAD_TIMEOUT = 600  -- seconds of inactivity before a session is swept

function _G.MASTERSERVER_WORKSHOP_MAX_UPLOAD_BYTES()
    local mb = tonumber(reg.GetKeyValue("master.workshop.max_upload_mb")) or 4096
    return math.floor(mb * 1024 * 1024)
end

-- Workshop thumbnails are small images stored alongside submissions
function _G.MASTERSERVER_WORKSHOP_MAX_THUMBNAIL_BYTES()
    return 8 * 1024 * 1024 -- 8 MiB is plenty for a thumbnail
end

_G.MASTERSERVER_WORKSHOP_THUMBNAIL_MIMES = {
    ["image/png"]  = true,
    ["image/jpeg"] = true,
    ["image/gif"]  = true,
    ["image/webp"] = true,
}

function _G.MASTERSERVER_SWEEP_WORKSHOP_UPLOADS()
    local now = os.time()
    for id, up in pairs(_G.WORKSHOP_UPLOADS) do
        if now - up.LastActivity > WORKSHOP_UPLOAD_TIMEOUT and not up.Preparing then
            _G.MASTERSERVER_WORKSHOP_SCAN.Discard(up)
            _G.WORKSHOP_UPLOADS[id] = nil
        end
    end
end

function _G.MASTERSERVER_RESOLVE_SESSION_USER(token)
    if not token or token:match("^%s*$") then return nil end
    local db = core.GetMasterDatabase()
    if db == nil then return nil end
    -- Reject sessions idle past the TTL (0 = never expire), matching the native resolver.
    local ttl = (tonumber(reg.GetKeyValue("emu.auth.session_ttl_days")) or 30) * 86400
    local rows = db:QueryTyped(
        "SELECT u.Id AS Id, u.Name AS Name, u.DisplayName AS DisplayName, u.Rank AS Rank " ..
        "FROM LoginSession s INNER JOIN User u ON u.Id = s.UserId " ..
        "WHERE s.Token = ? AND (? <= 0 OR (unixepoch() - s.LastUsedTimestamp) < ?);",
        token, ttl, ttl
    )
    if rows == nil or rows[1] == nil then return nil end
    return rows[1]
end

local migrations = require("plugin://master-server@noobwarrior.org/lua/migrations.lua")
local migrateOk, migrateErr = migrations.MigrateToLatestVersion(_G.MASTERSERVER_DB)
if not migrateOk then
    print("Failed to migrate master server database: " .. tostring(migrateErr))
end

-- This master's Ed25519 federation keypair (hex). Peers pin our public key and verify our signed
-- actions against it. Generated once and persisted in the plugin's data dir.
local function loadOrGenerateFederationKeypair()
    local vfs = core.GetPluginDataDir()
    if not vfs then
        print("[master] no plugin data dir; cannot persist a federation keypair")
        return nil, nil
    end
    local privPath, pubPath = "master/federation.priv", "master/federation.pub"
    local function readAll(path)
        if not vfs:EntryExists(path) then return nil end
        local h = vfs:OpenHandle(path)
        local _, data = vfs:ReadHandleChunk(h, 256)
        vfs:CloseHandle(h)
        return (tostring(buffer.tostring(data) or ""):gsub("%s+$", ""))
    end
    local priv, pub = readAll(privPath), readAll(pubPath)
    if priv and pub and #priv == 64 and #pub == 64 then
        return priv, pub
    end
    local kp = crypto.GenerateEd25519()
    if not kp then
        print("[master] FAILED to generate a federation keypair")
        return nil, nil
    end
    vfs:CreateDirectories("master")
    vfs:WriteFile(privPath, kp.priv)
    vfs:WriteFile(pubPath, kp.pub)
    print("[master] generated a new federation keypair (public key " .. kp.pub:sub(1, 16) .. "...)")
    return kp.priv, kp.pub
end
_G.MASTERSERVER_PRIVKEY, _G.MASTERSERVER_PUBKEY = loadOrGenerateFederationKeypair()

-- HTML date inputs use ISO calendar dates. Store midnight UTC, independent of host timezone.
function _G.MASTERSERVER_ENGINE_DATE(value)
    if value == nil or value == "" then return nil end
    if type(value) == "string" and value:match("^%d%d%d%d%-%d%d%-%d%d$") then
        local row = _G.MASTERSERVER_FIRST_ROW(_G.MASTERSERVER_DB:QueryTyped(
            "SELECT unixepoch(?) AS Stamp WHERE date(?, '+0 days') = ?;", value, value, value))
        value = row and row.Stamp
    end
    local stamp = tonumber(value)
    if not stamp or stamp < 86400 or stamp > 253402214400 or stamp % 86400 ~= 0 then
        http_response_code(400)
        die("Invalid compatibility date")
    end
    return stamp
end

function _G.MASTERSERVER_WORKSHOP_MANIFEST_CANONICAL(id, version, hash, sizeBytes, engineDate, placeId)
    return table.concat({
        "nw-workshop1", tostring(id), tostring(version), tostring(hash), tostring(sizeBytes),
        engineDate ~= nil and ("date:" .. tostring(engineDate)) or "",
        placeId ~= nil and tostring(placeId) or "",
    }, "\n")
end

function _G.MASTERSERVER_SIGN_WORKSHOP(id, version, hash, sizeBytes, engineDate, placeId)
    if _G.MASTERSERVER_BLANK(_G.MASTERSERVER_PRIVKEY) then return "" end
    return crypto.Sign(_G.MASTERSERVER_PRIVKEY,
        _G.MASTERSERVER_WORKSHOP_MANIFEST_CANONICAL(id, version, hash, sizeBytes, engineDate, placeId))
end

_G.MASTERSERVER_FEDERATION = require("plugin://master-server@noobwarrior.org/lua/federation.lua")
_G.MASTERSERVER_FRIENDS = require("plugin://master-server@noobwarrior.org/lua/friends.lua")
_G.MASTERSERVER_VOLUNTEER = require("plugin://master-server@noobwarrior.org/lua/volunteer.lua")
_G.MASTERSERVER_GAMES = require("plugin://master-server@noobwarrior.org/lua/games.lua")
_G.MASTERSERVER_WORKSHOP_SCAN = require("plugin://master-server@noobwarrior.org/lua/workshop_scan.lua")
_G.NW_CHAT_FEDERATION = require("plugin://master-server@noobwarrior.org/lua/chat_federation.lua")

-- Votes and comments on Workshop games: "Workshop" for this master's, "Workshop@<domain>" for a peer's.
function _G.NW_GAME_TARGET_EXISTS(targetType, targetId)
    if targetType == "Workshop" then
        return _G.MASTERSERVER_GAMES.Get(targetId, "") ~= nil
    end
    local domain = tostring(targetType):match("^Workshop@([%w%.%-:]+)$")
    local fed = _G.MASTERSERVER_FEDERATION
    if domain == nil or fed.IsLocalDomain(domain) or fed.IsBanned(domain) or not fed.PeerAllows(domain, "AllowWorkshop") then
        return false
    end
    for _, peer in ipairs(fed.GetPeers() or {}) do
        if tostring(peer.Domain or ""):lower() == domain:lower() then return true end
    end
    return false
end

-- A one-button form for /v1/friends/<action>, returning to back afterwards.
function _G.MASTERSERVER_FRIEND_BUTTON(action, username, label, back)
    local esc = _G.MASTERSERVER_HTML_ESCAPE
    return string.format(
        [[<form action="/v1/friends/%s" method="post" style="display: inline;"><input type="hidden" name="username" value="%s"><input type="hidden" name="back" value="%s"><button type="submit" class="ws-button">%s</button></form>]],
        action, esc(username), esc(back or "/"), esc(label))
end

function _G.MASTERSERVER_DELETE_WORKSHOP_SUBMISSION(id)
    local db = _G.MASTERSERVER_DB
    if db == nil then return false, "No master server database available" end

    local rows = db:QueryTyped("SELECT Hash, ThumbnailHash FROM WorkshopSubmission WHERE Id = ?;", id)
    if rows == nil or rows[1] == nil then return false, "Submission not found" end
    local hashVal = rows[1].Hash
    local thumbHash = rows[1].ThumbnailHash

    db:QueryTyped("DELETE FROM WorkshopSubmission WHERE Id = ?;", id)
    db:QueryTyped("DELETE FROM WorkshopComment WHERE SubmissionId = ?;", id)

    local vfs = url.GetVfs(_G.MASTERSERVER_PLUGINDATA .. "/")

    -- Blobs are content-addressed and shared, so only delete one once no other
    -- submission still references its hash.
    local stillReferenced = db:QueryTyped("SELECT 1 FROM WorkshopSubmission WHERE Hash = ? LIMIT 1;", hashVal)
    if stillReferenced == nil or stillReferenced[1] == nil then
        local path = "/master/submissions/" .. hashVal .. ".nwdb"
        if vfs ~= nil and vfs:EntryExists(path) then
            vfs:DeleteEntry(path)
        end
    end

    if thumbHash ~= nil and not _G.MASTERSERVER_BLANK(thumbHash) then
        local thumbStillUsed = db:QueryTyped("SELECT 1 FROM WorkshopSubmission WHERE ThumbnailHash = ? LIMIT 1;", thumbHash)
        if thumbStillUsed == nil or thumbStillUsed[1] == nil then
            local thumbPath = "/master/thumbnails/" .. thumbHash
            if vfs ~= nil and vfs:EntryExists(thumbPath) then
                vfs:DeleteEntry(thumbPath)
            end
        end
    end
    return true
end

local http_base = require("plugin://http-base@noobwarrior.org/lua/base.lua")

_G.TUNNEL = require("plugin://master-server@noobwarrior.org/lua/tunnel.lua")
local sitemap = {
    ["/room/:code"] = "/src/room.lhp",
    ["/v1/tunnel/rooms/create"] = "/src/api/tunnel/room_create.lhp",
    ["/v1/tunnel/rooms/close"] = "/src/api/tunnel/room_close.lhp",
    ["/v1/tunnel/rooms/resolve"] = "/src/api/tunnel/room_resolve.lhp",
    ["/v1/tunnel/host-poll"] = "/src/api/tunnel/host_poll.lhp",
    ["/v1/admin/hosting"] = { Page = "/src/api/hosting_admin.lhp", Permission = "control_panel.execute" },
    ["/v1/tunnel/visit"] = "/src/api/tunnel/visit.lhp",
    ["/v1/tunnel/offer"] = "/src/api/tunnel/offer.lhp",
    ["/v1/tunnel/answer"] = "/src/api/tunnel/answer.lhp",
    ["/v1/tunnel/session"] = "/src/api/tunnel/session.lhp",
    ["/v1/tunnel/relay-request"] = "/src/api/tunnel/relay_request.lhp",
    ["/v1/tunnel/relay"] = "/src/api/tunnel/relay.lhp",

    ["/"] = "/src/index.lhp",
    ["/css/theme.css"] = "/src/theme_css.lhp",
    ["/master/icon"] = "/src/api/icon.lhp",
    ["/home"] = "/src/index.lhp",
    ["/servers"] = "/src/servers.lhp",
    ["/join"] = "/src/join.lhp",
    ["/play/wasm"] = "/src/wasm_play.lhp",
    ["/login"] = "/src/login.lhp",
    ["/favicon.ico"] = "/src/favicon.lhp",
    ["/v1/follow"] = "plugin://http-base@noobwarrior.org/src/api/follow.lhp",
    ["/register"] = "/src/register.lhp",
    ["/games"] = "/src/games.lhp",
    ["/workshop"] = "/src/workshop.lhp",
    ["/catalog"] = "/src/catalog.lhp",
    ["/avatar"] = "/src/avatar.lhp",
    ["/groups"] = "/src/groups.lhp",
    ["/groups/:id"] = "/src/group_detail.lhp",
    ["/users"] = "/src/users.lhp",
    ["/messages"] = "/src/messages.lhp",
    ["/forums"] = "/src/forums.lhp",
    ["/forums/new-thread"] = "/src/forums_newthread.lhp",
    ["/feed"] = "/src/feed.lhp",
    ["/control-panel"] = "/src/controlpanel.lhp",
    ["/library/:id"] = "/src/asset_preview.lhp",
    ["/library/:id/"] = "/src/asset_preview.lhp",
    ["/library/:id/:name"] = "/src/asset_preview.lhp",
    ["/games/:id"] = "/src/game_preview.lhp",
    ["/games/:id/"] = "/src/game_preview.lhp",
    ["/games/:id/:name"] = "/src/game_preview.lhp",
    ["/item/:type/:id"] = "/src/item_preview.lhp",
    ["/profile"] = "/src/profile.lhp",
    ["/@:username"] = "/src/userprofile.lhp",
    ["/users/:userId/profile"] = "/src/userprofile.lhp",
    ["/@:username/inventory"] = "/src/inventory.lhp",
    ["/users/:userId/inventory"] = "/src/inventory.lhp",

    -- API
    ["/v1/login"] = "/src/api/login.lhp",
    ["/v1/create-account"] = "/src/api/create_account.lhp",
    ["/v1/logout"] = "/src/api/logout.lhp",
    ["/v1/servers"] = "/src/api/servers.lhp",
    ["/v1/profile"] = "/src/api/profile.lhp",
    ["/v1/users/:username"] = "/src/api/user.lhp",
    ["/v1/emu-ping"] = "/src/api/emu-ping.lhp",
    ["/v1/emu-games"] = "/src/api/emu-games.lhp",
    ["/v1/emu-game-icon"] = "/src/api/emu-game-icon.lhp",
    ["/v1/games"] = "/src/api/games.lhp",
    ["/v1/games/list"] = "/src/api/games_list.lhp",
    ["/v1/messages/send"] = "/src/api/messages/send.lhp",
    ["/v1/messages/action"] = "/src/api/messages/action.lhp",
    ["/v1/friends"] = "/src/api/friends/list.lhp",
    ["/v1/friends/request"] = "/src/api/friends/request.lhp",
    ["/v1/friends/accept"] = "/src/api/friends/accept.lhp",
    ["/v1/friends/remove"] = "/src/api/friends/remove.lhp",
    ["/v1/presence"] = "/src/api/presence.lhp",
    ["/fed/v1/friends"] = "/src/api/fed/friends.lhp",
    ["/fed/v1/presence"] = "/src/api/fed/presence.lhp",
    ["/fed/v1/headshot"] = "/src/api/fed/headshot.lhp",
    ["/v1/forums/post"] = "/src/api/forums/post.lhp",
    ["/v1/forums/delete-post"] = { Page = "plugin://http-base@noobwarrior.org/src/api/forums/delete_post.lhp", Permission = "forums.post" },
    ["/report"] = "/src/report.lhp",
    ["/v1/feed/post"] = "/src/api/feed/post.lhp",
    ["/v1/feed/delete"] = "/src/api/feed/delete.lhp",
    ["/v1/settings/general"] = { Page = "/src/api/settings/general.lhp", Permission = "access.control_panel" },
    ["/v1/items/upload"] = { Page = "plugin://http-base@noobwarrior.org/src/api/items/upload.lhp", Permission = "items.write" },
    ["/v1/items/upload-status"] = { Page = "plugin://http-base@noobwarrior.org/src/api/items/upload_status.lhp", Permission = "items.write" },
    ["/v1/items/icon"] = { Page = "plugin://http-base@noobwarrior.org/src/api/items/icon.lhp", Permission = "items.write" },
    ["/v1/items/save"] = { Page = "plugin://http-base@noobwarrior.org/src/api/items/save.lhp", Permission = "items.edit" },
    ["/v1/items/delete"] = { Page = "plugin://http-base@noobwarrior.org/src/api/items/delete.lhp", Permission = "items.edit" },
    ["/v1/items/data"] = { Page = "plugin://http-base@noobwarrior.org/src/api/items/data.lhp", Permission = "items.download" },
    ["/v1/items/inventory"] = "plugin://http-base@noobwarrior.org/src/api/items/inventory.lhp",
    ["/v1/items/favorite"] = "plugin://http-base@noobwarrior.org/src/api/items/favorite.lhp",
    ["/v1/games/vote"] = "plugin://http-base@noobwarrior.org/src/api/games/vote.lhp",
    ["/v1/games/comment"] = "plugin://http-base@noobwarrior.org/src/api/games/comment.lhp",
    ["/v1/groups/create"] = "plugin://http-base@noobwarrior.org/src/api/groups/create.lhp",
    ["/v1/groups/membership"] = "plugin://http-base@noobwarrior.org/src/api/groups/membership.lhp",
    ["/v1/groups/shout"] = "plugin://http-base@noobwarrior.org/src/api/groups/shout.lhp",
    ["/v1/groups/wall"] = "plugin://http-base@noobwarrior.org/src/api/groups/wall.lhp",
    ["/v1/groups/manage"] = "plugin://http-base@noobwarrior.org/src/api/groups/manage.lhp",
    ["/v1/databases/action"] = { Page = "plugin://http-base@noobwarrior.org/src/api/databases/action.lhp", Permission = "items.write" },
    ["/v1/databases/icon"] = { Page = "plugin://http-base@noobwarrior.org/src/api/databases/icon.lhp", Permission = "items.write" },
    ["/v1/databases/download"] = { Page = "plugin://http-base@noobwarrior.org/src/api/databases/download.lhp", Permission = "databases.download" },
    ["/v1/plugins/set"] = { Page = "plugin://http-base@noobwarrior.org/src/api/plugins/set.lhp", Permission = "control_panel.execute" },
    ["/v1/plugins/accept"] = { Page = "plugin://http-base@noobwarrior.org/src/api/plugins/accept.lhp", Permission = "control_panel.execute" },
    ["/v1/plugins/upload"] = { Page = "plugin://http-base@noobwarrior.org/src/api/plugins/upload.lhp", Permission = "control_panel.execute" },
    ["/v1/databases/upload"] = { Page = "plugin://http-base@noobwarrior.org/src/api/databases/upload.lhp", Permission = "control_panel.execute" },
    ["/v1/plugins/icon"] = { Page = "plugin://http-base@noobwarrior.org/src/api/plugins/icon.lhp", Permission = "items.write" },
    ["/v1/reports/create"] = { Page = "plugin://http-base@noobwarrior.org/src/api/reports/create.lhp", Permission = "report" },
    ["/v1/chat/state"] = "plugin://http-base@noobwarrior.org/src/api/chat/state.lhp",
    ["/v1/chat/messages"] = { Page = "plugin://http-base@noobwarrior.org/src/api/chat/messages.lhp", Permission = "chat.use" },
    ["/v1/chat/action"] = { Page = "plugin://http-base@noobwarrior.org/src/api/chat/action.lhp", Permission = "chat.use" },
    ["/v1/chat/socket"] = { Page = "plugin://http-base@noobwarrior.org/src/api/chat/socket.lhp", Permission = "chat.use" },
    ["/v1/chat/moderate"] = { Page = "plugin://http-base@noobwarrior.org/src/api/chat/moderate.lhp", Permission = "chat.moderate" },
    ["/v1/emergency/lockdown"] = { Page = "plugin://http-base@noobwarrior.org/src/api/emergency/lockdown.lhp", Permission = "emergency" },
    ["/v1/emergency/takedown"] = { Page = "plugin://http-base@noobwarrior.org/src/api/emergency/takedown.lhp", Permission = "emergency" },
    ["/v1/emergency/purge"] = { Page = "plugin://http-base@noobwarrior.org/src/api/emergency/purge.lhp", Permission = "emergency" },
    ["/v1/emergency/signout-all"] = { Page = "plugin://http-base@noobwarrior.org/src/api/emergency/signout_all.lhp", Permission = "emergency" },
    ["/v1/logs/read"] = { Page = "plugin://http-base@noobwarrior.org/src/api/logs/read.lhp", Permission = "control_panel.execute" },
    ["/v1/logs/download"] = { Page = "plugin://http-base@noobwarrior.org/src/api/logs/download.lhp", Permission = "control_panel.execute" },
    ["/v1/logs/delete"] = { Page = "plugin://http-base@noobwarrior.org/src/api/logs/delete.lhp", Permission = "control_panel.execute" },
    ["/v1/shell/ticket"] = { Page = "plugin://http-base@noobwarrior.org/src/api/shell/ticket.lhp", Permission = "shell" },
    ["/v1/shell/socket"] = { Page = "plugin://http-base@noobwarrior.org/src/api/shell/socket.lhp", Permission = "shell" },
    ["/v1/files/list"] = { Page = "plugin://http-base@noobwarrior.org/src/api/files/list.lhp", Permission = "control_panel.execute" },
    ["/v1/files/search"] = { Page = "plugin://http-base@noobwarrior.org/src/api/files/search.lhp", Permission = "control_panel.execute" },
    ["/v1/files/properties"] = { Page = "plugin://http-base@noobwarrior.org/src/api/files/properties.lhp", Permission = "control_panel.execute" },
    ["/v1/files/action"] = { Page = "plugin://http-base@noobwarrior.org/src/api/files/action.lhp", Permission = "control_panel.execute" },
    ["/v1/files/upload"] = { Page = "plugin://http-base@noobwarrior.org/src/api/files/upload.lhp", Permission = "control_panel.execute" },
    ["/v1/files/download"] = { Page = "plugin://http-base@noobwarrior.org/src/api/files/download.lhp", Permission = "control_panel.execute" },
    ["/v1/tasks/list"] = { Page = "plugin://http-base@noobwarrior.org/src/api/tasks/list.lhp", Permission = "control_panel.execute" },
    ["/v1/tasks/get"] = { Page = "plugin://http-base@noobwarrior.org/src/api/tasks/get.lhp", Permission = "control_panel.execute" },
    ["/v1/tasks/save"] = { Page = "plugin://http-base@noobwarrior.org/src/api/tasks/save.lhp", Permission = "control_panel.execute" },
    ["/v1/tasks/delete"] = { Page = "plugin://http-base@noobwarrior.org/src/api/tasks/delete.lhp", Permission = "control_panel.execute" },
    ["/v1/tasks/run"] = { Page = "plugin://http-base@noobwarrior.org/src/api/tasks/run.lhp", Permission = "control_panel.execute" },
    ["/settings"] = "/src/account_page.lhp",
    ["/verify-email"] = "/src/account_page.lhp",
    ["/forgot-password"] = "/src/account_page.lhp",
    ["/reset-password"] = "/src/account_page.lhp",
    ["/confirm-password"] = "/src/account_page.lhp",
    ["/terms"] = "/src/account_page.lhp",
    ["/privacy"] = "/src/account_page.lhp",
    ["/accept-legal"] = "/src/account_page.lhp",
    ["/v1/account/accept-legal"] = "plugin://http-base@noobwarrior.org/src/api/account/accept_legal.lhp",
    ["/v1/account/email"] = "plugin://http-base@noobwarrior.org/src/api/account/email.lhp",
    ["/v1/account/password"] = "plugin://http-base@noobwarrior.org/src/api/account/password.lhp",
    ["/v1/account/picture"] = "plugin://http-base@noobwarrior.org/src/api/account/picture.lhp",
    ["/v1/account/forgot"] = "plugin://http-base@noobwarrior.org/src/api/account/forgot.lhp",
    ["/v1/account/reset"] = "plugin://http-base@noobwarrior.org/src/api/account/reset.lhp",
    ["/v1/profile/css"] = "plugin://http-base@noobwarrior.org/src/api/profile/css.lhp",
    ["/v1/profile/panels"] = "plugin://http-base@noobwarrior.org/src/api/profile/panels.lhp",
    ["/v1/profile/bio"] = "plugin://http-base@noobwarrior.org/src/api/profile/bio.lhp",
    ["/v1/profile/status"] = "plugin://http-base@noobwarrior.org/src/api/profile/status.lhp",
    ["/v1/home/panels"] = "plugin://http-base@noobwarrior.org/src/api/home/panels.lhp",
    ["/v1/avatar/settings"] = { Page = "plugin://http-base@noobwarrior.org/src/api/avatar/settings.lhp", Permission = "items.write" },
    ["/v1/avatar/save"] = "plugin://http-base@noobwarrior.org/src/api/avatar/save.lhp",
    ["/v1/avatar/render"] = "plugin://http-base@noobwarrior.org/src/api/avatar/render.lhp",
    ["/v1/avatar/scene"] = "plugin://http-base@noobwarrior.org/src/api/avatar/scene.lhp",
    ["/v1/email/settings"] = { Page = "plugin://http-base@noobwarrior.org/src/api/email/settings.lhp", Permission = "control_panel.execute" },
    ["/v1/email/test"] = { Page = "plugin://http-base@noobwarrior.org/src/api/email/test.lhp", Permission = "control_panel.execute" },
    ["/v1/registration/save"] = { Page = "plugin://http-base@noobwarrior.org/src/api/registration/save.lhp", Permission = "items.write" },
    ["/v1/invites/create"] = { Page = "plugin://http-base@noobwarrior.org/src/api/invites/create.lhp", Permission = "invites.create" },
    ["/v1/invites/revoke"] = { Page = "plugin://http-base@noobwarrior.org/src/api/invites/revoke.lhp", Permission = "invites.create" },
    ["/v1/invites/set-inviting"] = { Page = "plugin://http-base@noobwarrior.org/src/api/invites/set_inviting.lhp", Permission = "invites.manage" },
    ["/v1/invites/ban-branch"] = { Page = "plugin://http-base@noobwarrior.org/src/api/invites/ban_branch.lhp", Permission = "invites.manage" },
    ["/v1/styles/save"] = { Page = "plugin://http-base@noobwarrior.org/src/api/styles/save.lhp", Permission = "items.write" },
    ["/v1/styles/background"] = "plugin://http-base@noobwarrior.org/src/api/styles/background.lhp",
    ["/v1/banners/save"] = { Page = "plugin://http-base@noobwarrior.org/src/api/banners/save.lhp", Permission = "items.write" },
    ["/css/custom.css"] = "plugin://http-base@noobwarrior.org/src/custom_css.lhp",
    ["/css/custom-image"] = "plugin://http-base@noobwarrior.org/src/custom_image.lhp",
    ["/v1/styles/custom-css"] = { Page = "plugin://http-base@noobwarrior.org/src/api/styles/custom_css.lhp", Permission = "items.write" },
    ["/v1/styles/custom-image"] = { Page = "plugin://http-base@noobwarrior.org/src/api/styles/custom_image.lhp", Permission = "items.write" },
    ["/v1/reports/close"] = { Page = "plugin://http-base@noobwarrior.org/src/api/reports/close.lhp", Permission = "ban" },
    ["/v1/moderation/ban"] = { Page = "plugin://http-base@noobwarrior.org/src/api/moderation/ban.lhp", Permission = "ban" },
    ["/v1/moderation/unban"] = { Page = "plugin://http-base@noobwarrior.org/src/api/moderation/unban.lhp", Permission = "ban" },
    ["/v1/moderation/password"] = { Page = "plugin://http-base@noobwarrior.org/src/api/moderation/password.lhp", Permission = "users.password" },
    ["/v1/moderation/signout"] = { Page = "plugin://http-base@noobwarrior.org/src/api/moderation/signout.lhp", Permission = "users.signout" },
    ["/v1/registry/save"] = { Page = "plugin://http-base@noobwarrior.org/src/api/registry/save.lhp", Permission = "control_panel.execute" },
    ["/v1/site/pages"] = { Page = "plugin://http-base@noobwarrior.org/src/api/site/pages.lhp", Permission = "site.pages" },
    ["/v1/site/header"] = { Page = "plugin://http-base@noobwarrior.org/src/api/site/header.lhp", Permission = "site.pages" },
    ["/v1/moderation/set-rank"] = { Page = "plugin://http-base@noobwarrior.org/src/api/moderation/set_rank.lhp", Permission = "users.rank" },
    ["/v1/ranks/save"] = { Page = "plugin://http-base@noobwarrior.org/src/api/ranks/save.lhp", Permission = "control_panel.ranks" },
    ["/v1/ranks/delete"] = { Page = "plugin://http-base@noobwarrior.org/src/api/ranks/delete.lhp", Permission = "control_panel.ranks" },
    ["/v1/ranks/set-permission"] = { Page = "plugin://http-base@noobwarrior.org/src/api/ranks/set_permission.lhp", Permission = "control_panel.ranks" },
    ["/v1/forums/create-category"] = { Page = "plugin://http-base@noobwarrior.org/src/api/forums/create_category.lhp", Permission = "forums.structure" },
    ["/v1/forums/update-category"] = { Page = "plugin://http-base@noobwarrior.org/src/api/forums/update_category.lhp", Permission = "forums.structure" },
    ["/v1/forums/delete-category"] = { Page = "plugin://http-base@noobwarrior.org/src/api/forums/delete_category.lhp", Permission = "forums.structure" },
    ["/v1/forums/create-forum"] = { Page = "plugin://http-base@noobwarrior.org/src/api/forums/create_forum.lhp", Permission = "forums.structure" },
    ["/v1/forums/update-forum"] = { Page = "plugin://http-base@noobwarrior.org/src/api/forums/update_forum.lhp", Permission = "forums.structure" },
    ["/v1/forums/delete-forum"] = { Page = "plugin://http-base@noobwarrior.org/src/api/forums/delete_forum.lhp", Permission = "forums.structure" },
    ["/v1/federation/add-peer"] = { Page = "/src/api/federation/add_peer.lhp", Permission = "federation.manage" },
    ["/v1/federation/set-auto"] = { Page = "/src/api/federation/set_auto.lhp", Permission = "federation.manage" },
    ["/v1/federation/ban-peer"] = { Page = "/src/api/federation/ban_peer.lhp", Permission = "federation.manage" },
    ["/v1/federation/unban-peer"] = { Page = "/src/api/federation/unban_peer.lhp", Permission = "federation.manage" },
    ["/v1/federation/set-policy"] = { Page = "/src/api/federation/set_policy.lhp", Permission = "federation.manage" },
    ["/v1/join/mint-voucher"] = "/src/api/join/mint_voucher.lhp",
    ["/v1/join/verify-federated"] = "/src/api/join/verify_federated.lhp",
    ["/emu/v1/avatar/mine"] = "/src/api/avatar/mine.lhp",
    ["/emu/v1/avatar/catalog"] = "/src/api/avatar/catalog.lhp",
    ["/emu/v1/avatar/thumbnail"] = "/src/api/avatar/thumbnail.lhp",
    ["/v1/workshop/start-upload"] = "/src/api/workshop/start_upload.lhp",
    ["/v1/workshop/stream-upload"] = "/src/api/workshop/stream_upload.lhp",
    ["/v1/workshop/scan-upload"] = "/src/api/workshop/scan_upload.lhp",
    ["/v1/workshop/end-upload"] = "/src/api/workshop/end_upload.lhp",
    ["/v1/workshop/list"] = "/src/api/workshop/list.lhp",
    ["/v1/workshop/item"] = "/src/api/workshop/item.lhp",
    ["/v1/workshop/download"] = "/src/api/workshop/download.lhp",
    ["/v1/workshop/delete"] = "/src/api/workshop/delete.lhp",
    ["/v1/workshop/set-thumbnail"] = "/src/api/workshop/set_thumbnail.lhp",
    ["/v1/workshop/thumbnail"] = "/src/api/workshop/thumbnail.lhp",
    ["/v1/workshop/icon"] = "/src/api/workshop/icon.lhp",
    ["/v1/workshop/game-image"] = "/src/api/workshop/game_image.lhp",
    ["/v1/workshop/edit"] = "/src/api/workshop/edit.lhp",
    ["/v1/workshop/comment"] = "/src/api/workshop/comment.lhp",
    ["/v1/workshop/comment-delete"] = "/src/api/workshop/comment_delete.lhp",
    ["/v1/workshop/manifest"] = "/src/api/workshop/manifest.lhp",
    ["/v1/workshop/play"] = "/src/api/workshop/play.lhp",
    ["/v1/workshop/list-server"] = "/src/api/workshop/list_server.lhp",
    ["/v1/workshop/play-status"] = "/src/api/workshop/play_status.lhp",
    ["/v1/volunteer/register"] = "/src/api/volunteer/register.lhp",
    ["/v1/volunteer/poll"] = "/src/api/volunteer/poll.lhp",
    ["/v1/volunteer/job-update"] = "/src/api/volunteer/job_update.lhp",

    -- Federation protocol
    ["/fed/v1/info"] = "/src/api/fed/info.lhp",
    ["/fed/v1/rotate-key"] = "/src/api/fed/rotate_key.lhp",
    ["/fed/v1/users/:username"] = "/src/api/fed/user.lhp",
    ["/fed/v1/avatar"] = "/src/api/fed/avatar.lhp",
    ["/fed/v1/catalog"] = "/src/api/fed/catalog.lhp",
    ["/fed/v1/thumbnail"] = "/src/api/fed/thumbnail.lhp",
    ["/fed/v1/asset"] = "/src/api/fed/asset.lhp",
    ["/fed/v1/inbox"] = "/src/api/fed/inbox.lhp",
    ["/fed/v1/chat"] = "/src/api/fed/chat.lhp",
    ["/fed/v1/servers"] = "/src/api/servers.lhp",
    ["/fed/v1/games"] = "/src/api/fed/games.lhp",
    ["/fed/v1/game-icon"] = "/src/api/fed/game_icon.lhp",
    ["/fed/v1/forums"] = "/src/api/fed/forums.lhp",
    ["/fed/v1/forum-post"] = "/src/api/fed/forum_post.lhp",
    ["/fed/v1/peers"] = "/src/api/fed/peers.lhp",
    ["/fed/v1/workshop"] = "/src/api/fed/workshop.lhp",
    ["/fed/v1/workshop/item"] = "/src/api/fed/workshop_item.lhp",
    ["/fed/v1/workshop/thumbnail"] = "/src/api/workshop/thumbnail.lhp",
    ["/fed/v1/workshop/game"] = "/src/api/fed/workshop_game.lhp",
    ["/fed/v1/workshop/image"] = "/src/api/fed/workshop_game_image.lhp",
    ["/fed/v1/workshop/comment"] = "/src/api/fed/workshop_comment.lhp",
    ["/fed/v1/statuses"] = "/src/api/fed/statuses.lhp",
    ["/fed/v1/status-reply"] = "/src/api/fed/status_reply.lhp"
}

-- Polling traffic has its own budget so a busy room doesn't consume the sign-in allowance.
local perMinute = {
    ["/v1/login"] = 20,
    ["/v1/create-account"] = 5,
    ["/v1/emu-ping"] = 120,
    ["/v1/tunnel/rooms/create"] = 12,
    ["/v1/tunnel/rooms/resolve"] = 60,
    ["/v1/tunnel/visit"] = 30,
    ["/v1/tunnel/offer"] = 60,
    ["/v1/tunnel/relay-request"] = 60,
    ["/v1/tunnel/relay"] = 120,
    ["/v1/tunnel/host-poll"] = 1200,
    ["/v1/tunnel/session"] = 2400,
    ["/v1/workshop/start-upload"] = 10,
}
local function ratePolicy(path)
    if path:sub(1, 8) == "/fed/v1/" then return "federation", 300, 60 end
    if path:sub(1, 6) == "/room/" then return "invite", 60, 60 end
    if perMinute[path] then return path, perMinute[path], 60 end
end

master = http_base.CreateServer({
    RatePolicy = ratePolicy,
    ClientIp = _G.MASTERSERVER_CLIENT_IP,
    Name = "MasterServer",
    Sitemap = sitemap,
    OfflinePage = "/src/offline.lhp",
    Target = "master",
})
assert(master:SetTlsCertificates(reg.GetKeyValue("master.ssl.cert"), reg.GetKeyValue("master.ssl.key")),
    "Set both master.ssl.cert and master.ssl.key or leave both blank.")
master:OnMaintenance(function()
    http_base.RateLimit.Sweep()
    _G.MASTERSERVER_SWEEP_EMU_SERVERS()
end)
_G.MASTERSERVER_HTTP = master
master:MountVolume("/", "/static") -- also mount our own static directory alongside the shared http server's
if reg.GetKeyValue("master.autostart") then
    local http_port = reg.GetKeyValue("master.http_port") or 80
    local https_port = reg.GetKeyValue("master.https_port") or 443
    master:Start(http_port)
    if master:StartSecure(https_port) < 0 then
        print("Could not start master HTTPS. Check the certificate, key and port.")
        return
    end
    print(string.format("Automatically started master server! HTTP server listening on port %d and HTTPS server listening on port %d", http_port, https_port))
end
