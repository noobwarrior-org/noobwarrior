-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Master Server
-- File: tunnel.lua
-- Description: Ephemeral room registry, invite codes, and WebRTC/ICE signaling
-- Started by: Hattozo
-- Started on: 12/31/2026
-- ////////////////////////////////////////////////////////////////////////////////
local tunnel = {}

local ROOM_TIMEOUT_SECS = 30
local OFFER_TIMEOUT_SECS = 20
local SESSION_TIMEOUT_SECS = 30
local VISITOR_TTL_SECS = 60
local ICE_REFRESH_SECS = 3000
local MAX_SDP_BYTES = 65536
local MAX_BODY_BYTES = 131072
local CODE_ALPHABET = "0123456789ABCDEFGHJKMNPQRSTVWXYZ"

local rooms = {}
local sessions = {}
local joinCodes = {}
local visitors = {}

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
    "Public STUN fallback servers used for P2P hole punching when TURN is disabled."
)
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

local function buildIceServers(quota)
    if tunnel.Relay ~= nil then
        local username, password, urls = tunnel.Relay:IssueCredentials(3600, quota or 4)
        if username ~= "" then
            return {
                { urls = urls[1] },
                { urls = urls[2], username = username, credential = password, ttl = 3600 },
            }
        end
    end

    local servers = {}
    for _, url in ipairs(getConfig("external_stun_urls") or {}) do
        servers[#servers + 1] = { urls = url }
    end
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

local function lookupRoom(body)
    local roomId = body.RoomId or body.roomId
    if roomId ~= nil and rooms[roomId] ~= nil then
        return rooms[roomId], sanitizeLabel(body.code or body.JoinCode):upper()
    end
    local code = sanitizeLabel(body.code or body.JoinCode):upper()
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
    }
    rooms[roomId] = room
    joinCodes[code] = roomId
    publishPublicRoom(room)

    return 200, {
        RoomId = roomId,
        JoinCode = code,
        HostSecret = hostSecret,
        IceServers = buildIceServers(64),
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
            -- Give each peer its own TURN allocation quota; voice uses room credentials separately.
            offer.IceServers = buildIceServers()
            offers[#offers + 1] = offer
            session.Sent = true
        end
    end

    local reply = { Offers = offers }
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
