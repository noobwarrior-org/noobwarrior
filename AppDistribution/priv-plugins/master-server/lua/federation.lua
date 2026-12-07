-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Master Server
-- File: federation.lua
-- Description: A bunch of functions that handle federation between master servers
-- Started by: Hattozo
-- Started on: 6/25/2026
-- ////////////////////////////////////////////////////////////////////////////////
local fed = {}

local function db() return _G.MASTERSERVER_DB end

local function firstRow(result)
    return type(result) == "table" and result[1] or nil
end

local function asList(result)
    return type(result) == "table" and result or {}
end

local function blank(s)
    return s == nil or tostring(s):match("^%s*$") ~= nil
end

local function rstrip(url)
    return (tostring(url or ""):gsub("/+$", ""))
end

local function newClient(timeout, connectTimeout)
    local c = NetClient.new()
    c:SetTimeout(timeout or 8)
    c:SetConnectTimeout(connectTimeout or 2)
    return c
end

local function parseLoopbackPort(url)
    local scheme, host, port = tostring(url or ""):match("^(%w+)://([^:/]+):?(%d*)")
    if not host then return nil end
    host = host:lower()
    if host ~= "127.0.0.1" and host ~= "localhost" and host ~= "::1" then return nil end
    return tonumber(port) or (scheme == "https" and 443 or 80)
end

local function isSelfMaster(url)
    local port = parseLoopbackPort(url)
    if not port then return false end
    return port == (tonumber(reg.GetKeyValue("master.http_port")) or 80)
        or port == (tonumber(reg.GetKeyValue("master.https_port")) or 443)
end

local function isSameProcessUrl(url)
    local port = parseLoopbackPort(url)
    if not port then return false end
    return port == (tonumber(reg.GetKeyValue("master.http_port")) or 80)
        or port == (tonumber(reg.GetKeyValue("master.https_port")) or 443)
        or port == (tonumber(reg.GetKeyValue("emu.http_port")) or 8080)
        or port == (tonumber(reg.GetKeyValue("emu.https_port")) or 53640)
end

local function httpGet(url, timeout)
    if isSameProcessUrl(url) then return nil, "cannot request own process" end
    local res = newClient(timeout):Get(url)
    if not res or not res.Ok then return nil, (res and res.Error) or "request failed" end
    return res
end

local function httpPost(url, payload)
    if isSameProcessUrl(url) then return nil, "cannot request own process" end
    local res = newClient():Post(url, json.stringify(payload), "application/json")
    if not res or not res.Ok then return nil, (res and res.Error) or "request failed" end
    return res
end

local function httpGetAsync(url, timeout, onDone)
    if isSameProcessUrl(url) then
        onDone(nil, "cannot request own process")
        return
    end
    newClient(timeout or 5, 2):GetAsync(url, function(res)
        if not res or not res.Ok then
            onDone(nil, (res and res.Error) or "request failed")
        else
            onDone(res, nil)
        end
    end)
end

local function httpPostAsync(url, payload, timeout, onDone)
    if isSameProcessUrl(url) then
        onDone(nil, "cannot request own process")
        return
    end
    newClient(timeout or 5, 2):PostAsync(url, json.stringify(payload), "application/json", function(res)
        if not res or not res.Ok then
            onDone(nil, (res and res.Error) or "request failed")
        else
            onDone(res, nil)
        end
    end)
end

local peerBackoff = {} -- lower(domain) -> { fails = n, nextRetry = ts }

local function peerAvailable(domain)
    local b = peerBackoff[tostring(domain or ""):lower()]
    return b == nil or os.time() >= b.nextRetry
end

local function notePeerResult(domain, ok)
    local key = tostring(domain or ""):lower()
    if key == "" then return end
    if ok then
        peerBackoff[key] = nil
    else
        local fails = (peerBackoff[key] and peerBackoff[key].fails or 0) + 1
        local delay = math.min(300, 60 * (2 ^ math.min(fails - 1, 3)))
        peerBackoff[key] = { fails = fails, nextRetry = os.time() + delay }
    end
end

local function parseJson(body)
    if type(body) ~= "string" then return nil end
    local ok, v = pcall(json.parse, body)
    return (ok and type(v) == "table") and v or nil
end

function fed.ParseIdentity(identifier)
    identifier = tostring(identifier or "")
    local at = identifier:find("@[^@]*$")
    if not at then return nil end
    local username, domain = identifier:sub(1, at - 1), identifier:sub(at + 1)
    if username == "" or domain == "" then return nil end
    return username, domain
end

function fed.IsLocalDomain(domain)
    return tostring(domain):lower() == _G.MASTERSERVER_DOMAIN():lower()
end

function fed.SelfBaseUrl()
    local url = reg.GetKeyValue("master.public_url")
    if not blank(url) then return rstrip(url) end
    return "https://" .. _G.MASTERSERVER_DOMAIN()
end

function fed.AutoEnabled()
    local v = reg.GetKeyValue("master.federation.auto")
    return v ~= false and v ~= "false" and v ~= 0
end

-- Defederation: a block-list of banned domains kept as a list in master.federation.banned.

local function bannedSet()
    local list = reg.GetKeyValue("master.federation.banned")
    local set = {}
    if type(list) == "table" then
        for _, d in ipairs(list) do
            d = tostring(d):gsub("^%s*(.-)%s*$", "%1"):lower()
            if d ~= "" then set[d] = true end
        end
    end
    return set
end

local function writeBanned(set)
    local list = {}
    for d in pairs(set) do list[#list + 1] = d end
    reg.SetKeyValue("master.federation.banned", list)
end

function fed.IsBanned(domain)
    if blank(domain) then return false end
    return bannedSet()[tostring(domain):lower()] == true
end

function fed.BanPeer(domain)
    domain = tostring(domain or ""):gsub("^%s*(.-)%s*$", "%1"):lower()
    if domain == "" or fed.IsLocalDomain(domain) then return false end
    local set = bannedSet()
    set[domain] = true
    writeBanned(set)
    db():QueryTyped("UPDATE Peer SET Status = 'banned' WHERE Domain = ? COLLATE NOCASE;", domain)
    return true
end

function fed.UnbanPeer(domain)
    domain = tostring(domain or ""):gsub("^%s*(.-)%s*$", "%1"):lower()
    if domain == "" then return false end
    local set = bannedSet()
    set[domain] = nil
    writeBanned(set)
    peerBackoff[domain] = nil
    db():QueryTyped("UPDATE Peer SET Status = 'active' WHERE Domain = ? COLLATE NOCASE;", domain)
    return true
end

-- Peers

function fed.GetPeers()
    local rows = db():QueryTyped(
        "SELECT Id, Domain, BaseUrl, Name, FirstSeen, LastSeen, Status FROM Peer ORDER BY Domain ASC;")
    return asList(rows)
end

local function activePeers()
    local out = {}
    for _, peer in ipairs(fed.GetPeers()) do
        local domain = tostring(peer.Domain or "")
        if domain ~= "" and not fed.IsLocalDomain(domain)
            and tostring(peer.Status or ""):lower() ~= "banned"
            and not fed.IsBanned(domain)
            and not isSameProcessUrl(peer.BaseUrl)
            and peerAvailable(domain) then
            out[#out + 1] = peer
        end
    end
    return out
end

local function refreshPeerCache(cache, ttl, path, timeout, onPeerBody)
    if cache.inflight or os.time() - cache.time < ttl then
        return
    end
    local peers = activePeers()
    if #peers == 0 then
        cache.time = os.time()
        cache.list = {}
        return
    end
    cache.inflight = true
    local collected = {}
    local remaining = #peers
    for _, peer in ipairs(peers) do
        httpGetAsync(rstrip(peer.BaseUrl) .. path, timeout, function(res)
            notePeerResult(peer.Domain, res ~= nil)
            if res then
                onPeerBody(peer, res.Body, collected)
            end
            remaining = remaining - 1
            if remaining == 0 then
                cache.time = os.time()
                cache.list = collected
                cache.inflight = false
            end
        end)
    end
end

function fed.ResolveBaseUrl(domain)
    local row = firstRow(db():QueryTyped("SELECT BaseUrl FROM Peer WHERE Domain = ? COLLATE NOCASE;", domain))
    if row and row.BaseUrl then return rstrip(row.BaseUrl) end
    return "https://" .. tostring(domain)
end

-- Catalog federation: browse wearable items across masters. See the picker for how the origin is shown.

-- This master's OWN wearable items of a type: { {id, name, db} }. No pagination (the aggregator pages the
-- merged result); capped so one master can't flood the federated listing.
function fed.LocalCatalog(assetType, search)
    local out = {}
    local mgr = core.GetEmuDbManager()
    if mgr == nil then return out end
    assetType = tonumber(assetType) or 0
    search = tostring(search or "")
    local seen = {}
    local cap = 1000
    for _, dbh in ipairs(mgr:GetMountedDatabases()) do
        local rows
        if search ~= "" then
            local esc = search:gsub("([%%_\\])", "\\%1") -- escape LIKE wildcards
            rows = dbh:QueryTyped("SELECT Id, Name FROM Asset WHERE Type = ? AND Name LIKE ? ESCAPE '\\';",
                assetType, "%" .. esc .. "%")
        else
            rows = dbh:QueryTyped("SELECT Id, Name FROM Asset WHERE Type = ?;", assetType)
        end
        if type(rows) == "table" then
            local dbName = dbh:GetFileName()
            for _, r in ipairs(rows) do
                if not seen[r.Id] then
                    seen[r.Id] = true
                    out[#out + 1] = { id = r.Id, name = r.Name, db = dbName }
                    if #out >= cap then return out end
                end
            end
        end
    end
    return out
end

local peerCatalogCache, peerCatalogCount = {}, 0

function fed.PeerCatalog(assetType, search)
    assetType = tonumber(assetType) or 0
    search = tostring(search or "")
    local key = tostring(assetType) .. "|" .. search
    local entry = peerCatalogCache[key]
    if entry == nil then
        if peerCatalogCount >= 64 then
            peerCatalogCache, peerCatalogCount = {}, 0
        end
        entry = { time = 0, list = {}, inflight = false }
        peerCatalogCache[key] = entry
        peerCatalogCount = peerCatalogCount + 1
    end
    local path = "/fed/v1/catalog?type=" .. tostring(assetType) .. "&search=" .. _G.MASTERSERVER_URL_ENCODE(search)
    refreshPeerCache(entry, 30, path, 5, function(peer, bodyText, out)
        local body = parseJson(bodyText)
        if body and type(body.items) == "table" then
            for _, it in ipairs(body.items) do
                if it.id then
                    out[#out + 1] = { id = it.id, name = it.name, db = it.db, originDomain = peer.Domain }
                end
            end
        end
    end)
    return entry.list
end

-- Fetches an asset's thumbnail bytes from a federated peer's /fed/v1/thumbnail (for the catalog proxy).
-- Returns the raw image bytes, or nil.
function fed.PeerThumbnail(domain, id)
    domain = tostring(domain or "")
    if domain == "" or fed.IsLocalDomain(domain) or fed.IsBanned(domain) then return nil end
    local res = httpGet(fed.ResolveBaseUrl(domain) .. "/fed/v1/thumbnail?id=" .. tostring(tonumber(id) or 0), 5)
    if not res or (res.Status and res.Status >= 400) or blank(res.Body) then return nil end
    return res.Body
end

local function peerKnown(domain)
    return firstRow(db():QueryTyped("SELECT 1 FROM Peer WHERE Domain = ? COLLATE NOCASE;", domain)) ~= nil
end

function fed.AddPeer(baseUrl)
    baseUrl = rstrip(baseUrl)
    if baseUrl == "" then
        return nil, "empty url"
    end
    if isSameProcessUrl(baseUrl) then
        return nil, "that peer is this server"
    end

    local res, err = httpGet(baseUrl .. "/fed/v1/info")
    if not res then
        return nil, "could not reach peer: " .. tostring(err)
    end
    local info = parseJson(res.Body)
    if not info or not info.Domain then
        return nil, "peer did not return valid federation info"
    end

    local domain = tostring(info.Domain)
    if fed.IsLocalDomain(domain) then
        return nil, "that peer is this server"
    end
    local name = tostring(info.Name or domain)
    -- Pin the peer's Ed25519 key. A manual (re-)add trusts whatever key it currently presents, so this
    -- is also how an operator rotates a peer's key after it regenerates one.
    local pubKey = tostring(info.PublicKey or "")

    if peerKnown(domain) then
        db():QueryTyped(
            "UPDATE Peer SET BaseUrl = ?, Name = ?, PublicKey = ?, LastSeen = unixepoch(), Status = 'active' WHERE Domain = ? COLLATE NOCASE;",
            baseUrl, name, pubKey, domain)
    else
        db():QueryTyped("INSERT INTO Peer (Domain, BaseUrl, Name, PublicKey) VALUES (?, ?, ?, ?);",
            domain, baseUrl, name, pubKey)
    end
    peerBackoff[domain:lower()] = nil
    return { Domain = domain, BaseUrl = baseUrl, Name = name }
end

function fed.AutoAddPeer(domain, baseUrl)
    if domain == nil or fed.IsLocalDomain(domain) or fed.IsBanned(domain) or peerKnown(domain) then
        return
    end
    baseUrl = blank(baseUrl) and ("https://" .. domain) or rstrip(baseUrl)
    if isSameProcessUrl(baseUrl) then
        return
    end
    db():QueryTyped("INSERT INTO Peer (Domain, BaseUrl, Name) VALUES (?, ?, ?);", domain, baseUrl, domain)
end

-- A sender waits on its own request, so it can't answer us fetching its key. It offers the key with the action
-- instead, which we take only on first contact: the address we'd fetch the key from would come from the same
-- sender then, so it's no weaker. A peer we already knew of keeps the usual fetch.
function fed.AutoAccept(fromIdentity, baseUrl, offeredKey)
    if not fed.AutoEnabled() then
        return
    end
    local _, domain = fed.ParseIdentity(fromIdentity)
    local firstContact = domain ~= nil and not peerKnown(domain)
    fed.AutoAddPeer(domain, baseUrl)
    if firstContact and not blank(offeredKey) and tostring(offeredKey):match("^%x+$") and not fed.IsBanned(domain) then
        db():QueryTyped(
            "UPDATE Peer SET PublicKey = ? WHERE Domain = ? COLLATE NOCASE AND (PublicKey IS NULL OR PublicKey = '');",
            tostring(offeredKey):lower(), domain)
    end
end

local gossipCache = { time = 0, list = {}, inflight = false }

function fed.GossipPeers()
    if not fed.AutoEnabled() then
        return
    end
    refreshPeerCache(gossipCache, 60, "/fed/v1/peers", 5, function(_, bodyText)
        local data = parseJson(bodyText)
        if data and type(data.Peers) == "table" then
            for _, p in ipairs(data.Peers) do
                fed.AutoAddPeer(p.Domain, p.BaseUrl)
            end
        end
    end)
end

-- Origin-callback verification

local function deliver(peerDomain, path, payload)
    payload.OriginBaseUrl = fed.SelfBaseUrl()
    payload.PublicKey = _G.MASTERSERVER_PUBKEY
    local res, err = httpPost(fed.ResolveBaseUrl(peerDomain) .. path, payload)
    if not res then return false, "could not deliver to " .. peerDomain .. ": " .. tostring(err) end
    if res.Status and res.Status >= 400 then
        local body = parseJson(res.Body)
        return false, (body and body.Error) or ("remote rejected (HTTP " .. tostring(res.Status) .. ")")
    end
    return true
end

local function recordOutbound(actionId, fromUserId, fromUsername, toIdentity, body)
    return db():QueryTyped(
        "INSERT INTO OutboundMessage (ActionId, FromUserId, FromUsername, ToIdentity, Body, BodyHash) VALUES (?, ?, ?, ?, ?, ?);",
        actionId, fromUserId, fromUsername, toIdentity, body, hash.Sha256(body)) ~= false
end

function fed.LookupOutbound(actionId)
    return firstRow(db():QueryTyped(
        "SELECT FromUsername, ToIdentity, BodyHash, CreatedTimestamp FROM OutboundMessage WHERE ActionId = ?;", actionId))
end

-- A peer's pinned Ed25519 public key (hex), or nil. On first contact we fetch it from the peer's
-- /fed/v1/info and pin it (trust-on-first-use); an already-pinned key is never silently replaced
-- (re-add the peer to rotate it), so a later MITM can't swap a peer's key out from under us.
function fed.PeerPublicKey(domain)
    local row = firstRow(db():QueryTyped("SELECT PublicKey FROM Peer WHERE Domain = ? COLLATE NOCASE;", domain))
    if row and not blank(row.PublicKey) then return row.PublicKey end

    -- First-contact key fetch. Runs inline on the single-threaded request loop and stalls it while it
    -- waits, so use a short timeout: an unreachable/unknown peer must fail fast (well under the caller's
    -- verify timeout) instead of hanging every request behind it.
    local res = httpGet(fed.ResolveBaseUrl(domain) .. "/fed/v1/info", 3)
    local info = res and parseJson(res.Body)
    if not info or blank(info.PublicKey) then return nil end
    if peerKnown(domain) then
        db():QueryTyped(
            "UPDATE Peer SET PublicKey = ? WHERE Domain = ? COLLATE NOCASE AND (PublicKey IS NULL OR PublicKey = '');",
            info.PublicKey, domain)
    else
        db():QueryTyped("INSERT INTO Peer (Domain, BaseUrl, Name, PublicKey) VALUES (?, ?, ?, ?);",
            domain, fed.ResolveBaseUrl(domain), domain, info.PublicKey)
    end
    return info.PublicKey
end

-- Every federated action is signed over these fixed, newline-joined fields. Binding the actionId, the
-- signer's identity and the recipient domain into the signature stops replay against a different target.
function fed.SigningEnvelope(actionId, fromIdentity, targetDomain, body)
    return table.concat({ "nwfed1", tostring(actionId), tostring(fromIdentity):lower(),
                          tostring(targetDomain):lower(), tostring(body) }, "\n")
end

-- Sign an outbound action with this master's private key. targetDomain is the RECIPIENT's domain.
function fed.SignAction(actionId, fromIdentity, targetDomain, body)
    if blank(_G.MASTERSERVER_PRIVKEY) then return "" end
    return crypto.Sign(_G.MASTERSERVER_PRIVKEY, fed.SigningEnvelope(actionId, fromIdentity, targetDomain, body))
end

-- Verify a signed federated action against the signer domain's pinned key. No callback to the origin:
-- the signature is self-contained, so the issuer needn't be reachable. expectedTarget defaults to this
-- server (the action must have been signed FOR us). A master can only vouch for its own users, because
-- a foreign identity resolves to a different domain's key that this signature won't verify against.
function fed.VerifyRemoteActionFor(fromIdentity, actionId, body, expectedTarget, signature)
    local _, domain = fed.ParseIdentity(fromIdentity)
    if not domain then return false, "malformed sender identity" end
    if fed.IsBanned(domain) then return false, "origin is defederated" end
    if blank(signature) then return false, "missing signature" end

    local pub = fed.PeerPublicKey(domain)
    if blank(pub) then return false, "no public key for " .. domain end

    local target = tostring(expectedTarget or _G.MASTERSERVER_DOMAIN()):lower()
    if not crypto.Verify(pub, fed.SigningEnvelope(actionId, fromIdentity, target, body), tostring(signature)) then
        return false, "bad signature"
    end
    return true
end

function fed.VerifyRemoteAction(fromIdentity, actionId, body, signature)
    return fed.VerifyRemoteActionFor(fromIdentity, actionId, body, _G.MASTERSERVER_DOMAIN(), signature)
end

-- Federated join vouchers. A player's home master mints a one-time voucher bound to the slave's
-- master (target), which then verifies it via origin-callback before admitting the player.

function fed.JoinCanonical(identity, targetDomain, nonce)
    return table.concat({ "join", tostring(identity), tostring(targetDomain):lower(), tostring(nonce) }, "\n")
end

-- Runs on the player's HOME master. user is the authenticated local user row {Id, Name}; targetUrl is
-- the slave's master URL. Returns { actionId, identity, body } or nil, err.
function fed.MintJoinVoucher(user, targetUrl)
    if not user or blank(user.Name) then return nil, "not signed in" end
    if blank(targetUrl) then return nil, "missing target master url" end

    local targetDomain
    if isSelfMaster(targetUrl) then
        targetDomain = _G.MASTERSERVER_DOMAIN():lower()
    else
        local res, err = httpGet(rstrip(targetUrl) .. "/fed/v1/info")
        if not res then return nil, "could not reach target master: " .. tostring(err) end
        local info = parseJson(res.Body)
        if not info or blank(info.Domain) then return nil, "target is not a master server" end
        targetDomain = tostring(info.Domain):lower()
    end
    if fed.IsBanned(targetDomain) then return nil, "you have defederated that server" end

    local identity = _G.MASTERSERVER_FULL_IDENTITY(user.Name)
    local nonce = hash.GenerateToken()
    local body = fed.JoinCanonical(identity, targetDomain, nonce)
    local actionId = hash.GenerateToken()
    if not recordOutbound(actionId, user.Id, user.Name, targetDomain, body) then
        return nil, "failed to record voucher"
    end
    local signature = fed.SignAction(actionId, identity, targetDomain, body)
    if blank(signature) then return nil, "failed to sign voucher" end
    return { actionId = actionId, identity = identity, body = body, signature = signature }
end

-- Runs on the slave's master. Confirms a voucher and returns the join identity, or nil, err.
-- allowForeign gates identities from OTHER masters; our own users are always allowed.
function fed.VerifyFederatedJoin(identity, actionId, body, allowForeign, signature)
    local username, domain = fed.ParseIdentity(identity)
    if not username then return nil, "malformed identity" end
    if blank(actionId) then return nil, "missing action id" end
    if fed.IsBanned(domain) then return nil, "that master server is defederated" end
    if not fed.IsLocalDomain(domain) and allowForeign == false then
        return nil, "this server only accepts logins from its own master server"
    end
    if fed.ActionSeen(actionId) then return nil, "voucher already used" end
    body = tostring(body or "")

    if fed.IsLocalDomain(domain) then
        -- Our own user: verify the voucher we recorded without an HTTP round-trip to ourselves.
        local out = fed.LookupOutbound(actionId)
        if not out then return nil, "unknown voucher" end
        if tostring(out.ToIdentity):lower() ~= _G.MASTERSERVER_DOMAIN():lower() then return nil, "voucher not for this server" end
        if _G.MASTERSERVER_FULL_IDENTITY(out.FromUsername):lower() ~= identity:lower() then return nil, "actor mismatch" end
        if tostring(out.BodyHash or "") ~= hash.Sha256(body) then return nil, "body hash mismatch" end
    else
        if not peerKnown(domain) and not fed.AutoEnabled() then return nil, "that master server is not federated" end
        local ok, err = fed.VerifyRemoteActionFor(identity, actionId, body, _G.MASTERSERVER_DOMAIN(), signature)
        if not ok then return nil, err end
    end

    fed.MarkActionSeen(actionId, "join")
    -- Where the slave can fetch this user's avatar (their home master serves it over /fed/v1/avatar).
    -- isLocal tells the slave this user's home master is US, so it can prefer the URL it already reached
    -- us at (emu.auth.master) over our self-reported SelfBaseUrl, which may be unset/misconfigured.
    local isLocal = fed.IsLocalDomain(domain)
    local homeBaseUrl = isLocal and fed.SelfBaseUrl() or fed.ResolveBaseUrl(domain)
    return {
        id = _G.MASTERSERVER_ONLINE_USER_ID(identity),
        name = identity,
        displayName = username,
        homeBaseUrl = homeBaseUrl,
        isLocal = isLocal,
    }
end

-- Serves a local user's avatar-fetch JSON by handle (for a federated slave). nil if not our user.
function fed.LocalAvatarJson(handle)
    local username, domain = fed.ParseIdentity(handle)
    if not username then username = tostring(handle or "") end
    if domain and not fed.IsLocalDomain(domain) then return nil end
    local m = core.GetMasterDatabase()
    local row = m and firstRow(m:QueryTyped("SELECT Id FROM User WHERE Name = ? COLLATE NOCASE;", username))
    if not row then return nil end
    return core.BuildAvatarFetchJson(row.Id)
end

function fed.ActionSeen(actionId)
    return firstRow(db():QueryTyped("SELECT 1 FROM ReceivedAction WHERE ActionId = ? LIMIT 1;", actionId)) ~= nil
end

function fed.MarkActionSeen(actionId, kind)
    db():QueryTyped("INSERT OR IGNORE INTO ReceivedAction (ActionId, Kind) VALUES (?, ?);", actionId, kind or "")
end

-- Identity

function fed.LocalUserProfile(username)
    local m = core.GetMasterDatabase()
    if m == nil then return nil, "no master database" end
    local row = firstRow(m:QueryTyped("SELECT Id, Name, DisplayName FROM User WHERE Name = ? COLLATE NOCASE;", username))
    if not row then return nil, "user not found" end
    local fullId = _G.MASTERSERVER_FULL_IDENTITY(row.Name)
    return {
        Identity    = fullId,
        UserId      = _G.MASTERSERVER_ONLINE_USER_ID(fullId),
        Name        = row.Name,
        DisplayName = row.DisplayName or row.Name,
        Domain      = _G.MASTERSERVER_DOMAIN(),
    }
end

function fed.ResolveUser(identifier)
    local username, domain = fed.ParseIdentity(identifier)
    if not username then username, domain = tostring(identifier), _G.MASTERSERVER_DOMAIN() end
    if fed.IsLocalDomain(domain) then return fed.LocalUserProfile(username) end

    local res, err = httpGet(fed.ResolveBaseUrl(domain) .. "/fed/v1/users/" .. _G.MASTERSERVER_URL_ENCODE(username))
    if not res then return nil, err end
    if res.Status and res.Status >= 400 then return nil, "remote user not found" end
    local profile = parseJson(res.Body)
    if not profile then return nil, "invalid profile response" end
    return profile
end

local function localUserRow(username)
    local m = core.GetMasterDatabase()
    return m and firstRow(m:QueryTyped("SELECT Id, Name FROM User WHERE Name = ? COLLATE NOCASE;", username))
end

-- Direct messages

function fed.SendMessage(fromUserId, fromUsername, toIdentity, body)
    local toUser, toDomain = fed.ParseIdentity(toIdentity)
    if not toUser then toUser, toDomain = tostring(toIdentity), _G.MASTERSERVER_DOMAIN() end
    if blank(body) then return false, "message body is empty" end
    body = tostring(body)
    local fromIdentity = _G.MASTERSERVER_FULL_IDENTITY(fromUsername)

    if fed.IsLocalDomain(toDomain) then
        local recipient = localUserRow(toUser)
        if not recipient then return false, "no such user on this server" end
        db():QueryTyped(
            "INSERT INTO Message (FromIdentity, ToUserId, ToUsername, Body, Verified) VALUES (?, ?, ?, ?, 1);",
            fromIdentity, recipient.Id, recipient.Name, body)
        return true
    end

    local actionId = hash.GenerateToken()
    if not recordOutbound(actionId, fromUserId, fromUsername, _G.MASTERSERVER_FULL_IDENTITY(toUser, toDomain), body) then
        return false, "failed to record outbound message"
    end
    local signature = fed.SignAction(actionId, fromIdentity, toDomain, body)
    return deliver(toDomain, "/fed/v1/inbox",
        { From = fromIdentity, To = toUser, Body = body, ActionId = actionId, Signature = signature })
end

function fed.ReceiveMessage(from, toUsername, body, actionId, signature)
    if not fed.ParseIdentity(from) then return false, "malformed sender identity" end
    if blank(actionId) then return false, "missing action id" end
    if blank(toUsername) then return false, "missing recipient" end
    body = tostring(body or "")

    local recipient = localUserRow(toUsername)
    if not recipient then return false, "no such user on this server" end
    if firstRow(db():QueryTyped("SELECT 1 FROM Message WHERE ActionId = ? LIMIT 1;", actionId)) then
        return false, "duplicate message"
    end

    local ok, err = fed.VerifyRemoteAction(from, actionId, body, signature)
    if not ok then return false, err end

    db():QueryTyped(
        "INSERT INTO Message (FromIdentity, ToUserId, ToUsername, Body, ActionId, Verified) VALUES (?, ?, ?, ?, ?, 1);",
        from, recipient.Id, recipient.Name, body, actionId)
    return true
end

-- Friends on other masters. The signed body names the action, the recipient and the sender's display
-- name, so none of them can be swapped. The reply says what the friendship became for the sender.

local function friendCanonical(kind, toUsername, displayName)
    return table.concat({ "friend", tostring(kind), tostring(toUsername):lower(), tostring(displayName or "") }, "\n")
end

function fed.SendFriendAction(fromUserId, toIdentity, kind)
    local toUser, toDomain = fed.ParseIdentity(toIdentity)
    if not toUser then return nil, "malformed identity" end
    local m = core.GetMasterDatabase()
    local sender = m and firstRow(m:QueryTyped("SELECT Name, DisplayName FROM User WHERE Id = ?;", fromUserId))
    if not sender then return nil, "no such sender" end
    local fromIdentity = _G.MASTERSERVER_FULL_IDENTITY(sender.Name)
    local displayName = tostring(sender.DisplayName or sender.Name)
    local actionId = hash.GenerateToken()
    local body = friendCanonical(kind, toUser, displayName)
    local res, err = httpPost(fed.ResolveBaseUrl(toDomain) .. "/fed/v1/friends", {
        From = fromIdentity, To = toUser, Kind = kind, DisplayName = displayName,
        ActionId = actionId, Signature = fed.SignAction(actionId, fromIdentity, toDomain, body),
        OriginBaseUrl = fed.SelfBaseUrl(),
        PublicKey = _G.MASTERSERVER_PUBKEY,
    })
    if not res then return nil, err end
    local reply = parseJson(res.Body)
    if res.Status and res.Status >= 400 then
        return nil, (reply and reply.Error) or ("remote rejected (HTTP " .. tostring(res.Status) .. ")")
    end
    return reply and reply.State or "outgoing"
end

function fed.ReceiveFriendAction(from, toUsername, kind, displayName, actionId, signature)
    if not fed.ParseIdentity(from) then return nil, "malformed sender identity" end
    if blank(actionId) or blank(toUsername) then return nil, "missing action id or recipient" end
    if fed.ActionSeen(actionId) then return nil, "duplicate action" end
    local ok, err = fed.VerifyRemoteAction(from, actionId, friendCanonical(kind, toUsername, displayName), signature)
    if not ok then return nil, err end
    fed.MarkActionSeen(actionId, "friend")
    return _G.MASTERSERVER_FRIENDS.ApplyRemote(from, toUsername, kind, tostring(displayName or ""):sub(1, 100))
end

-- Presence of friends on other masters. Their heartbeats go to their home master, so we ask it, signed
-- as the viewer. It answers only for its accounts that are friends with the viewer. Answers keep 30 seconds.

local function presenceCanonical(handles)
    local lowered = {}
    for i, h in ipairs(handles) do lowered[i] = tostring(h):lower() end
    return "presence\n" .. table.concat(lowered, "\n")
end

local remotePresence = {} -- "viewer|domain" -> { Time, ByName }

-- Presence by lowercased name@domain, for the remote identities given.
function fed.RemotePresence(viewerUserId, identities)
    local m = core.GetMasterDatabase()
    local viewer = m and firstRow(m:QueryTyped("SELECT Name FROM User WHERE Id = ?;", viewerUserId))
    if not viewer then return {} end
    local viewerIdentity = _G.MASTERSERVER_FULL_IDENTITY(viewer.Name)

    local byDomain = {}
    for _, identity in ipairs(identities) do
        local name, domain = fed.ParseIdentity(identity)
        if name and domain and not fed.IsLocalDomain(domain) and not fed.IsBanned(domain) then
            domain = domain:lower()
            byDomain[domain] = byDomain[domain] or {}
            table.insert(byDomain[domain], name)
        end
    end

    local out = {}
    for domain, names in pairs(byDomain) do
        local key = viewerIdentity:lower() .. "|" .. domain
        local cached = remotePresence[key]
        if not cached then
            cached = { Time = 0, ByName = {}, Inflight = false }
            remotePresence[key] = cached
        end
        if not cached.Inflight and os.time() - cached.Time > 30 and peerAvailable(domain) then
            cached.Inflight = true
            local actionId = hash.GenerateToken()
            httpPostAsync(fed.ResolveBaseUrl(domain) .. "/fed/v1/presence", {
                Viewer = viewerIdentity, Handles = names, ActionId = actionId,
                Signature = fed.SignAction(actionId, viewerIdentity, domain, presenceCanonical(names)),
                PublicKey = _G.MASTERSERVER_PUBKEY, OriginBaseUrl = fed.SelfBaseUrl(),
            }, 3, function(res)
                notePeerResult(domain, res ~= nil)
                local reply = res and parseJson(res.Body)
                cached.Time = os.time()
                cached.ByName = (reply and type(reply.Presence) == "table") and reply.Presence or {}
                cached.Inflight = false
            end)
        end
        for name, now in pairs(cached.ByName) do
            out[tostring(name):lower() .. "@" .. domain] = now
        end
    end
    return out
end

function fed.AnswerPresence(viewer, handles, actionId, signature)
    if not fed.ParseIdentity(viewer) then return nil, "malformed viewer identity" end
    if type(handles) ~= "table" or #handles > 200 or blank(actionId) then return nil, "bad request" end
    local ok, err = fed.VerifyRemoteAction(viewer, actionId, presenceCanonical(handles), signature)
    if not ok then return nil, err end

    local m = core.GetMasterDatabase()
    local out = {}
    for _, handle in ipairs(handles) do
        local row = m and firstRow(m:QueryTyped("SELECT Id, Name FROM User WHERE Name = ? COLLATE NOCASE;", tostring(handle)))
        if row and firstRow(db():QueryTyped(
            "SELECT 1 FROM RemoteFriendship WHERE UserId = ? AND Identity = ? COLLATE NOCASE AND State = 'friends';",
            row.Id, viewer)) then
            out[tostring(row.Name):lower()] = _G.MASTERSERVER_FRIENDS.PresenceOf(row.Id, _G.MASTERSERVER_FULL_IDENTITY(row.Name))
        end
    end
    return out
end

-- Server list aggregation

local peerServersCache = { time = 0, list = {}, inflight = false }

function fed.AggregatePeerServers()
    refreshPeerCache(peerServersCache, 15, "/fed/v1/servers", 5, function(peer, bodyText, list)
        for _, s in ipairs(asList(parseJson(bodyText))) do
            s.PeerDomain, s.PeerBaseUrl = peer.Domain, peer.BaseUrl
            list[#list + 1] = s
        end
    end)
    return peerServersCache.list
end

-- Game directory

function fed.LocalGames()
    _G.MASTERSERVER_SWEEP_EMU_GAMES()
    local list = {}
    for _, node in pairs(_G.EMU_GAMES) do
        local emuName = (not blank(node.Name)) and node.Name or (tostring(node.Ip) .. ":" .. tostring(node.Port))
        for _, g in ipairs(node.Games) do
            list[#list + 1] = {
                EmulatorIp   = node.Ip,
                EmulatorPort = node.Port,
                EmulatorName = emuName,
                HostIdentity = node.HostIdentity,
                HostName     = node.HostName,
                UniverseId   = g.UniverseId,
                RootPlaceId  = g.RootPlaceId,
                Name         = g.Name,
                CreatorName  = g.CreatorName,
                CreatorType  = g.CreatorType,
                Updated      = g.Updated,
                IconHash     = g.IconHash,
                Players      = g.Players or 0,
                LastSeen     = node.LastSeen,
            }
        end
    end
    table.sort(list, function(a, b) return (a.Updated or 0) > (b.Updated or 0) end)
    return list
end

local peerGamesCache = { time = 0, list = {}, inflight = false }

function fed.AggregatePeerGames()
    refreshPeerCache(peerGamesCache, 30, "/fed/v1/games", 5, function(peer, bodyText, list)
        for _, g in ipairs(asList(parseJson(bodyText))) do
            g.PeerDomain = peer.Domain
            list[#list + 1] = g
        end
    end)
    return peerGamesCache.list
end

local peerIconCache, peerIconCount = {}, 0

-- A game icon from this master's directory, or from the peer whose directory lists it.
function fed.GameIcon(iconHash, domain)
    iconHash = tostring(iconHash or ""):lower()
    if _G.EMU_GAME_ICONS[iconHash] then return _G.EMU_GAME_ICONS[iconHash] end
    if peerIconCache[iconHash] then return peerIconCache[iconHash] end
    domain = tostring(domain or "")
    if blank(domain) or fed.IsLocalDomain(domain) or fed.IsBanned(domain) then return nil end

    local listed = false
    for _, g in ipairs(fed.AggregatePeerGames()) do
        if g.PeerDomain == domain and g.IconHash == iconHash then listed = true break end
    end
    if not listed then return nil end

    local res = httpGet(fed.ResolveBaseUrl(domain) .. "/fed/v1/game-icon?hash=" .. iconHash, 5)
    if not res or (res.Status and res.Status >= 400) or blank(res.Body) then return nil end
    if hash.Sha256(res.Body) ~= iconHash then return nil end
    if peerIconCount >= 256 then peerIconCache, peerIconCount = {}, 0 end
    peerIconCache[iconHash] = res.Body
    peerIconCount = peerIconCount + 1
    return res.Body
end

-- Forums

function fed.ForumCanonical(action)
    if action.Type == "thread" then
        return table.concat({ "thread", action.ForumId, action.Subject or "", action.Content or "" }, "\n")
    end
    return table.concat({ "reply", action.ThreadId, action.Content or "" }, "\n")
end

local function validateForumTarget(m, action)
    if blank(action.Content) then return false, "content is empty" end
    if action.Type == "thread" then
        if not firstRow(m:QueryTyped("SELECT 1 FROM Forum WHERE Id = ?;", action.ForumId)) then return false, "no such forum" end
        if blank(action.Subject) then return false, "subject is empty" end
    elseif action.Type == "reply" then
        if not firstRow(m:QueryTyped("SELECT 1 FROM ForumThread WHERE Id = ?;", action.ThreadId)) then return false, "no such thread" end
    else
        return false, "unknown post type"
    end
    return true
end

local function insertForumPost(m, action, posterId)
    local threadId = action.ThreadId
    if action.Type == "thread" then
        m:QueryTyped("INSERT INTO ForumThread (Subject, Created, Poster, ForumId) VALUES (?, unixepoch(), ?, ?);",
            action.Subject, posterId, action.ForumId)
        threadId = firstRow(m:Query("SELECT last_insert_rowid() AS Id;")).Id
    end
    m:QueryTyped("INSERT INTO ForumPost (ThreadId, Created, Poster, Content) VALUES (?, unixepoch(), ?, ?);",
        threadId, posterId, action.Content)
    m:MarkDirty()
    return threadId
end

local function findOrCreateFederatedAuthor(m, identity)
    local existing = firstRow(m:QueryTyped("SELECT Id FROM User WHERE Name = ? COLLATE NOCASE;", identity))
    if existing then return existing.Id end
    m:QueryTyped("INSERT INTO User (Name, DisplayName, JoinDate) VALUES (?, ?, unixepoch());", identity, identity)
    local row = firstRow(m:Query("SELECT last_insert_rowid() AS Id;"))
    return row and row.Id
end

-- This server's public forum tree, or one thread's posts when threadId is given.
function fed.LocalForumTree(threadId)
    local m = core.GetMasterDatabase()
    if m == nil then return nil end

    if threadId then
        local thread = firstRow(m:QueryTyped("SELECT Id, Subject, ForumId FROM ForumThread WHERE Id = ?;", threadId))
        if not thread then return { Thread = nil, Posts = {} } end
        local posts = m:QueryTyped([[
            SELECT p.Id AS Id, p.Created AS Created, p.Content AS Content, u.Id AS PosterId,
                   COALESCE(u.DisplayName, u.Name) AS PosterName, u.Name AS PosterUserName
            FROM ForumPost p JOIN User u ON p.Poster = u.Id
            WHERE p.ThreadId = ? ORDER BY p.Created ASC, p.Id ASC;]], threadId)
        return { Thread = thread, Posts = asList(posts) }
    end

    local tree = {}
    for _, cat in ipairs(asList(m:Query("SELECT Id, Name FROM ForumCategory ORDER BY SortOrder DESC;"))) do
        local forums = {}
        for _, forum in ipairs(asList(m:QueryTyped(
            "SELECT Id, Name, Description FROM Forum WHERE CategoryId = ? ORDER BY SortOrder DESC;", cat.Id))) do
            forum.Threads = asList(m:QueryTyped([[
                SELECT t.Id AS Id, t.Subject AS Subject,
                       COALESCE(u.DisplayName, u.Name) AS PosterName, u.Name AS PosterUserName,
                       (SELECT COUNT(*) FROM ForumPost p WHERE p.ThreadId = t.Id) AS PostCount
                FROM ForumThread t JOIN User u ON t.Poster = u.Id
                WHERE t.ForumId = ? ORDER BY t.Created DESC LIMIT 25;]], forum.Id))
            -- Per-forum summary for the index table (thread/post counts + last post).
            local stats = firstRow(m:QueryTyped([[
                SELECT (SELECT COUNT(*) FROM ForumThread WHERE ForumId = ?) AS ThreadCount,
                       (SELECT COUNT(*) FROM ForumPost p JOIN ForumThread t ON p.ThreadId = t.Id
                        WHERE t.ForumId = ?) AS PostCount;]], forum.Id, forum.Id))
            forum.ThreadCount = stats and tonumber(stats.ThreadCount) or 0
            forum.PostCount   = stats and tonumber(stats.PostCount) or 0
            local last = firstRow(m:QueryTyped([[
                SELECT p.Created AS Created,
                       COALESCE(u.DisplayName, u.Name) AS PosterName, u.Name AS PosterUserName
                FROM ForumPost p JOIN ForumThread t ON p.ThreadId = t.Id JOIN User u ON p.Poster = u.Id
                WHERE t.ForumId = ? ORDER BY p.Created DESC, p.Id DESC LIMIT 1;]], forum.Id))
            if last then
                forum.LastPost = { Created = last.Created, PosterName = last.PosterName,
                                   PosterUserName = last.PosterUserName }
            end
            forums[#forums + 1] = forum
        end
        tree[#tree + 1] = { Name = cat.Name, Forums = forums }
    end
    return { Categories = tree }
end

function fed.SendForumPost(fromUserId, fromUsername, peerDomain, action)
    if peerDomain == nil or fed.IsLocalDomain(peerDomain) then
        return false, "that is your own server"
    end
    if blank(action.Content) then
        return false, "content is empty"
    end

    local actionId = hash.GenerateToken()
    local canonical = fed.ForumCanonical(action)
    if not recordOutbound(actionId, fromUserId, fromUsername, "forum:" .. peerDomain, canonical) then
        return false, "failed to record outbound post"
    end

    local fromIdentity = _G.MASTERSERVER_FULL_IDENTITY(fromUsername)
    local payload = { From = fromIdentity, Type = action.Type, Content = action.Content, ActionId = actionId,
                      Signature = fed.SignAction(actionId, fromIdentity, peerDomain, canonical) }
    if action.Type == "thread" then
        payload.ForumId, payload.Subject = action.ForumId, action.Subject
    else
        payload.ThreadId = action.ThreadId
    end
    return deliver(peerDomain, "/fed/v1/forum-post", payload)
end

function fed.ReceiveForumPost(from, action, actionId, signature)
    if not fed.ParseIdentity(from) then
        return false, "malformed sender identity"
    end
    if blank(actionId) then
        return false, "missing action id"
    end
    if fed.ActionSeen(actionId) then
        return false, "duplicate post"
    end

    local m = core.GetMasterDatabase()
    if m == nil then
        return false, "no master database"
    end

    local ok, err = validateForumTarget(m, action)
    if not ok then
        return false, err
    end
    ok, err = fed.VerifyRemoteAction(from, actionId, fed.ForumCanonical(action), signature)
    if not ok then
        return false, err
    end

    local authorId = findOrCreateFederatedAuthor(m, from)
    if not authorId then
        return false, "could not record author"
    end
    insertForumPost(m, action, authorId)
    fed.MarkActionSeen(actionId, "forum")
    return true
end

-- Posts to one of this server's own forums (a normal EmuDb write). Returns ok, threadId.
function fed.PostLocalForum(userId, action)
    local m = core.GetMasterDatabase()
    if m == nil then return false, "no master database" end
    local ok, err = validateForumTarget(m, action)
    if not ok then return false, err end
    return true, insertForumPost(m, action, userId)
end

local peerForumsCache = { time = 0, list = {}, inflight = false }

function fed.AggregatePeerForums()
    refreshPeerCache(peerForumsCache, 30, "/fed/v1/forums", 5, function(peer, bodyText, list)
        local tree = parseJson(bodyText)
        if tree and tree.Categories then list[#list + 1] = { Peer = peer, Tree = tree } end
    end)
    return peerForumsCache.list
end

function fed.FetchPeerThread(peerDomain, threadId)
    local res = httpGet(fed.ResolveBaseUrl(peerDomain) .. "/fed/v1/forums?thread=" .. tostring(tonumber(threadId) or 0))
    return res and parseJson(res.Body)
end

-- "My Feed" statuses
function fed.PostStatus(identity, body)
    if blank(body) then return false, "status is empty" end
    db():QueryTyped("INSERT INTO Status (AuthorIdentity, Body) VALUES (?, ?);", identity, tostring(body))
    local row = firstRow(db():Query("SELECT last_insert_rowid() AS Id;"))
    return true, row and row.Id
end

function fed.LocalStatuses(limit)
    local rows = db():QueryTyped([[
        SELECT s.Id AS Id, s.AuthorIdentity AS AuthorIdentity, s.Body AS Body, s.Created AS Created,
               (SELECT COUNT(*) FROM Status r WHERE r.ParentId = s.Id) AS ReplyCount
        FROM Status s WHERE s.ParentId IS NULL ORDER BY s.Created DESC LIMIT ?;]], tonumber(limit) or 50)
    return asList(rows)
end

function fed.LocalStatusThread(statusId)
    local status = firstRow(db():QueryTyped(
        "SELECT Id, AuthorIdentity, Body, Created FROM Status WHERE Id = ? AND ParentId IS NULL;", statusId))
    if not status then return nil end
    local replies = db():QueryTyped(
        "SELECT Id, AuthorIdentity, Body, Created FROM Status WHERE ParentId = ? ORDER BY Created ASC;", statusId)
    return { Status = status, Replies = asList(replies) }
end

function fed.StatusesByAuthor(identity, limit)
    local rows = db():QueryTyped(
        "SELECT Id, Body, Created, ParentId FROM Status WHERE AuthorIdentity = ? ORDER BY Created DESC LIMIT ?;",
        identity, tonumber(limit) or 20)
    return asList(rows)
end

local function feedItem(origin, s)
    return { Origin = origin, StatusId = s.Id, AuthorIdentity = s.AuthorIdentity,
             Body = s.Body, Created = s.Created, ReplyCount = s.ReplyCount }
end

-- Local statuses
local feedPeerCache = { time = 0, list = {}, inflight = false }

function fed.AggregateFeed(limit)
    limit = tonumber(limit) or 50
    local list = {}
    for _, s in ipairs(fed.LocalStatuses(limit)) do list[#list + 1] = feedItem("local", s) end

    fed.GossipPeers()
    refreshPeerCache(feedPeerCache, 15, "/fed/v1/statuses", 5, function(peer, bodyText, peerList)
        local data = parseJson(bodyText)
        if data and type(data.Statuses) == "table" then
            for _, s in ipairs(data.Statuses) do peerList[#peerList + 1] = feedItem(peer.Domain, s) end
        end
    end)
    for _, s in ipairs(feedPeerCache.list) do list[#list + 1] = s end

    table.sort(list, function(a, b) return (tonumber(a.Created) or 0) > (tonumber(b.Created) or 0) end)
    local trimmed = {}
    for i = 1, math.min(#list, limit) do trimmed[i] = list[i] end
    return trimmed
end

function fed.FetchPeerStatusThread(domain, statusId)
    local res = httpGet(fed.ResolveBaseUrl(domain) .. "/fed/v1/statuses?status=" .. tostring(tonumber(statusId) or 0))
    return res and parseJson(res.Body)
end

local function statusReplyCanonical(parentStatusId, body)
    return table.concat({ "status-reply", parentStatusId, body }, "\n")
end

function fed.ReplyToStatus(fromUserId, fromUsername, parentOrigin, parentStatusId, body)
    if blank(body) then return false, "reply is empty" end
    body = tostring(body)
    parentStatusId = tonumber(parentStatusId)
    if not parentStatusId then return false, "invalid parent status" end

    if parentOrigin == nil or parentOrigin == "local" or fed.IsLocalDomain(parentOrigin) then
        if not firstRow(db():QueryTyped("SELECT 1 FROM Status WHERE Id = ?;", parentStatusId)) then
            return false, "that status doesn't exist"
        end
        db():QueryTyped("INSERT INTO Status (AuthorIdentity, Body, ParentId) VALUES (?, ?, ?);",
            _G.MASTERSERVER_FULL_IDENTITY(fromUsername), body, parentStatusId)
        return true
    end

    local actionId = hash.GenerateToken()
    local canonical = statusReplyCanonical(parentStatusId, body)
    if not recordOutbound(actionId, fromUserId, fromUsername, "status:" .. parentOrigin, canonical) then
        return false, "failed to record outbound reply"
    end
    fed.AutoAddPeer(parentOrigin, nil)
    local fromIdentity = _G.MASTERSERVER_FULL_IDENTITY(fromUsername)
    return deliver(parentOrigin, "/fed/v1/status-reply",
        { From = fromIdentity, ParentStatusId = parentStatusId, Body = body, ActionId = actionId,
          Signature = fed.SignAction(actionId, fromIdentity, parentOrigin, canonical) })
end

function fed.ReceiveStatusReply(from, parentStatusId, body, actionId, signature)
    if not fed.ParseIdentity(from) then return false, "malformed sender identity" end
    if blank(actionId) then return false, "missing action id" end
    if fed.ActionSeen(actionId) then return false, "duplicate reply" end
    parentStatusId = tonumber(parentStatusId)
    if not parentStatusId then return false, "invalid parent status" end
    if blank(body) then return false, "empty reply" end
    body = tostring(body)

    if not firstRow(db():QueryTyped("SELECT 1 FROM Status WHERE Id = ?;", parentStatusId)) then
        return false, "no such status"
    end

    local ok, err = fed.VerifyRemoteAction(from, actionId, statusReplyCanonical(parentStatusId, body), signature)
    if not ok then return false, err end

    db():QueryTyped("INSERT INTO Status (AuthorIdentity, Body, ParentId, ActionId) VALUES (?, ?, ?, ?);",
        from, body, parentStatusId, actionId)
    fed.MarkActionSeen(actionId, "status-reply")
    return true
end

return fed
