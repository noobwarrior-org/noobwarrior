-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Master Server
-- File: tunnel.lua
-- Description: Ephemeral room registry, invite codes, external TURN, ICE signaling, and WS relay tickets
-- Started by: Hattozo
-- Started on: 12/31/2026
-- ////////////////////////////////////////////////////////////////////////////////
local tunnel = {}

local ROOM_TIMEOUT_SECS = 30
local OFFER_TIMEOUT_SECS = 20
local SESSION_TIMEOUT_SECS = 30
local RELAY_TICKET_TTL_SECS = 20
local VISITOR_TTL_SECS = 60
local ICE_REFRESH_SECS = 3000
local CLOUDFLARE_TTL_SECS = 3600
local CLOUDFLARE_REFRESH_SECS = 1500
local CLOUDFLARE_RETRY_SECS = 60
local MAX_SDP_BYTES = 65536
local MAX_BODY_BYTES = 131072
local CODE_ALPHABET = "0123456789ABCDEFGHJKMNPQRSTVWXYZ"

local rooms = {}
local sessions = {}
local joinCodes = {}
local visitors = {}
local relayTickets = {}

-- Cached Cloudflare Realtime TURN credentials refreshed asynchronously so requests never block.
local cfState = {
    Servers = nil,
    FetchedAt = 0,
    ExpiresAt = 0,
    InFlight = false,
    NextAttemptAt = 0,
    LastError = nil,
}

_G.TUNNEL_ROOMS = rooms
_G.TUNNEL_SESSIONS = sessions

local function getConfig(key)
    return reg.GetKeyValue("master.tunnel." .. key)
end

local function defineSetting(key, defaultValue, comment)
    reg.SetKeyValueIfNotSet("master.tunnel." .. key, defaultValue)
    reg.SetKeyComment("master.tunnel." .. key, comment)
end

defineSetting("enabled", true, "Allow NAT-traversed rooms and ICE signaling.")
defineSetting("turn_enabled", false, "Run the built-in STUN/TURN relay on this master server.")
defineSetting("turn_host", "", "Public hostname or IP advertised for STUN/TURN. Defaults to master.domain.")
defineSetting("turn_port", 3478, "UDP port for the built-in STUN/TURN server.")
defineSetting("relay_port_begin", 49201, "First UDP relay port used by master TURN allocations.")
defineSetting("relay_port_end", 49400, "Last UDP relay port used by master TURN allocations.")
defineSetting("max_allocations", 128, "Maximum simultaneous TURN allocations on the master server.")
defineSetting(
    "external_stun_urls",
    { "stun:stun.l.google.com:19302", "stun:stun.cloudflare.com:3478" },
    "Public STUN fallback servers used for P2P hole punching."
)
defineSetting("ws_relay_enabled", true, "Allow WebSocket relay fallback over HTTPS when direct P2P hole punching fails. Works behind Cloudflare Tunnel and reverse proxies.")
defineSetting("max_ws_relays", 32, "Maximum simultaneous WebSocket-relayed peer connections on this master server.")
defineSetting("cloudflare_turn_token_id", "", "Cloudflare Realtime TURN key ID. When set alongside cloudflare_turn_api_token, mints global anycast TURN credentials automatically.")
defineSetting("cloudflare_turn_api_token", "", "Cloudflare Realtime TURN API token matching cloudflare_turn_token_id.")
defineSetting("external_turn_urls", {}, "External TURN server URIs, e.g. { \"turn:turn.example.org:3478?transport=udp\", \"turns:turn.example.org:5349?transport=tcp\" }.")
defineSetting("external_turn_secret", "", "Shared secret for RFC 5766 / coturn time-limited HMAC-SHA1 TURN credentials.")
defineSetting("external_turn_username", "", "Static username for external TURN servers that do not use a shared HMAC secret.")
defineSetting("external_turn_password", "", "Static password for external TURN servers that do not use a shared HMAC secret.")
defineSetting("max_rooms_per_user", 4, "Maximum concurrent rooms per account or anonymous IP.")
defineSetting("max_pending_offers_per_room", 16, "Maximum unanswered join offers queued per room.")

if getConfig("enabled") and getConfig("turn_enabled") then
    local host = tostring(getConfig("turn_host") or "")
    if host == "" then
        host = _G.MASTERSERVER_DOMAIN():gsub(":%d+$", "")
    end
    tunnel.Relay = StunTurnServer.new()
    local started = tunnel.Relay:Start({
        Host = host,
        Port = getConfig("turn_port"),
        Begin = getConfig("relay_port_begin"),
        End = getConfig("relay_port_end"),
        Max = getConfig("max_allocations"),
    })
    if not started then
        print("[master] TURN relay failed to start")
    end
end

local function randomHex(byteCount)
    local hex = StunTurnServer.Token(byteCount)
    assert(#hex == 2 * byteCount, "failed to generate random token")
    return hex
end

local function sanitizeLabel(value)
    if type(value) ~= "string" then
        return ""
    end
    return value:sub(1, 200)
end

local function isNonEmptyString(value)
    return type(value) == "string" and value:match("%S") ~= nil
end

local function generateJoinCode()
    local code
    repeat
        local chars = randomHex(8):gsub("..", function(hexPair)
            local idx = (tonumber(hexPair, 16) % 32) + 1
            return CODE_ALPHABET:sub(idx, idx)
        end)
        code = "NW-" .. chars:sub(1, 4) .. "-" .. chars:sub(5)
    until joinCodes[code] == nil
    return code
end

local function hasCloudflareTurnConfig()
    return isNonEmptyString(getConfig("cloudflare_turn_token_id"))
        and isNonEmptyString(getConfig("cloudflare_turn_api_token"))
end

local function normalizeCloudflareIceServers(rawList, ttl)
    local out = {}
    if type(rawList) ~= "table" then
        return out
    end
    local items = rawList
    -- Cloudflare may return either an object { urls = {...}, username, credential } or an array of them.
    if rawList.urls ~= nil then
        items = { rawList }
    end
    for _, item in ipairs(items) do
        if type(item) == "table" then
            local urls = type(item.urls) == "table" and item.urls or { item.urls }
            for _, u in ipairs(urls) do
                if type(u) == "string" and u ~= "" then
                    if u:sub(1, 5) == "stun:" then
                        out[#out + 1] = { urls = u }
                    elseif u:sub(1, 5) == "turn:" or u:sub(1, 6) == "turns:" then
                        out[#out + 1] = {
                            urls = u,
                            username = item.username,
                            credential = item.credential,
                            ttl = ttl,
                        }
                    end
                end
            end
        end
    end
    return out
end

function tunnel.RefreshCloudflareTurn()
    if not getConfig("enabled") or not hasCloudflareTurnConfig() then
        cfState.Servers = nil
        cfState.LastError = nil
        return
    end
    local now = os.time()
    if cfState.InFlight or now < cfState.NextAttemptAt then
        return
    end
    if cfState.Servers ~= nil and (now - cfState.FetchedAt) < CLOUDFLARE_REFRESH_SECS and cfState.ExpiresAt > now + 300 then
        return
    end

    local tokenId = tostring(getConfig("cloudflare_turn_token_id"))
    local apiToken = tostring(getConfig("cloudflare_turn_api_token"))
    local endpoint = "https://rtc.live.cloudflare.com/v1/turn/keys/"
        .. _G.MASTERSERVER_URL_ENCODE(tokenId)
        .. "/credentials/generate-ice-servers"

    cfState.InFlight = true
    local client = NetClient.new()
    client:SetTimeout(8)
    client:SetConnectTimeout(4)
    client:SetHeader("Authorization", "Bearer " .. apiToken)
    client:PostAsync(endpoint, json.stringify({ ttl = CLOUDFLARE_TTL_SECS }), "application/json", function(res)
        cfState.InFlight = false
        local finishedAt = os.time()
        if not res or not res.Ok or (res.Status and res.Status >= 400) then
            cfState.LastError = (res and res.Status) and ("HTTP " .. tostring(res.Status)) or "request failed"
            cfState.NextAttemptAt = finishedAt + CLOUDFLARE_RETRY_SECS
            return
        end
        local ok, parsed = pcall(json.parse, res.Body or "")
        if not ok or type(parsed) ~= "table" or type(parsed.iceServers) ~= "table" then
            cfState.LastError = "malformed response"
            cfState.NextAttemptAt = finishedAt + CLOUDFLARE_RETRY_SECS
            return
        end
        local normalized = normalizeCloudflareIceServers(parsed.iceServers, CLOUDFLARE_TTL_SECS)
        if #normalized == 0 then
            cfState.LastError = "no ICE servers returned"
            cfState.NextAttemptAt = finishedAt + CLOUDFLARE_RETRY_SECS
            return
        end
        cfState.Servers = normalized
        cfState.FetchedAt = finishedAt
        cfState.ExpiresAt = finishedAt + CLOUDFLARE_TTL_SECS
        cfState.NextAttemptAt = finishedAt + CLOUDFLARE_REFRESH_SECS
        cfState.LastError = nil
    end)
end

-- Kick off an initial Cloudflare TURN fetch at startup if configured.
tunnel.RefreshCloudflareTurn()

local function appendFallbackStun(servers)
    for _, url in ipairs(getConfig("external_stun_urls") or {}) do
        if type(url) == "string" and url ~= "" then
            servers[#servers + 1] = { urls = url }
        end
    end
end

local function buildExternalTurnServers()
    local urls = getConfig("external_turn_urls")
    if type(urls) ~= "table" or #urls == 0 then
        return nil
    end

    local username, password
    local ttl = 3600
    local secret = getConfig("external_turn_secret")
    if isNonEmptyString(secret) then
        local expiry = os.time() + ttl
        username = tostring(expiry) .. ":nw-" .. randomHex(4)
        password = crypto.HmacSha1Base64(secret, username)
        if password == "" then
            return nil
        end
    elseif isNonEmptyString(getConfig("external_turn_username"))
        and isNonEmptyString(getConfig("external_turn_password"))
    then
        username = tostring(getConfig("external_turn_username"))
        password = tostring(getConfig("external_turn_password"))
    else
        return nil
    end

    local servers = {}
    appendFallbackStun(servers)
    for _, url in ipairs(urls) do
        if type(url) == "string" and (url:sub(1, 5) == "turn:" or url:sub(1, 6) == "turns:") then
            servers[#servers + 1] = {
                urls = url,
                username = username,
                credential = password,
                ttl = ttl,
            }
        end
    end
    return servers
end

local function buildIceServers(quota)
    -- 1. Built-in local libjuice STUN/TURN server
    if tunnel.Relay ~= nil then
        local username, password, urls = tunnel.Relay:IssueCredentials(3600, quota or 4)
        if username ~= "" then
            return {
                { urls = urls[1] },
                { urls = urls[2], username = username, credential = password, ttl = 3600 },
            }
        end
    end

    -- 2. Cloudflare Realtime TURN (async-refreshed cache)
    if hasCloudflareTurnConfig() then
        tunnel.RefreshCloudflareTurn()
        if cfState.Servers ~= nil and cfState.ExpiresAt > os.time() + 60 then
            local remaining = math.max(60, cfState.ExpiresAt - os.time())
            local servers = {}
            for _, entry in ipairs(cfState.Servers) do
                if entry.credential ~= nil then
                    servers[#servers + 1] = {
                        urls = entry.urls,
                        username = entry.username,
                        credential = entry.credential,
                        ttl = remaining,
                    }
                else
                    servers[#servers + 1] = { urls = entry.urls }
                end
            end
            return servers
        end
    end

    -- 3. External TURN (coturn HMAC shared secret or static credentials)
    local externalTurn = buildExternalTurnServers()
    if externalTurn ~= nil then
        return externalTurn
    end

    -- 4. Public STUN fallback for direct P2P hole punching
    local servers = {}
    appendFallbackStun(servers)
    return servers
end

local function formatIdentity(user)
    if user == nil then
        return ""
    end
    if user.Remote then
        return tostring(user.Name or "")
    end
    return _G.MASTERSERVER_FULL_IDENTITY(user.Name)
end

local function ownerKey(user, clientIp)
    if user ~= nil then
        return "user:" .. tostring(user.Id or formatIdentity(user))
    end
    return "ip:" .. tostring(clientIp or "")
end

local function buildWebSocketBaseUrl()
    local base = tostring(_G.MASTERSERVER_FEDERATION.SelfBaseUrl() or ""):gsub("/+$", "")
    if base:sub(1, 8) == "https://" then
        return "wss://" .. base:sub(9)
    end
    if base:sub(1, 7) == "http://" then
        return "ws://" .. base:sub(8)
    end
    return base
end

local function publishPublicRoom(room)
    if room.Visibility ~= "public" then
        return
    end
    _G.EMU_SERVERS["room:" .. room.RoomId] = {
        Transport = "tunnel",
        RoomId = room.RoomId,
        Ip = "",
        Port = 0,
        InstanceId = room.InstanceId,
        HostIdentity = room.HostIdentity,
        HostName = room.HostName,
        HostUserId = room.HostUserId,
        Name = room.EmulatorName,
        Reachable = true,
        LastSeen = room.LastHeartbeat,
        FirstSeen = room.CreatedAt,
        Servers = {
            {
                Pid = 0,
                PlaceId = room.PlaceId,
                PlaceName = room.PlaceName,
                Players = room.Players,
                MaxPlayers = room.MaxPlayers,
                Version = room.EngineVersion,
                FirstSeen = room.CreatedAt,
                LastSeen = room.LastHeartbeat,
            },
        },
    }
end

local function isJoinerAllowed(room, user, joinCode)
    if user == nil and reg.GetKeyValue("master.auth.require_for_joining") then
        return false
    end
    if room.Visibility == "private" then
        return joinCode ~= "" and joinCode == room.JoinCode
    end
    if room.Visibility == "public" then
        return true
    end
    if user == nil then
        return false
    end
    if room.HostUserId ~= nil and user.Id == room.HostUserId then
        return true
    end
    return _G.MASTERSERVER_FRIENDS.Status(room.HostUserId, user.Name) == "friends"
end

local function stripCodeDomain(raw)
    local text = sanitizeLabel(raw)
    local bare = text:match("^([^@]+)")
    return (bare or text):upper()
end

local function lookupRoom(body)
    local roomId = body.RoomId or body.roomId
    if roomId ~= nil and rooms[roomId] ~= nil then
        return rooms[roomId], stripCodeDomain(body.code or body.JoinCode)
    end
    local code = stripCodeDomain(body.code or body.JoinCode)
    local resolvedId = joinCodes[code]
    return resolvedId and rooms[resolvedId] or nil, code
end

function tunnel.Close(roomId)
    local room = rooms[roomId]
    if room == nil then
        return
    end
    joinCodes[room.JoinCode] = nil
    rooms[roomId] = nil
    _G.EMU_SERVERS["room:" .. roomId] = nil
    for sessionId, session in pairs(sessions) do
        if session.RoomId == roomId then
            sessions[sessionId] = nil
        end
    end
    for relayToken, ticket in pairs(relayTickets) do
        if ticket.RoomId == roomId then
            relayTickets[relayToken] = nil
            core.TunnelRelayClose(relayToken)
        end
    end
    for relayToken in pairs(room.ActiveRelayTokens or {}) do
        core.TunnelRelayClose(relayToken)
    end
end

function tunnel.Sweep()
    local now = os.time()
    for key, visitor in pairs(visitors) do
        if visitor.Expires <= now then
            visitors[key] = nil
        end
    end
    for roomId, room in pairs(rooms) do
        if now - room.LastHeartbeat >= ROOM_TIMEOUT_SECS then
            tunnel.Close(roomId)
        end
    end
    for sessionId, session in pairs(sessions) do
        local ttl = session.State == "offering" and OFFER_TIMEOUT_SECS or SESSION_TIMEOUT_SECS
        if now - session.CreatedAt >= ttl then
            sessions[sessionId] = nil
            local room = rooms[session.RoomId]
            if room ~= nil then
                room.PendingOffers[sessionId] = nil
            end
        end
    end
    for relayToken, ticket in pairs(relayTickets) do
        if now - ticket.CreatedAt >= RELAY_TICKET_TTL_SECS then
            relayTickets[relayToken] = nil
            local room = rooms[ticket.RoomId]
            if room ~= nil and room.PendingRelays ~= nil then
                room.PendingRelays[relayToken] = nil
            end
        end
    end
    tunnel.RefreshCloudflareTurn()
end

-- Exchanges a single-use federated join voucher for a short-lived signaling token.
-- The game host's emulator still requires its own voucher when the Roblox client joins.
function tunnel.Visit(body)
    tunnel.Sweep()
    local fed = _G.MASTERSERVER_FEDERATION
    if not getConfig("enabled")
        or type(body.identity) ~= "string"
        or type(body.actionId) ~= "string"
        or type(body.body) ~= "string"
        or type(body.signature) ~= "string"
    then
        return nil
    end
    local name, domain = fed.ParseIdentity(body.identity)
    if not name or fed.IsLocalDomain(domain) or not fed.PeerPublicKey(domain) then
        return nil
    end
    local verified = fed.VerifyFederatedJoin(
        body.identity, body.actionId, body.body, true, body.signature, body.timestamp
    )
    if verified == nil then
        return nil
    end
    local key = "visitor." .. randomHex(32)
    visitors[key] = {
        Name = verified.name,
        Remote = true,
        Expires = os.time() + VISITOR_TTL_SECS,
    }
    return key
end

function tunnel.ResolveJoiner(sessionCookie)
    local visitor = visitors[sessionCookie]
    if visitor ~= nil and visitor.Expires > os.time() then
        return visitor
    end
    return _G.MASTERSERVER_RESOLVE_SESSION_USER(sessionCookie)
end

function tunnel.Link(field, value)
    return "noobwarrior://join?v=3&master="
        .. _G.MASTERSERVER_URL_ENCODE(_G.MASTERSERVER_FEDERATION.SelfBaseUrl())
        .. "&" .. field .. "=" .. _G.MASTERSERVER_URL_ENCODE(tostring(value))
end

function tunnel.GetRelayStatus()
    tunnel.Sweep()
    local roomCount, sessionCount = 0, 0
    for _ in pairs(rooms) do roomCount = roomCount + 1 end
    for _ in pairs(sessions) do sessionCount = sessionCount + 1 end

    local wsActive, wsWaiting = core.TunnelRelayStats()

    local turnMode = "disabled"
    local turnDetail = "TURN is off (using public STUN for direct P2P hole punching)."
    if tunnel.Relay ~= nil then
        local running, port, count = tunnel.Relay:Stats()
        if running then
            turnMode = "builtin"
            turnDetail = string.format("Built-in TURN is listening on UDP port %d (%d active credentials).", port, count)
        else
            turnMode = "error"
            turnDetail = "Built-in TURN failed to start. Check the bind port and server log."
        end
    elseif hasCloudflareTurnConfig() then
        if cfState.Servers ~= nil and cfState.ExpiresAt > os.time() then
            turnMode = "cloudflare"
            turnDetail = "Cloudflare Realtime TURN is active (global UDP + TLS 443 relay)."
        elseif cfState.LastError ~= nil then
            turnMode = "error"
            turnDetail = "Cloudflare Realtime TURN refresh failed (" .. tostring(cfState.LastError) .. ")."
        else
            turnMode = "cloudflare"
            turnDetail = "Fetching Cloudflare Realtime TURN credentials..."
        end
    elseif buildExternalTurnServers() ~= nil then
        turnMode = "external"
        local count = #(getConfig("external_turn_urls") or {})
        turnDetail = string.format("External TURN configured (%d server URI%s).", count, count == 1 and "" or "s")
    end

    return {
        TurnMode = turnMode,
        TurnDetail = turnDetail,
        WsRelayEnabled = getConfig("ws_relay_enabled") == true,
        WsMaxPairs = tonumber(getConfig("max_ws_relays")) or 32,
        WsActivePairs = wsActive,
        WsWaitingSockets = wsWaiting,
        OpenRooms = roomCount,
        SignalingSessions = sessionCount,
    }
end

function tunnel.CreateRoom(body, user, clientIp)
    if user ~= nil and user.Remote then
        return 403
    end
    local visibility = body.Visibility
    if visibility ~= "private" and visibility ~= "friends" and visibility ~= "public" then
        return 400
    end
    if user == nil and (visibility == "friends" or reg.GetKeyValue("master.auth.require_for_hosting")) then
        return 401
    end

    local owner = ownerKey(user, clientIp)
    local activeCount = 0
    for _, existing in pairs(rooms) do
        if existing.Owner == owner then
            activeCount = activeCount + 1
        end
    end
    if activeCount >= (tonumber(getConfig("max_rooms_per_user")) or 4) then
        return 429
    end

    local now = os.time()
    local roomId = randomHex(16)
    local code = generateJoinCode()
    local hostSecret = randomHex(32)
    local room = {
        RoomId = roomId,
        JoinCode = code,
        HostSecret = hostSecret,
        Owner = owner,
        Visibility = visibility,
        HostName = user and user.Name or "Guest",
        HostIdentity = formatIdentity(user),
        HostUserId = user and user.Id or nil,
        InstanceId = sanitizeLabel(body.InstanceId),
        EmulatorName = sanitizeLabel(body.Name),
        PlaceId = tonumber(body.PlaceId) or 0,
        PlaceName = sanitizeLabel(body.PlaceName),
        EngineVersion = sanitizeLabel(body.Version),
        Players = 0,
        MaxPlayers = tonumber(body.MaxPlayers) or 32,
        LastHeartbeat = now,
        CreatedAt = now,
        LastIceRefresh = now,
        PendingOffers = {},
        PendingRelays = {},
        ActiveRelayTokens = {},
    }
    rooms[roomId] = room
    joinCodes[code] = roomId
    publishPublicRoom(room)

    return 200, {
        RoomId = roomId,
        JoinCode = code,
        HostSecret = hostSecret,
        IceServers = buildIceServers(64),
        WsRelayEnabled = getConfig("ws_relay_enabled") == true,
    }
end

function tunnel.ResolveRoom(body, user, includeIce)
    local room, code = lookupRoom(body)
    if room == nil then
        return 404
    end
    if not isJoinerAllowed(room, user, code) then
        return 403
    end
    return 200, {
        RoomId = room.RoomId,
        PlaceId = room.PlaceId,
        PlaceName = room.PlaceName,
        HostName = room.HostName,
        HostIdentity = room.HostIdentity,
        EmulatorName = room.EmulatorName,
        Version = room.EngineVersion,
        Players = room.Players,
        Visibility = room.Visibility,
        IceServers = includeIce and buildIceServers() or nil,
        WsRelayEnabled = includeIce and (getConfig("ws_relay_enabled") == true) or nil,
    }
end

function tunnel.SubmitOffer(body, user, clientIp)
    local room, code = lookupRoom(body)
    if room == nil then
        return 404
    end
    if not isJoinerAllowed(room, user, code) then
        return 403
    end
    if type(body.OfferSdp) ~= "string" or #body.OfferSdp == 0 or #body.OfferSdp > MAX_SDP_BYTES then
        return 400
    end

    local pendingCount = 0
    for _ in pairs(room.PendingOffers) do
        pendingCount = pendingCount + 1
    end
    if pendingCount >= (tonumber(getConfig("max_pending_offers_per_room")) or 16) then
        return 429
    end

    local sessionId = randomHex(24)
    sessions[sessionId] = {
        SessionId = sessionId,
        RoomId = room.RoomId,
        Owner = ownerKey(user, clientIp),
        State = "offering",
        CreatedAt = os.time(),
    }
    room.PendingOffers[sessionId] = {
        SessionId = sessionId,
        JoinerIdentity = formatIdentity(user),
        OfferSdp = body.OfferSdp,
        RelayOnly = body.RelayOnly == true,
    }
    return 200, { SessionId = sessionId }
end

function tunnel.RequestRelay(body, user, clientIp)
    if getConfig("ws_relay_enabled") ~= true then
        return 503
    end
    local room, code = lookupRoom(body)
    if room == nil then
        return 404
    end
    if not isJoinerAllowed(room, user, code) then
        return 403
    end

    local activePairs, waitingSockets = core.TunnelRelayStats()
    local maxPairs = tonumber(getConfig("max_ws_relays")) or 32
    if activePairs + waitingSockets >= maxPairs then
        return 429
    end

    local pendingCount = 0
    for _ in pairs(room.PendingRelays) do
        pendingCount = pendingCount + 1
    end
    if pendingCount >= (tonumber(getConfig("max_pending_offers_per_room")) or 16) then
        return 429
    end

    local relayToken = randomHex(32)
    local wsBase = buildWebSocketBaseUrl()
    local joinerUrl = wsBase .. "/v1/tunnel/relay?token=" .. relayToken .. "&role=joiner"
    local hostUrl = wsBase .. "/v1/tunnel/relay?token=" .. relayToken .. "&role=host"

    relayTickets[relayToken] = {
        RoomId = room.RoomId,
        CreatedAt = os.time(),
        HostUsed = false,
        JoinerUsed = false,
    }
    room.PendingRelays[relayToken] = {
        RelayToken = relayToken,
        RelayUrl = hostUrl,
        JoinerIdentity = formatIdentity(user),
        Sent = false,
    }
    room.ActiveRelayTokens[relayToken] = true

    return 200, {
        RelayToken = relayToken,
        RelayUrl = joinerUrl,
    }
end

function tunnel.ConsumeRelayTicket(relayToken, role)
    tunnel.Sweep()
    if getConfig("ws_relay_enabled") ~= true then
        return false, 503, "WebSocket relay is disabled."
    end
    if type(relayToken) ~= "string" or (role ~= "host" and role ~= "joiner") then
        return false, 400, "Invalid relay parameters."
    end
    local ticket = relayTickets[relayToken]
    if ticket == nil then
        return false, 403, "Invalid or expired relay token."
    end
    if role == "host" then
        if ticket.HostUsed then
            return false, 403, "Host relay slot already used."
        end
        ticket.HostUsed = true
    else
        if ticket.JoinerUsed then
            return false, 403, "Joiner relay slot already used."
        end
        ticket.JoinerUsed = true
    end
    if ticket.HostUsed and ticket.JoinerUsed then
        relayTickets[relayToken] = nil
    end
    return true, tonumber(getConfig("max_ws_relays")) or 32
end

function tunnel.PollSession(body, user, clientIp)
    local session = sessions[body.sessionId or body.SessionId]
    if session == nil then
        return 404
    end
    if session.Owner ~= ownerKey(user, clientIp) then
        return 403
    end
    if session.State == "answered" then
        sessions[session.SessionId] = nil
    end
    return 200, {
        State = session.State,
        AnswerSdp = session.AnswerSdp,
        Error = session.Error,
    }
end

function tunnel.CloseRoom(body)
    local room = lookupRoom(body)
    if room == nil then
        return 404
    end
    if body.HostSecret ~= room.HostSecret then
        return 403
    end
    tunnel.Close(room.RoomId)
    return 200, { Closed = true }
end

function tunnel.HostPoll(body)
    local room = lookupRoom(body)
    if room == nil then
        return 404
    end
    if body.HostSecret ~= room.HostSecret then
        return 403
    end

    local now = os.time()
    room.LastHeartbeat = now
    room.Players = tonumber(body.Players) or room.Players
    room.PlaceId = tonumber(body.PlaceId) or room.PlaceId
    if body.PlaceName ~= nil then
        room.PlaceName = sanitizeLabel(body.PlaceName)
    end
    if body.Version ~= nil then
        room.EngineVersion = sanitizeLabel(body.Version)
    end
    publishPublicRoom(room)

    local offers = {}
    for sessionId, offer in pairs(room.PendingOffers) do
        local session = sessions[sessionId]
        if session == nil then
            room.PendingOffers[sessionId] = nil
        elseif not session.Sent then
            offer.IceServers = buildIceServers()
            offers[#offers + 1] = offer
            session.Sent = true
        end
    end

    local relayRequests = {}
    for relayToken, relayReq in pairs(room.PendingRelays) do
        if relayTickets[relayToken] == nil then
            room.PendingRelays[relayToken] = nil
        elseif not relayReq.Sent then
            relayRequests[#relayRequests + 1] = {
                RelayToken = relayReq.RelayToken,
                RelayUrl = relayReq.RelayUrl,
                JoinerIdentity = relayReq.JoinerIdentity,
            }
            relayReq.Sent = true
            room.PendingRelays[relayToken] = nil
        end
    end

    local reply = {
        Offers = offers,
        RelayRequests = relayRequests,
    }
    if now - room.LastIceRefresh >= ICE_REFRESH_SECS then
        reply.IceServers = buildIceServers(64)
        room.LastIceRefresh = now
    end
    return 200, reply
end

function tunnel.SubmitAnswer(body)
    local session = sessions[body.sessionId or body.SessionId]
    local room = session and rooms[session.RoomId] or lookupRoom(body)
    if room == nil then
        return 404
    end
    if body.HostSecret ~= room.HostSecret then
        return 403
    end
    if session == nil or session.RoomId ~= room.RoomId or session.State ~= "offering" then
        return 400
    end
    if not body.Error and (type(body.AnswerSdp) ~= "string" or #body.AnswerSdp > MAX_SDP_BYTES) then
        return 400
    end

    session.AnswerSdp = body.AnswerSdp
    session.Error = body.Error and sanitizeLabel(body.Error) or nil
    session.State = "answered"
    room.PendingOffers[session.SessionId] = nil
    return 200, { Accepted = true }
end

function tunnel.Request(action, body, user, clientIp)
    tunnel.Sweep()
    if not getConfig("enabled") then
        return 503
    end

    if action == "create" then return tunnel.CreateRoom(body, user, clientIp) end
    if action == "resolve" then return tunnel.ResolveRoom(body, user, true) end
    if action == "invite" then return tunnel.ResolveRoom(body, user, false) end
    if action == "offer" then return tunnel.SubmitOffer(body, user, clientIp) end
    if action == "relay-request" then return tunnel.RequestRelay(body, user, clientIp) end
    if action == "session" then return tunnel.PollSession(body, user, clientIp) end
    if action == "close" then return tunnel.CloseRoom(body) end
    if action == "host-poll" then return tunnel.HostPoll(body) end
    if action == "answer" then return tunnel.SubmitAnswer(body) end
    return 400
end

-- Shared request parser/dispatcher used by src/api/tunnel/*.lhp endpoints.
-- Returns (httpStatus, jsonBodyOrNil).
function tunnel.HandleEndpoint(expectedMethod, action, allowVisitor, req)
    if req.Method ~= expectedMethod then
        return 405, nil
    end

    local body
    if expectedMethod == "GET" then
        body = req.Get or {}
    else
        local raw = req.RawPost or ""
        if #raw > MAX_BODY_BYTES then
            return 413, nil
        end
        local ok, parsed = pcall(json.parse, raw)
        if not ok or type(parsed) ~= "table" then
            return 400, nil
        end
        body = parsed
    end

    local user = allowVisitor
        and tunnel.ResolveJoiner(req.Cookie)
        or _G.MASTERSERVER_RESOLVE_SESSION_USER(req.Cookie)
    local status, data = tunnel.Request(action, body, user, _G.MASTERSERVER_CLIENT_IP(req.Server))
    return status, data and json.stringify(data) or "{}"
end

return tunnel
