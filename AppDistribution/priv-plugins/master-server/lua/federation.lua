-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Master Server
-- File: federation.lua
-- Description: A bunch of functions that handle federation between master servers
-- Started by: Hattozo
-- Started on: 6/25/2026
-- ////////////////////////////////////////////////////////////////////////////////
local fed = {}
local peerKnown
local recordOutbound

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

local function configNumber(key, fallback)
    local value = tonumber(reg.GetKeyValue(key))
    return value == nil and fallback or value
end

local function configSeconds(key, fallback)
    local value = configNumber(key, fallback)
    return value < 0 and 0 or value
end

-- Splits an http(s) URL into scheme, lowercase host and port. Anything else is refused, so a peer
-- cannot hand us a file:// URL (or one with credentials) to fetch.
local function parseUrl(url)
    local scheme, rest = tostring(url or ""):match("^(%a[%w+.-]*)://(.+)$")
    if not scheme then return nil end
    scheme = scheme:lower()
    if scheme ~= "http" and scheme ~= "https" then return nil end
    local authority, tail = rest:match("^([^/?#]+)(.*)$")
    if not authority then return nil end
    local host, port
    if authority:sub(1, 1) == "[" then
        host, port = authority:match("^%[([^%]]+)%]:?(%d*)$")
    else
        host, port = authority:match("^([^:]+):?(%d*)$")
    end
    if not host or host == "" or authority:find("@", 1, true) then return nil end
    port = tonumber(port)
    if port ~= nil and (port <= 0 or port > 65535) then return nil end
    return scheme, host:lower(), port or (scheme == "https" and 443 or 80), tail or ""
end

local function isPrivateAddress(host)
    host = tostring(host or ""):lower():gsub("^%[", ""):gsub("%]$", ""):gsub("%.+$", "")
    if host == "" then return true end
    if host == "localhost" or host:match("%.localhost$") or host:match("%.local$") then return true end
    -- Block integer, hex, octal, or shorthand IPv4 forms (e.g. 2130706433, 0x7f000001, 0177.0.0.1, 127.1).
    if host:match("^%d+$") or host:match("^0x[%da-f]+$") then return true end
    if host:match("^[%dx%.a-f]+$") and host:find("%.") and (host:match("^0%d") or host:match("%.0%d") or host:find("0x", 1, true)) then
        return true
    end
    local a, b, c, d = host:match("^(%d+)%.(%d+)%.(%d+)%.(%d+)$")
    if a then
        a, b, c, d = tonumber(a), tonumber(b), tonumber(c), tonumber(d)
        if not a or not b or not c or not d or a > 255 or b > 255 or c > 255 or d > 255 then return true end
        if a == 0 or a == 10 or a == 127 then return true end
        if a == 169 and b == 254 then return true end
        if a == 172 and b >= 16 and b <= 31 then return true end
        if a == 192 and b == 168 then return true end
        if a == 100 and b >= 64 and b <= 127 then return true end -- carrier-grade NAT
        if a == 198 and (b == 18 or b == 19) then return true end
        if a >= 224 then return true end
    elseif host:match("^%d+%.%d+$") or host:match("^%d+%.%d+%.%d+$") then
        return true
    end
    if host:find(":", 1, true) then
        if host == "::" or host == "::1" or host:match("^0+:0+:0+:0+:0+:0+:0+:0*1$") or host:match("^0+:0+:0+:0+:0+:0+:0+:0+$") then
            return true
        end
        if host:match("^f[cd]") or host:match("^fe[89ab]") then return true end
        if host:match("^::ffff:") then return true end
    end
    return false
end

function fed.AllowPrivatePeers()
    local value = reg.GetKeyValue("master.federation.allow_private_peers")
    return value == true or value == "true" or value == 1
end

-- Every outbound peer request goes through this: a URL may only name the host its domain says, and
-- private, loopback and link-local addresses are refused unless the operator opted in for testing.
-- Without it a malicious gossip entry or action could aim our requests at 169.254.169.254 or a LAN
-- service and have the response treated as a peer's.
function fed.IsUrlAllowed(url, expectedDomain)
    local _, host, _, tail = parseUrl(url)
    if host == nil then return false end
    if tail ~= "" and tail ~= "/" then return false end
    if expectedDomain ~= nil and tostring(expectedDomain) ~= "" then
        if host ~= tostring(expectedDomain):lower() then return false end
    end
    if not fed.AllowPrivatePeers() and isPrivateAddress(host) then return false end
    return true
end

local function newClient(timeout, connectTimeout)
    local c = NetClient.new()
    c:SetTimeout(timeout or 8)
    c:SetConnectTimeout(connectTimeout or 2)
    return c
end

local function parseLoopbackPort(url)
    local _, host, port = parseUrl(url)
    if not host then return nil end
    if host ~= "127.0.0.1" and host ~= "localhost" and host ~= "::1" then return nil end
    return port
end

local function isSelfMaster(url, requestHost)
    local port = parseLoopbackPort(url)
    if port ~= nil then
        return port == (tonumber(reg.GetKeyValue("master.http_port")) or 80)
            or port == (tonumber(reg.GetKeyValue("master.https_port")) or 443)
    end
    local _, host, targetPort = parseUrl(url)
    if not host then return false end

    local _, selfHost, selfPort = parseUrl(fed.SelfBaseUrl())
    if selfHost ~= nil and host == selfHost
        and (targetPort == selfPort or targetPort == 443 or targetPort == 80)
    then
        return true
    end

    local domain = _G.MASTERSERVER_DOMAIN():lower():gsub("^%[", ""):gsub("%]$", ""):gsub(":%d+$", "")
    if domain ~= "" and domain ~= "localhost" and host == domain then
        return true
    end

    if not blank(requestHost) then
        local rawReq = tostring(requestHost):lower()
        local reqHost, reqPortStr = rawReq:match("^%[([^%]]+)%]:?(%d*)$")
        if not reqHost then
            reqHost, reqPortStr = rawReq:match("^([^:]+):?(%d*)$")
        end
        local reqPort = tonumber(reqPortStr)
        if reqHost and reqHost ~= "" and reqHost ~= "localhost" and reqHost ~= "127.0.0.1" and reqHost ~= "::1"
            and host == reqHost
            and (reqPort == nil or targetPort == reqPort or targetPort == 443 or targetPort == 80)
        then
            return true
        end
    end

    return false
end

local function isSameProcessUrl(url)
    if isSelfMaster(url) then return true end
    local port = parseLoopbackPort(url)
    if not port then return false end
    return port == (tonumber(reg.GetKeyValue("emu.http_port")) or 8080)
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
        "SELECT Id, Domain, BaseUrl, Name, FirstSeen, LastSeen, Status, PublicKey, " ..
        "AllowFeed, AllowForums, AllowWorkshop, AllowServers, AllowVouchers, AllowMessaging, Note " ..
        "FROM Peer ORDER BY Domain ASC;")
    return asList(rows)
end

local ALLOWED_POLICY_FLAGS = {
    AllowFeed = true,
    AllowForums = true,
    AllowWorkshop = true,
    AllowServers = true,
    AllowVouchers = true,
    AllowMessaging = true,
}

-- Per-peer federation policy, one flag per surface. Missing rows mean "allowed".
function fed.PeerAllows(domain, flag)
    if blank(domain) or blank(flag) then return true end
    flag = tostring(flag)
    if not ALLOWED_POLICY_FLAGS[flag] then return false end
    local row = firstRow(db():QueryTyped(
        "SELECT " .. flag .. " AS Allow FROM Peer WHERE Domain = ? COLLATE NOCASE;", domain))
    return row == nil or tonumber(row.Allow) ~= 0
end

local function activePeers(policyField)
    local out = {}
    for _, peer in ipairs(fed.GetPeers()) do
        local domain = tostring(peer.Domain or "")
        if domain ~= "" and not fed.IsLocalDomain(domain)
            and tostring(peer.Status or ""):lower() ~= "banned"
            and not fed.IsBanned(domain)
            and not isSameProcessUrl(peer.BaseUrl)
            and (policyField == nil or tonumber(peer[policyField]) ~= 0)
            and fed.IsUrlAllowed(peer.BaseUrl, domain)
            and peerAvailable(domain) then
            out[#out + 1] = peer
        end
    end
    return out
end

local function refreshPeerCache(cache, ttl, path, timeout, onPeerBody, policyField)
    if cache.inflight or os.time() - cache.time < ttl then
        return
    end
    local peers = activePeers(policyField)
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
                pcall(onPeerBody, peer, res.Body, collected)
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
    local base = (row and not blank(row.BaseUrl)) and rstrip(row.BaseUrl) or ("https://" .. tostring(domain))
    if not fed.IsUrlAllowed(base, domain) then return "" end
    return base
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

local peerWorkshopCache, peerWorkshopCount = {}, 0

function fed.AggregatePeerWorkshop(viewType, search)
    viewType = tostring(viewType or "all")
    search = tostring(search or "")
    local key = viewType .. "|" .. search
    local entry = peerWorkshopCache[key]
    if entry == nil then
        if peerWorkshopCount >= 64 then
            peerWorkshopCache, peerWorkshopCount = {}, 0
        end
        entry = { time = 0, list = {}, inflight = false }
        peerWorkshopCache[key] = entry
        peerWorkshopCount = peerWorkshopCount + 1
    end
    local path = "/fed/v1/workshop?type=" .. _G.MASTERSERVER_URL_ENCODE(viewType)
    if search ~= "" then
        path = path .. "&q=" .. _G.MASTERSERVER_URL_ENCODE(search)
    end
    refreshPeerCache(entry, 30, path, 4, function(peer, bodyText, out)
        local body = parseJson(bodyText)
        if body and type(body.Items) == "table" then
            for _, item in ipairs(body.Items) do
                if item.Id then
                    item.OriginDomain = peer.Domain
                    item.OriginUrl = nil
                    item.Federated = true
                    out[#out + 1] = item
                end
            end
        end
    end, "AllowWorkshop")
    return entry.list
end

local peerWorkshopItemCache, peerWorkshopItemCount = {}, 0

function fed.FetchPeerWorkshopItem(domain, id)
    id = tonumber(id) or 0
    if id <= 0 or blank(domain) or fed.IsLocalDomain(domain) or fed.IsBanned(domain)
        or not fed.PeerAllows(domain, "AllowWorkshop") then
        return nil
    end
    local key = tostring(domain):lower() .. ":" .. tostring(id)
    local cached = peerWorkshopItemCache[key]
    if cached and os.time() - cached.Time < 30 then return cached.Value end
    local base = fed.ResolveBaseUrl(domain)
    if blank(base) then return nil end
    local res = httpGet(base .. "/fed/v1/workshop/item?id=" .. tostring(id), 4)
    local value = res and parseJson(res.Body)
    if peerWorkshopItemCount >= 256 then peerWorkshopItemCache, peerWorkshopItemCount = {}, 0 end
    if peerWorkshopItemCache[key] == nil then peerWorkshopItemCount = peerWorkshopItemCount + 1 end
    peerWorkshopItemCache[key] = { Time = os.time(), Value = value }
    return value
end

local peerGameViewCache, peerGameViewCount = {}, 0

function fed.FetchPeerWorkshopGame(domain, id)
    id = tonumber(id) or 0
    if id <= 0 or blank(domain) or fed.IsLocalDomain(domain) or fed.IsBanned(domain)
        or not fed.PeerAllows(domain, "AllowWorkshop") then
        return nil
    end
    local key = tostring(domain):lower() .. ":" .. tostring(id)
    local cached = peerGameViewCache[key]
    if cached and os.time() - cached.Time < 60 then return cached.Value end
    local base = fed.ResolveBaseUrl(domain)
    if blank(base) then return nil end
    local res = httpGet(base .. "/fed/v1/workshop/game?id=" .. tostring(id), 4)
    local value = res and (not res.Status or res.Status < 400) and parseJson(res.Body) or nil
    if type(value) ~= "table" then value = nil end
    if peerGameViewCount >= 256 then peerGameViewCache, peerGameViewCount = {}, 0 end
    if peerGameViewCache[key] == nil then peerGameViewCount = peerGameViewCount + 1 end
    peerGameViewCache[key] = { Time = os.time(), Value = value }
    return value
end

local peerGameImageCache, peerGameImageCount = {}, 0

function fed.PeerWorkshopGameImage(domain, id, kind, itemId)
    id, itemId = tonumber(id) or 0, tonumber(itemId) or 0
    if id <= 0 or itemId <= 0 or blank(domain) or fed.IsLocalDomain(domain) or fed.IsBanned(domain)
        or not fed.PeerAllows(domain, "AllowWorkshop") then
        return nil
    end
    local key = string.format("%s:%d:%s:%d", tostring(domain):lower(), id, tostring(kind), itemId)
    local cached = peerGameImageCache[key]
    if cached and os.time() - cached.Time < 300 then return cached.Body end
    local base = fed.ResolveBaseUrl(domain)
    if blank(base) then return nil end
    local res = httpGet(string.format("%s/fed/v1/workshop/image?id=%d&type=%s&item=%d",
        base, id, _G.MASTERSERVER_URL_ENCODE(tostring(kind)), itemId), 4)
    local body = res and (not res.Status or res.Status < 400) and not blank(res.Body) and res.Body or nil
    if body and not _G.MASTERSERVER_ICON_TYPE(body) then body = nil end
    if peerGameImageCount >= 512 then peerGameImageCache, peerGameImageCount = {}, 0 end
    if peerGameImageCache[key] == nil then peerGameImageCount = peerGameImageCount + 1 end
    peerGameImageCache[key] = { Time = os.time(), Body = body }
    return body
end

local peerWorkshopThumbCache, peerWorkshopThumbCount = {}, 0

function fed.PeerWorkshopThumbnail(domain, id)
    id = tonumber(id) or 0
    if id <= 0 or blank(domain) or fed.IsLocalDomain(domain) or fed.IsBanned(domain)
        or not fed.PeerAllows(domain, "AllowWorkshop") then
        return nil
    end
    local key = tostring(domain):lower() .. ":" .. tostring(id)
    local cached = peerWorkshopThumbCache[key]
    if cached and os.time() - cached.Time < 120 then return cached.Body end
    local base = fed.ResolveBaseUrl(domain)
    if blank(base) then return nil end
    local res = httpGet(base .. "/fed/v1/workshop/thumbnail?id=" .. tostring(id), 4)
    if not res or (res.Status and res.Status >= 400) or blank(res.Body) then return nil end
    if peerWorkshopThumbCount >= 256 then peerWorkshopThumbCache, peerWorkshopThumbCount = {}, 0 end
    if peerWorkshopThumbCache[key] == nil then peerWorkshopThumbCount = peerWorkshopThumbCount + 1 end
    peerWorkshopThumbCache[key] = { Time = os.time(), Body = res.Body }
    return res.Body
end

local peerWorkshopManifestCache, peerWorkshopManifestCount = {}, 0

function fed.FetchPeerWorkshopManifest(domain, id)
    id = tonumber(id) or 0
    if id <= 0 or blank(domain) or fed.IsLocalDomain(domain) or fed.IsBanned(domain)
        or not fed.PeerAllows(domain, "AllowWorkshop") then
        return nil
    end
    local key = tostring(domain):lower() .. ":" .. tostring(id)
    local cached = peerWorkshopManifestCache[key]
    if cached and os.time() - cached.Time < 30 then return cached.Value end
    local base = fed.ResolveBaseUrl(domain)
    if blank(base) then return nil end
    local res = httpGet(base .. "/v1/workshop/manifest?id=" .. tostring(id), 4)
    local value = res and parseJson(res.Body)
    if peerWorkshopManifestCount >= 256 then peerWorkshopManifestCache, peerWorkshopManifestCount = {}, 0 end
    if peerWorkshopManifestCache[key] == nil then peerWorkshopManifestCount = peerWorkshopManifestCount + 1 end
    peerWorkshopManifestCache[key] = { Time = os.time(), Value = value }
    return value
end

function fed.VerifyWorkshopManifest(manifest)
    if type(manifest) ~= "table" then return false, "bad manifest" end
    local domain = tostring(manifest.Domain or "")
    if blank(domain) then return false, "manifest has no domain" end
    local canonical = _G.MASTERSERVER_WORKSHOP_MANIFEST_CANONICAL(
        manifest.Id, manifest.Version, manifest.Hash, manifest.SizeBytes, manifest.EngineDate, manifest.PlaceId)
    if not blank(manifest.ManifestCanonical) and tostring(manifest.ManifestCanonical) ~= canonical then
        return false, "manifest fields do not match the signed payload"
    end
    local signature = tostring(manifest.ManifestSignature or "")
    if blank(signature) then return false, "manifest is not signed" end
    local publicKey
    if fed.IsLocalDomain(domain) then
        publicKey = _G.MASTERSERVER_PUBKEY
    else
        publicKey = fed.PeerPublicKey(domain)
        if blank(publicKey) then
            fed.FetchPeerKeyAsync(domain)
            return false, "peer key is not pinned yet"
        end
    end
    if blank(publicKey) or not crypto.Verify(publicKey, canonical, signature) then
        return false, "bad manifest signature"
    end
    return true, canonical
end

-- Replies sign their parent too, so a relay can't move one under another comment.
local function workshopCommentCanonical(submissionId, body, parentId)
    if parentId then
        return table.concat({ "workshop-comment-reply", tostring(submissionId), tostring(parentId), tostring(body) }, "\n")
    end
    return table.concat({ "workshop-comment", tostring(submissionId), tostring(body) }, "\n")
end

-- The top-level comment a reply belongs under: replies to replies join their thread.
function fed.WorkshopCommentThread(submissionId, parentId)
    parentId = tonumber(parentId)
    if not parentId then return nil end
    local row = firstRow(db():QueryTyped(
        "SELECT Id, ParentId FROM WorkshopComment WHERE Id = ? AND SubmissionId = ?;", parentId, submissionId))
    if row == nil then return nil end
    return tonumber(row.ParentId) or tonumber(row.Id)
end

function fed.SendWorkshopComment(fromUserId, fromUsername, originDomain, submissionId, body, parentId)
    if blank(originDomain) or fed.IsLocalDomain(originDomain) then
        return false, "not a remote submission"
    end
    if not fed.PeerAllows(originDomain, "AllowWorkshop") then
        return false, "that server does not federate its workshop"
    end
    body = tostring(body or "")
    if body:match("^%s*$") then return false, "comment cannot be empty" end
    if #body > 2000 then return false, "comment is too long" end
    submissionId = tonumber(submissionId)
    if not submissionId then return false, "invalid submission" end

    local actionId = hash.GenerateToken()
    local fromIdentity = _G.MASTERSERVER_FULL_IDENTITY(fromUsername)
    parentId = tonumber(parentId)
    local canonical = workshopCommentCanonical(submissionId, body, parentId)
    if not recordOutbound(actionId, fromUserId, fromUsername,
            "workshop:" .. originDomain .. "/" .. tostring(submissionId), canonical) then
        return false, "failed to record comment"
    end
    if not fed.QueueOutbound(originDomain, "/fed/v1/workshop/comment", actionId, fromIdentity,
            canonical, { From = fromIdentity, SubmissionId = submissionId, Body = body, ParentId = parentId }) then
        return false, "failed to queue comment"
    end
    return true
end

function fed.ReceiveWorkshopComment(from, submissionId, body, actionId, signature, timestamp, parentId)
    if not fed.ParseIdentity(from) then return false, "malformed sender identity", false end
    if blank(actionId) then return false, "missing action id", false end
    if fed.ActionSeen(actionId) then return false, "duplicate comment", false end
    submissionId = tonumber(submissionId)
    if not submissionId then return false, "invalid submission", false end
    body = tostring(body or "")
    if body:match("^%s*$") then return false, "comment cannot be empty", false end
    if #body > 2000 then return false, "comment is too long", false end

    local _, domain = fed.ParseIdentity(from)
    if peerKnown(domain) and not fed.PeerAllows(domain, "AllowWorkshop") then
        return false, "that server may not comment here", false
    end
    local sub = firstRow(db():QueryTyped("SELECT UploaderId FROM WorkshopSubmission WHERE Id = ?;", submissionId))
    if not sub then
        return false, "no such submission", false
    end
    if sub.UploaderId and fed.UserBlocked(sub.UploaderId, from) then
        return false, "uploader has blocked that identity", false
    end

    parentId = tonumber(parentId)
    local thread = parentId and fed.WorkshopCommentThread(submissionId, parentId) or nil
    if parentId and not thread then return false, "no such comment to reply to", false end

    local ok, err, retry = fed.VerifyRemoteAction(from, actionId,
        workshopCommentCanonical(submissionId, body, parentId), signature, timestamp)
    if not ok then return false, err, retry end

    if db():QueryTyped(
        "INSERT INTO WorkshopComment (SubmissionId, AuthorId, AuthorIdentity, Body, ActionId, ParentId) VALUES (?, 0, ?, ?, ?, ?);",
        submissionId, from, body, actionId, thread) == false then
        return false, "duplicate comment", false
    end
    fed.MarkActionSeen(actionId, "workshop-comment")
    return true
end

-- Fetches an asset's thumbnail bytes from a federated peer's /fed/v1/thumbnail (for the catalog proxy).
-- Returns the raw image bytes, or nil. Bounded cache, short timeout, no inline first-contact answer.
local peerThumbCache, peerThumbCount = {}, 0

function fed.PeerThumbnail(domain, id)
    domain = tostring(domain or "")
    id = tonumber(id) or 0
    if domain == "" or id <= 0 or fed.IsLocalDomain(domain) or fed.IsBanned(domain) then return nil end
    local key = domain:lower() .. ":" .. tostring(id)
    local cached = peerThumbCache[key]
    if cached and os.time() - cached.Time < 120 then return cached.Body end
    local base = fed.ResolveBaseUrl(domain)
    if blank(base) then return nil end
    local res = httpGet(base .. "/fed/v1/thumbnail?id=" .. tostring(id), 4)
    if not res or (res.Status and res.Status >= 400) or blank(res.Body) then return nil end
    if peerThumbCount >= 256 then peerThumbCache, peerThumbCount = {}, 0 end
    peerThumbCache[key] = { Time = os.time(), Body = res.Body }
    peerThumbCount = peerThumbCount + 1
    return res.Body
end

peerKnown = function(domain)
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
    if not fed.IsUrlAllowed(baseUrl, nil) then
        return nil, "that address is not allowed (private or non-http)"
    end

    local res, err = httpGet(baseUrl .. "/fed/v1/info", 4)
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
    if not fed.IsUrlAllowed(baseUrl, domain) then
        return nil, "the url does not match the peer's domain"
    end
    local name = tostring(info.Name or domain)
    -- Pin the peer's Ed25519 key. A manual (re-)add trusts whatever key it currently presents, so this
    -- is also how an operator recovers a peer after it rotated without broadcasting.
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

function fed.PeerCount()
    local row = firstRow(db():QueryTyped("SELECT COUNT(*) AS Count FROM Peer;"))
    return row and tonumber(row.Count) or 0
end

function fed.AutoAddPeer(domain, baseUrl)
    domain = tostring(domain or ""):lower():gsub("^%s*(.-)%s*$", "%1")
    if domain == "" or fed.IsLocalDomain(domain) or fed.IsBanned(domain) or peerKnown(domain) then
        return
    end
    if fed.PeerCount() >= math.floor(configNumber("master.federation.max_peers", 500)) then
        return
    end
    local candidate = blank(baseUrl) and ("https://" .. domain) or rstrip(baseUrl)
    -- Only trust a sender-supplied URL when its host is exactly the domain it claims. Anything else
    -- would let a sender aim our later requests at another machine.
    if not fed.IsUrlAllowed(candidate, domain) then
        candidate = "https://" .. domain
    end
    if not fed.IsUrlAllowed(candidate, domain) or isSameProcessUrl(candidate) then
        return
    end
    db():QueryTyped("INSERT INTO Peer (Domain, BaseUrl, Name) VALUES (?, ?, ?);", domain, candidate, domain)
end

-- First contact from a domain we don't know: add it (capped and host-checked) and fetch its key from
-- its own /fed/v1/info. The key a request claims is never pinned: an attacker could claim a domain
-- before its real master ever contacts us. Signed actions wait for the fetched key, and endpoints
-- answer "retry" until it lands.
function fed.AutoAccept(fromIdentity, baseUrl)
    if not fed.AutoEnabled() then
        return false
    end
    local _, domain = fed.ParseIdentity(fromIdentity)
    if domain == nil or fed.IsLocalDomain(domain) or fed.IsBanned(domain) then
        return false
    end
    -- On unverified first contact, default to https://<domain> unless private peers are explicitly
    -- allowed for local testing (where non-443 http ports are common).
    local safeBase = fed.AllowPrivatePeers() and baseUrl or nil
    fed.AutoAddPeer(domain, safeBase)
    if peerKnown(domain) and blank(fed.PeerPublicKey(domain)) then
        fed.FetchPeerKeyAsync(domain)
    end
    return true
end

local gossipCache = { time = 0, list = {}, inflight = false }

function fed.GossipPeers()
    if not fed.AutoEnabled() then
        return
    end
    refreshPeerCache(gossipCache, 60, "/fed/v1/peers", 4, function(_, bodyText)
        local data = parseJson(bodyText)
        if data and type(data.Peers) == "table" then
            local cap = math.floor(configNumber("master.federation.max_gossip_per_peer", 25))
            local added = 0
            for _, p in ipairs(data.Peers) do
                if added >= cap then break end
                if type(p) == "table" and not blank(p.Domain) then
                    -- Only a host that is exactly the gossiped domain (and not a private address,
                    -- unless allowed) may be used. A poisoned BaseUrl is dropped, the domain is still
                    -- added and its key reached at https://<domain>.
                    if not fed.IsUrlAllowed(p.BaseUrl or ("https://" .. tostring(p.Domain)), p.Domain) then
                        p.BaseUrl = nil
                    end
                    fed.AutoAddPeer(p.Domain, p.BaseUrl)
                    added = added + 1
                end
            end
        end
    end)
end

-- Outbound delivery
--
-- Sending used to run a blocking POST on the event loop, so one slow or dead peer stalled every
-- request in the process. Writes now land in OutboundQueue and are delivered asynchronously, with
-- the signature re-made on every attempt so a retried action never goes stale.

recordOutbound = function(actionId, fromUserId, fromUsername, toIdentity, body)
    return db():QueryTyped(
        "INSERT INTO OutboundMessage (ActionId, FromUserId, FromUsername, ToIdentity, Body, BodyHash) VALUES (?, ?, ?, ?, ?, ?);",
        actionId, fromUserId, fromUsername, toIdentity, body, hash.Sha256(body)) ~= false
end

function fed.LookupOutbound(actionId)
    return firstRow(db():QueryTyped(
        "SELECT FromUsername, ToIdentity, BodyHash, CreatedTimestamp FROM OutboundMessage WHERE ActionId = ?;", actionId))
end

local outboundDraining = false

function fed.QueueOutbound(peerDomain, path, actionId, fromIdentity, canonicalBody, payload)
    if blank(peerDomain) or blank(path) or blank(actionId) then return false end
    local ok = db():QueryTyped(
        "INSERT OR IGNORE INTO OutboundQueue (ActionId, PeerDomain, Path, FromIdentity, CanonicalBody, PayloadJson) " ..
        "VALUES (?, ?, ?, ?, ?, ?);",
        actionId, tostring(peerDomain):lower(), path, fromIdentity, canonicalBody,
        json.stringify(payload or {})) ~= false
    if ok then
        fed.DrainOutbound()
    end
    return ok
end

local function noteQueueAttempt(id, domain, ok, err, permanent)
    if ok then
        db():QueryTyped("DELETE FROM OutboundQueue WHERE Id = ?;", id)
        notePeerResult(domain, true)
        return
    end
    if permanent then
        db():QueryTyped("DELETE FROM OutboundQueue WHERE Id = ?;", id)
        return
    end
    notePeerResult(domain, false)
    local row = firstRow(db():QueryTyped("SELECT Attempts FROM OutboundQueue WHERE Id = ?;", id))
    local attempts = (row and tonumber(row.Attempts) or 0) + 1
    if attempts >= 10 then
        db():QueryTyped("DELETE FROM OutboundQueue WHERE Id = ?;", id)
        return
    end
    local delay = math.min(600, 5 * (2 ^ math.min(attempts, 7)))
    db():QueryTyped(
        "UPDATE OutboundQueue SET Attempts = ?, NextAttempt = unixepoch() + ?, LastError = ? WHERE Id = ?;",
        attempts, delay, tostring(err or ""):sub(1, 500), id)
end

-- Sends a few queued deliveries. Each attempt re-signs with a fresh timestamp.
function fed.DrainOutbound(limit)
    if outboundDraining then return end
    outboundDraining = true
    local rows = db():QueryTyped(
        "SELECT Id, ActionId, PeerDomain, Path, FromIdentity, CanonicalBody, PayloadJson " ..
        "FROM OutboundQueue WHERE NextAttempt <= unixepoch() ORDER BY Id ASC LIMIT ?;",
        math.max(1, math.min(tonumber(limit) or 4, 16)))
    if type(rows) ~= "table" or #rows == 0 then
        outboundDraining = false
        return
    end
    local remaining = #rows
    local function done()
        remaining = remaining - 1
        if remaining <= 0 then outboundDraining = false end
    end
    for _, row in ipairs(rows) do
        local domain = tostring(row.PeerDomain)
        local base = fed.ResolveBaseUrl(domain)
        local payload = parseJson(row.PayloadJson) or {}
        if blank(base) or fed.IsBanned(domain) or not fed.IsUrlAllowed(base, domain) then
            pcall(noteQueueAttempt, row.Id, domain, false, "peer is blocked or its address is not allowed", true)
            done()
        else
            local timestamp = os.time()
            payload.ActionId = row.ActionId
            payload.Timestamp = timestamp
            payload.OriginBaseUrl = fed.SelfBaseUrl()
            payload.PublicKey = _G.MASTERSERVER_PUBKEY
            payload.Signature = fed.SignAction(row.ActionId, row.FromIdentity, domain, row.CanonicalBody, timestamp)
            httpPostAsync(rstrip(base) .. row.Path, payload, 5, function(res)
                pcall(function()
                    local status = res and tonumber(res.Status) or 0
                    if res and res.Ok and (status == 0 or status < 400) then
                        noteQueueAttempt(row.Id, domain, true)
                    else
                        local reply = res and parseJson(res.Body)
                        local err = (reply and reply.Error) or (res and res.Error) or "delivery failed"
                        local permanent = status >= 400 and status < 500 and status ~= 408 and status ~= 429
                        noteQueueAttempt(row.Id, domain, false, err, permanent)
                    end
                end)
                done()
            end)
        end
    end
end

-- A peer's pinned Ed25519 public key (hex), or nil. Never fetched inline: the first-contact fetch is
-- asynchronous, and a signature that needs a key we don't have yet is refused as retryable.
local peerKeyFetch = {} -- domain -> { Waiters = { fn } }

function fed.PeerPublicKey(domain)
    local row = firstRow(db():QueryTyped("SELECT PublicKey FROM Peer WHERE Domain = ? COLLATE NOCASE;", domain))
    if row and not blank(row.PublicKey) then return tostring(row.PublicKey):lower() end
    return nil
end

local function finishPeerKeyFetch(domain, key, err)
    local fetch = peerKeyFetch[domain]
    peerKeyFetch[domain] = nil
    if fetch then
        for _, waiter in ipairs(fetch.Waiters) do
            pcall(waiter, key, err)
        end
    end
end

-- Fetches and pins a peer's key from the peer's own /fed/v1/info, asynchronously. The response must
-- name the same domain we asked about, so one peer cannot claim another's identity.
function fed.FetchPeerKeyAsync(domain, callback)
    domain = tostring(domain or ""):lower()
    if blank(domain) or fed.IsLocalDomain(domain) or fed.IsBanned(domain) then
        if callback then callback(nil, "invalid peer domain") end
        return
    end
    local pinned = fed.PeerPublicKey(domain)
    if pinned then
        if callback then callback(pinned) end
        return
    end
    local fetch = peerKeyFetch[domain]
    if fetch ~= nil then
        if callback then table.insert(fetch.Waiters, callback) end
        return
    end
    local base = fed.ResolveBaseUrl(domain)
    if blank(base) or not fed.IsUrlAllowed(base, domain) then
        if callback then callback(nil, "peer address is not allowed") end
        return
    end
    fetch = { Waiters = callback and { callback } or {} }
    peerKeyFetch[domain] = fetch
    httpGetAsync(rstrip(base) .. "/fed/v1/info", 4, function(res)
        local key, err
        if not res then
            err = "could not reach peer"
        else
            local info = parseJson(res.Body)
            if info == nil or blank(info.PublicKey) then
                err = "peer did not return a public key"
            elseif blank(info.Domain) or tostring(info.Domain):lower() ~= domain then
                err = "peer claimed a different domain"
            elseif not tostring(info.PublicKey):match("^%x+$") or #tostring(info.PublicKey) ~= 64 then
                err = "peer returned a malformed public key"
            else
                key = tostring(info.PublicKey):lower()
                db():QueryTyped(
                    "UPDATE Peer SET PublicKey = ?, LastSeen = unixepoch() " ..
                    "WHERE Domain = ? COLLATE NOCASE AND (PublicKey IS NULL OR PublicKey = '');",
                    key, domain)
            end
        end
        notePeerResult(domain, key ~= nil)
        finishPeerKeyFetch(domain, key, err)
    end)
end

-- Every federated action is signed over these fixed, newline-joined fields. Binding the actionId, a
-- timestamp, the signer's identity and the recipient domain into the signature stops replay against
-- a different target and stops an old capture from being replayed at all.
function fed.SigningEnvelope(actionId, timestamp, fromIdentity, targetDomain, body)
    return table.concat({ "nwfed2", tostring(actionId), tostring(tonumber(timestamp) or 0),
                          tostring(fromIdentity):lower(), tostring(targetDomain):lower(),
                          tostring(body) }, "\n")
end

-- Sign an outbound action with this master's private key. targetDomain is the RECIPIENT's domain.
function fed.SignAction(actionId, fromIdentity, targetDomain, body, timestamp)
    if blank(_G.MASTERSERVER_PRIVKEY) then return "" end
    return crypto.Sign(_G.MASTERSERVER_PRIVKEY,
        fed.SigningEnvelope(actionId, timestamp or os.time(), fromIdentity, targetDomain, body))
end

-- Verify a signed federated action against the signer domain's pinned key. No callback to the origin:
-- the signature is self-contained, so the issuer needn't be reachable. expectedTarget defaults to this
-- server (the action must have been signed FOR us). A master can only vouch for its own users, because
-- a foreign identity resolves to a different domain's key that this signature won't verify against.
-- Returns ok, err, retry; retry means the peer key is still being fetched, so the caller should answer
-- 503 + Retry-After rather than treat the action as forged.
function fed.VerifyRemoteActionFor(fromIdentity, actionId, body, expectedTarget, signature, timestamp, maxAge)
    local _, domain = fed.ParseIdentity(fromIdentity)
    if not domain then return false, "malformed sender identity", false end
    if fed.IsBanned(domain) then return false, "origin is defederated", false end
    if blank(signature) then return false, "missing signature", false end

    local ts = tonumber(timestamp)
    if not ts or ts ~= ts then return false, "missing timestamp", false end
    local now = os.time()
    if ts > now + 60 then return false, "action timestamp is in the future", false end
    if now - ts > (tonumber(maxAge) or configSeconds("master.federation.action_max_age_secs", 300)) then
        return false, "stale action", false
    end

    local pub = fed.PeerPublicKey(domain)
    if blank(pub) then
        fed.FetchPeerKeyAsync(domain)
        return false, "peer key is not pinned yet; retry", true
    end

    local target = tostring(expectedTarget or _G.MASTERSERVER_DOMAIN()):lower()
    if not crypto.Verify(pub, fed.SigningEnvelope(actionId, ts, fromIdentity, target, body), tostring(signature)) then
        return false, "bad signature", false
    end
    return true, nil, false
end

function fed.VerifyRemoteAction(fromIdentity, actionId, body, signature, timestamp, maxAge)
    return fed.VerifyRemoteActionFor(fromIdentity, actionId, body, _G.MASTERSERVER_DOMAIN(),
        signature, timestamp, maxAge)
end

-- Signed key rotation
--
-- A master can replace its own key without every peer operator re-adding it. The rotation is signed
-- with the OLD key over the new key and its domain, and only applies while the old key is still the
-- one we have pinned.
function fed.RotateCanonical(actionId, timestamp, domain, newPublicKey)
    return table.concat({ "nwfed2-rotate", tostring(actionId), tostring(tonumber(timestamp) or 0),
                          tostring(domain):lower(), tostring(newPublicKey):lower() }, "\n")
end

function fed.ReceiveRotateKey(domain, oldPublicKey, newPublicKey, actionId, timestamp, signature)
    domain = tostring(domain or ""):lower():gsub("^%s*(.-)%s*$", "%1")
    newPublicKey = tostring(newPublicKey or ""):lower()
    if domain == "" or fed.IsLocalDomain(domain) then return false, "invalid domain" end
    if fed.IsBanned(domain) then return false, "that master server is defederated" end
    if not newPublicKey:match("^%x+$") or #newPublicKey ~= 64 then return false, "malformed new key" end
    if blank(actionId) or blank(signature) then return false, "missing action id or signature" end
    if fed.ActionSeen(actionId) then return false, "rotation already applied" end

    local ts = tonumber(timestamp)
    if not ts or ts ~= ts then return false, "missing timestamp" end
    local now = os.time()
    if ts > now + 60 then return false, "rotation timestamp is in the future" end
    if now - ts > configSeconds("master.federation.action_max_age_secs", 300) then
        return false, "stale rotation"
    end

    local peer = firstRow(db():QueryTyped(
        "SELECT PublicKey, Status FROM Peer WHERE Domain = ? COLLATE NOCASE;", domain))
    if peer == nil or blank(peer.PublicKey) then return false, "no pinned key for that peer" end
    if tostring(peer.Status or ""):lower() == "banned" then return false, "that master server is defederated" end
    if tostring(peer.PublicKey):lower() ~= tostring(oldPublicKey or ""):lower() then
        return false, "old key does not match the pinned key"
    end
    if not crypto.Verify(tostring(peer.PublicKey), fed.RotateCanonical(actionId, ts, domain, newPublicKey),
            tostring(signature)) then
        return false, "bad rotation signature"
    end

    db():QueryTyped(
        "UPDATE Peer SET PublicKey = ?, LastSeen = unixepoch() WHERE Domain = ? COLLATE NOCASE;",
        newPublicKey, domain)
    fed.MarkActionSeen(actionId, "rotate-key")
    return true
end

-- Generates a new keypair for this master, tells every active peer (signed with the old key), then
-- swaps the persisted keypair. Peers that have us pinned verify and update; peers that never pinned
-- us need the usual manual re-add.
function fed.RotateOwnKey()
    local vfs = core.GetPluginDataDir()
    if vfs == nil then return false, "no plugin data directory" end
    local kp = crypto.GenerateEd25519()
    if not kp then return false, "could not generate a keypair" end
    local oldPriv, oldPub = _G.MASTERSERVER_PRIVKEY, _G.MASTERSERVER_PUBKEY
    if blank(oldPriv) or blank(oldPub) then return false, "this master has no keypair" end

    local domain = _G.MASTERSERVER_DOMAIN():lower()
    local actionId = hash.GenerateToken()
    local ts = os.time()
    local canonical = fed.RotateCanonical(actionId, ts, domain, kp.pub)
    local signature = crypto.Sign(oldPriv, canonical)
    local payload = {
        Domain = domain, OldPublicKey = oldPub, NewPublicKey = kp.pub,
        Timestamp = ts, ActionId = actionId, Signature = signature,
    }

    local sent = 0
    for _, peer in ipairs(activePeers()) do
        local base = fed.ResolveBaseUrl(peer.Domain)
        if not blank(base) and fed.IsUrlAllowed(base, peer.Domain) then
            sent = sent + 1
            httpPostAsync(rstrip(base) .. "/fed/v1/rotate-key", payload, 5, function() end)
        end
    end

    vfs:CreateDirectories("master")
    vfs:WriteFile("master/federation.priv", kp.priv)
    vfs:WriteFile("master/federation.pub", kp.pub)
    _G.MASTERSERVER_PRIVKEY, _G.MASTERSERVER_PUBKEY = kp.priv, kp.pub
    return true, sent
end

-- Join vouchers

function fed.JoinCanonical(identity, targetDomain, nonce, timestamp)
    return table.concat({ "join", tostring(identity), tostring(targetDomain):lower(), tostring(nonce),
                          tostring(tonumber(timestamp) or 0) }, "\n")
end

local peerInfoCache = {} -- url -> { Time, Info }

local function fetchPeerInfo(baseUrl, expectedDomain)
    baseUrl = rstrip(baseUrl)
    if blank(baseUrl) then return nil, "missing peer url" end
    if not fed.IsUrlAllowed(baseUrl, expectedDomain) then
        return nil, "peer url is not allowed"
    end
    local cached = peerInfoCache[baseUrl]
    if cached and os.time() - cached.Time < 30 then return cached.Info end
    local res, err = httpGet(baseUrl .. "/fed/v1/info", 4)
    if not res then return nil, "could not reach peer: " .. tostring(err) end
    local info = parseJson(res.Body)
    if info == nil or blank(info.Domain) then return nil, "peer did not return valid federation info" end
    if expectedDomain ~= nil and tostring(info.Domain):lower() ~= tostring(expectedDomain):lower() then
        return nil, "peer claimed a different domain"
    end
    peerInfoCache[baseUrl] = { Time = os.time(), Info = info }
    return info
end

-- Runs on the player's HOME master. user is the authenticated local user row {Id, Name}; targetUrl is
-- the slave's master URL. Returns { actionId, identity, body, signature } or nil, err.
function fed.MintJoinVoucher(user, targetUrl, requestHost)
    if not user or blank(user.Name) then return nil, "not signed in" end
    if blank(targetUrl) then return nil, "missing target master url" end

    local targetDomain
    if isSelfMaster(targetUrl, requestHost) then
        targetDomain = _G.MASTERSERVER_DOMAIN():lower()
    else
        local info, err = fetchPeerInfo(targetUrl, nil)
        if not info then return nil, "target is not a master server: " .. tostring(err) end
        targetDomain = tostring(info.Domain):lower()
        -- The URL we were handed must name the domain it claims, or it could point us at an internal
        -- address and call the response another master's.
        if not fed.IsUrlAllowed(targetUrl, targetDomain) then
            return nil, "target master url does not match its domain"
        end
    end
    if fed.IsBanned(targetDomain) then return nil, "you have defederated that server" end

    local identity = _G.MASTERSERVER_FULL_IDENTITY(user.Name)
    local nonce = hash.GenerateToken()
    local timestamp = os.time()
    local body = fed.JoinCanonical(identity, targetDomain, nonce, timestamp)
    local actionId = hash.GenerateToken()
    if not recordOutbound(actionId, user.Id, user.Name, targetDomain, body) then
        return nil, "failed to record voucher"
    end
    local signature = fed.SignAction(actionId, identity, targetDomain, body, timestamp)
    if blank(signature) then return nil, "failed to sign voucher" end
    return { actionId = actionId, identity = identity, body = body, signature = signature, timestamp = timestamp }
end

-- Runs on the slave's master. Confirms a voucher and returns the join identity, or nil, err, retry.
-- allowForeign gates identities from OTHER masters; our own users are always allowed.
function fed.VerifyFederatedJoin(identity, actionId, body, allowForeign, signature, timestamp)
    local username, domain = fed.ParseIdentity(identity)
    if not username then return nil, "malformed identity" end
    if blank(actionId) then return nil, "missing action id" end
    if fed.IsBanned(domain) then return nil, "that master server is defederated" end
    if not fed.IsLocalDomain(domain) and allowForeign == false then
        return nil, "this server only accepts logins from its own master server"
    end
    if fed.ActionSeen(actionId) then return nil, "voucher already used" end
    body = tostring(body or "")
    -- Older clients don't forward the envelope timestamp separately; the signed voucher body ends
    -- with it, so recover it there.
    timestamp = tonumber(timestamp) or tonumber(body:match("\n(%d+)$"))
    if not timestamp then return nil, "missing voucher timestamp", false end

    if fed.IsLocalDomain(domain) then
        -- Our own user: verify the voucher we recorded without an HTTP round-trip to ourselves.
        local out = fed.LookupOutbound(actionId)
        if not out then return nil, "unknown voucher", false end
        if tostring(out.ToIdentity):lower() ~= _G.MASTERSERVER_DOMAIN():lower() then
            return nil, "voucher not for this server", false
        end
        if _G.MASTERSERVER_FULL_IDENTITY(out.FromUsername):lower() ~= identity:lower() then
            return nil, "actor mismatch", false
        end
        if tostring(out.BodyHash or "") ~= hash.Sha256(body) then return nil, "body hash mismatch", false end
        local ts = tonumber(timestamp)
        if not ts or os.time() - ts > configSeconds("master.federation.voucher_ttl_secs", 120) then
            return nil, "stale voucher", false
        end
    else
        if not peerKnown(domain) then
            if not fed.AutoEnabled() then
                return nil, "that master server is not federated", false
            end
            fed.AutoAddPeer(domain, nil)
        end
        -- A peer's own vouchers pass the narrower AllowVouchers policy.
        if peerKnown(domain) and not fed.PeerAllows(domain, "AllowVouchers") then
            return nil, "that master server may not vouch for users here", false
        end
        local ok, err, retry = fed.VerifyRemoteActionFor(identity, actionId, body, _G.MASTERSERVER_DOMAIN(),
            signature, timestamp, configSeconds("master.federation.voucher_ttl_secs", 120))
        if not ok then return nil, err, retry == true end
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

local userCache, userCacheCount = {}, 0
local USER_CACHE_TTL = 60

function fed.ResolveUser(identifier)
    local username, domain = fed.ParseIdentity(identifier)
    if not username then username, domain = tostring(identifier), _G.MASTERSERVER_DOMAIN() end
    if fed.IsLocalDomain(domain) then return fed.LocalUserProfile(username) end
    if fed.IsBanned(domain) then return nil, "that master server is defederated" end

    local key = tostring(domain):lower() .. "/" .. tostring(username):lower()
    local cached = userCache[key]
    if cached and os.time() - cached.Time < USER_CACHE_TTL then return cached.Profile end

    local base = fed.ResolveBaseUrl(domain)
    if blank(base) then return nil, "peer address is not allowed" end
    local res, err = httpGet(base .. "/fed/v1/users/" .. _G.MASTERSERVER_URL_ENCODE(username), 4)
    if not res then return nil, err end
    if res.Status and res.Status >= 400 then return nil, "remote user not found" end
    local profile = parseJson(res.Body)
    if not profile then return nil, "invalid profile response" end
    if userCacheCount >= 256 then userCache, userCacheCount = {}, 0 end
    if userCache[key] == nil then userCacheCount = userCacheCount + 1 end
    userCache[key] = { Time = os.time(), Profile = profile }
    return profile
end

local function localUserRow(username)
    local m = core.GetMasterDatabase()
    return m and firstRow(m:QueryTyped("SELECT Id, Name FROM User WHERE Name = ? COLLATE NOCASE;", username))
end

-- Direct messages

function fed.UserBlocked(userId, identity)
    return firstRow(db():QueryTyped(
        "SELECT 1 FROM UserBlock WHERE UserId = ? AND BlockedIdentity = ? COLLATE NOCASE LIMIT 1;",
        userId, identity)) ~= nil
end

local function dmCanonical(toUsername, body)
    return table.concat({ "dm", tostring(toUsername):lower(), tostring(body) }, "\n")
end

-- subject is only kept for messages to this server's own accounts.
function fed.SendMessage(fromUserId, fromUsername, toIdentity, body, subject)
    local toUser, toDomain = fed.ParseIdentity(toIdentity)
    if not toUser then toUser, toDomain = tostring(toIdentity), _G.MASTERSERVER_DOMAIN() end
    if blank(body) then return false, "message body is empty" end
    body = tostring(body)
    local fromIdentity = _G.MASTERSERVER_FULL_IDENTITY(fromUsername)

    if fed.IsLocalDomain(toDomain) then
        local recipient = localUserRow(toUser)
        if not recipient then return false, "no such user on this server" end
        if fed.UserBlocked(recipient.Id, fromIdentity) then
            return false, "that user is not accepting messages from you"
        end
        db():QueryTyped(
            "INSERT INTO Message (FromIdentity, ToUserId, ToUsername, Body, Verified, Subject, FromUserId) VALUES (?, ?, ?, ?, 1, NULLIF(?, ''), ?);",
            fromIdentity, recipient.Id, recipient.Name, body, tostring(subject or ""), fromUserId)
        return true
    end
    if fed.PeerAllows(toDomain, "AllowMessaging") == false then
        return false, "that server's users are not accepting messages here"
    end

    local actionId = hash.GenerateToken()
    local canonical = dmCanonical(toUser, body)
    if not recordOutbound(actionId, fromUserId, fromUsername,
            _G.MASTERSERVER_FULL_IDENTITY(toUser, toDomain), canonical) then
        return false, "failed to record outbound message"
    end
    if not fed.QueueOutbound(toDomain, "/fed/v1/inbox", actionId, fromIdentity, canonical,
            { From = fromIdentity, To = toUser, Body = body }) then
        return false, "failed to queue message"
    end
    return true
end

function fed.ReceiveMessage(from, toUsername, body, actionId, signature, timestamp)
    if not fed.ParseIdentity(from) then return false, "malformed sender identity", false end
    if blank(actionId) then return false, "missing action id", false end
    if blank(toUsername) then return false, "missing recipient", false end
    body = tostring(body or "")

    local recipient = localUserRow(toUsername)
    if not recipient then return false, "no such user on this server", false end
    if fed.UserBlocked(recipient.Id, from) then return false, "recipient has blocked that identity", false end
    if fed.ActionSeen(actionId) or firstRow(db():QueryTyped("SELECT 1 FROM Message WHERE ActionId = ? LIMIT 1;", actionId)) then
        return false, "duplicate message", false
    end
    local _, domain = fed.ParseIdentity(from)
    if peerKnown(domain) and not fed.PeerAllows(domain, "AllowMessaging") then
        return false, "that server may not use messaging here", false
    end

    local ok, err, retry = fed.VerifyRemoteAction(from, actionId, dmCanonical(toUsername, body), signature, timestamp)
    if not ok then return false, err, retry end

    db():QueryTyped(
        "INSERT INTO Message (FromIdentity, ToUserId, ToUsername, Body, ActionId, Verified) VALUES (?, ?, ?, ?, ?, 1);",
        from, recipient.Id, recipient.Name, body, actionId)
    fed.MarkActionSeen(actionId, "dm")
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
    if not fed.PeerAllows(toDomain, "AllowMessaging") then
        return nil, "that server's users are not accepting friend actions here"
    end
    local m = core.GetMasterDatabase()
    local sender = m and firstRow(m:QueryTyped("SELECT Name, DisplayName FROM User WHERE Id = ?;", fromUserId))
    if not sender then return nil, "no such sender" end
    local fromIdentity = _G.MASTERSERVER_FULL_IDENTITY(sender.Name)
    local displayName = tostring(sender.DisplayName or sender.Name)
    local actionId = hash.GenerateToken()
    local body = friendCanonical(kind, toUser, displayName)
    if not fed.QueueOutbound(toDomain, "/fed/v1/friends", actionId, fromIdentity, body, {
        From = fromIdentity, To = toUser, Kind = kind, DisplayName = displayName,
    }) then
        return nil, "failed to queue friend action"
    end
    -- The delivery is asynchronous now, so report the state the local side is about to use. The
    -- remote side applies the same action when the queue drains.
    return kind == "accept" and "friends" or (kind == "remove" and "none" or "outgoing")
end

function fed.ReceiveFriendAction(from, toUsername, kind, displayName, actionId, signature, timestamp)
    if not fed.ParseIdentity(from) then return nil, "malformed sender identity", false end
    if blank(actionId) or blank(toUsername) then return nil, "missing action id or recipient", false end
    if fed.ActionSeen(actionId) then return nil, "duplicate action", false end
    local recipient = localUserRow(toUsername)
    if kind ~= "remove" and recipient and fed.UserBlocked(recipient.Id, from) then
        return nil, "recipient has blocked that identity", false
    end
    local _, domain = fed.ParseIdentity(from)
    if peerKnown(domain) and not fed.PeerAllows(domain, "AllowMessaging") then
        return nil, "that server may not send friend actions here", false
    end
    local ok, err, retry = fed.VerifyRemoteAction(from, actionId,
        friendCanonical(kind, toUsername, displayName), signature, timestamp)
    if not ok then return nil, err, retry end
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

local remotePresence, remotePresenceCount = {}, 0 -- "viewer|domain" -> { Time, ByName }

-- Presence by lowercased name@domain, for the remote identities given.
function fed.RemotePresence(viewerUserId, identities)
    local m = core.GetMasterDatabase()
    local viewer = m and firstRow(m:QueryTyped("SELECT Name FROM User WHERE Id = ?;", viewerUserId))
    if not viewer then return {} end
    local viewerIdentity = _G.MASTERSERVER_FULL_IDENTITY(viewer.Name)

    local byDomain = {}
    for _, identity in ipairs(identities) do
        local name, domain = fed.ParseIdentity(identity)
        if name and domain and not fed.IsLocalDomain(domain) and not fed.IsBanned(domain)
            and fed.PeerAllows(domain, "AllowFeed") then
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
            if remotePresenceCount >= 512 then remotePresence, remotePresenceCount = {}, 0 end
            cached = { Time = 0, ByName = {}, Inflight = false }
            remotePresence[key] = cached
            remotePresenceCount = remotePresenceCount + 1
        end
        if not cached.Inflight and os.time() - cached.Time > 30 and peerAvailable(domain) then
            cached.Inflight = true
            local actionId = hash.GenerateToken()
            local timestamp = os.time()
            local base = fed.ResolveBaseUrl(domain)
            if blank(base) then
                cached.Time = os.time()
                cached.Inflight = false
            else
                httpPostAsync(base .. "/fed/v1/presence", {
                    Viewer = viewerIdentity, Handles = names, ActionId = actionId, Timestamp = timestamp,
                    Signature = fed.SignAction(actionId, viewerIdentity, domain, presenceCanonical(names), timestamp),
                    PublicKey = _G.MASTERSERVER_PUBKEY, OriginBaseUrl = fed.SelfBaseUrl(),
                }, 3, function(res)
                    notePeerResult(domain, res ~= nil)
                    local reply = res and parseJson(res.Body)
                    cached.Time = os.time()
                    cached.ByName = (reply and type(reply.Presence) == "table") and reply.Presence or {}
                    cached.Inflight = false
                end)
            end
        end
        for name, now in pairs(cached.ByName) do
            out[tostring(name):lower() .. "@" .. domain] = now
        end
    end
    return out
end

function fed.AnswerPresence(viewer, handles, actionId, signature, timestamp)
    if not fed.ParseIdentity(viewer) then return nil, "malformed viewer identity", false end
    if type(handles) ~= "table" or #handles > 200 or blank(actionId) then return nil, "bad request", false end
    if fed.ActionSeen(actionId) then return nil, "duplicate action", false end
    local _, viewerDomain = fed.ParseIdentity(viewer)
    if peerKnown(viewerDomain) and not fed.PeerAllows(viewerDomain, "AllowFeed") then
        return nil, "that server may not query presence here", false
    end
    local ok, err, retry = fed.VerifyRemoteAction(viewer, actionId, presenceCanonical(handles), signature,
        timestamp, configSeconds("master.federation.presence_max_age_secs", 60))
    if not ok then return nil, err, retry end
    fed.MarkActionSeen(actionId, "presence")

    local m = core.GetMasterDatabase()
    local out = {}
    for _, handle in ipairs(handles) do
        local row = m and firstRow(m:QueryTyped("SELECT Id, Name FROM User WHERE Name = ? COLLATE NOCASE;", tostring(handle)))
        if row and not fed.UserBlocked(row.Id, viewer) and firstRow(db():QueryTyped(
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
    refreshPeerCache(peerServersCache, 15, "/fed/v1/servers", 4, function(peer, bodyText, list)
        for _, s in ipairs(asList(parseJson(bodyText))) do
            s.PeerDomain, s.PeerBaseUrl = peer.Domain, peer.BaseUrl
            list[#list + 1] = s
        end
    end, "AllowServers")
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
                PlaceHash    = g.PlaceHash,
                Players      = g.Players or 0,
                PlayerIds    = g.PlayerIds,
                Version      = node.Version,
                FirstSeen    = node.FirstSeen,
                LastSeen     = node.LastSeen,
            }
        end
    end
    table.sort(list, function(a, b) return (a.Updated or 0) > (b.Updated or 0) end)
    return list
end

local peerGamesCache = { time = 0, list = {}, inflight = false }

function fed.AggregatePeerGames()
    refreshPeerCache(peerGamesCache, 30, "/fed/v1/games", 4, function(peer, bodyText, list)
        for _, g in ipairs(asList(parseJson(bodyText))) do
            g.PeerDomain = peer.Domain
            list[#list + 1] = g
        end
    end, "AllowServers")
    return peerGamesCache.list
end

local peerIconCache, peerIconCount = {}, 0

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

    local base = fed.ResolveBaseUrl(domain)
    if blank(base) then return nil end
    local res = httpGet(base .. "/fed/v1/game-icon?hash=" .. iconHash, 4)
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
    if not fed.PeerAllows(peerDomain, "AllowForums") then
        return false, "that server does not accept federated forum posts"
    end

    local actionId = hash.GenerateToken()
    local canonical = fed.ForumCanonical(action)
    if not recordOutbound(actionId, fromUserId, fromUsername, "forum:" .. peerDomain, canonical) then
        return false, "failed to record outbound post"
    end

    local fromIdentity = _G.MASTERSERVER_FULL_IDENTITY(fromUsername)
    local payload = { From = fromIdentity, Type = action.Type, Content = action.Content }
    if action.Type == "thread" then
        payload.ForumId, payload.Subject = action.ForumId, action.Subject
    else
        payload.ThreadId = action.ThreadId
    end
    if not fed.QueueOutbound(peerDomain, "/fed/v1/forum-post", actionId, fromIdentity, canonical, payload) then
        return false, "failed to queue forum post"
    end
    return true
end

function fed.ReceiveForumPost(from, action, actionId, signature, timestamp)
    if not fed.ParseIdentity(from) then
        return false, "malformed sender identity", false
    end
    if blank(actionId) then
        return false, "missing action id", false
    end
    if fed.ActionSeen(actionId) then
        return false, "duplicate post", false
    end

    local m = core.GetMasterDatabase()
    if m == nil then
        return false, "no master database", false
    end

    local _, domain = fed.ParseIdentity(from)
    if peerKnown(domain) and not fed.PeerAllows(domain, "AllowForums") then
        return false, "that server may not post here", false
    end

    local ok, err = validateForumTarget(m, action)
    if not ok then
        return false, err, false
    end
    local retry
    ok, err, retry = fed.VerifyRemoteAction(from, actionId, fed.ForumCanonical(action), signature, timestamp)
    if not ok then
        return false, err, retry
    end

    local authorId = findOrCreateFederatedAuthor(m, from)
    if not authorId then
        return false, "could not record author", false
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
    refreshPeerCache(peerForumsCache, 30, "/fed/v1/forums", 4, function(peer, bodyText, list)
        local tree = parseJson(bodyText)
        if tree and tree.Categories then list[#list + 1] = { Peer = peer, Tree = tree } end
    end, "AllowForums")
    return peerForumsCache.list
end

local peerThreadCache, peerThreadCount = {}, 0

function fed.FetchPeerThread(peerDomain, threadId)
    if blank(peerDomain) or fed.IsBanned(peerDomain) or not fed.PeerAllows(peerDomain, "AllowForums") then
        return nil
    end
    threadId = tonumber(threadId) or 0
    local key = tostring(peerDomain):lower() .. ":" .. tostring(threadId)
    local cached = peerThreadCache[key]
    if cached and os.time() - cached.Time < 30 then return cached.Value end
    local base = fed.ResolveBaseUrl(peerDomain)
    if blank(base) then return nil end
    local res = httpGet(base .. "/fed/v1/forums?thread=" .. tostring(threadId), 4)
    local value = res and parseJson(res.Body)
    if peerThreadCount >= 256 then peerThreadCache, peerThreadCount = {}, 0 end
    if peerThreadCache[key] == nil then peerThreadCount = peerThreadCount + 1 end
    peerThreadCache[key] = { Time = os.time(), Value = value }
    return value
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

function fed.AggregateFeed(limit, viewerUserId)
    limit = tonumber(limit) or 50
    local list = {}
    local function keep(item)
        return viewerUserId == nil or not fed.UserBlocked(viewerUserId, item.AuthorIdentity)
    end
    for _, s in ipairs(fed.LocalStatuses(limit)) do
        local item = feedItem("local", s)
        if keep(item) then list[#list + 1] = item end
    end

    fed.GossipPeers()
    refreshPeerCache(feedPeerCache, 15, "/fed/v1/statuses", 4, function(peer, bodyText, peerList)
        local data = parseJson(bodyText)
        if data and type(data.Statuses) == "table" then
            for _, s in ipairs(data.Statuses) do peerList[#peerList + 1] = feedItem(peer.Domain, s) end
        end
    end, "AllowFeed")
    for _, s in ipairs(feedPeerCache.list) do
        if keep(s) then list[#list + 1] = s end
    end

    table.sort(list, function(a, b) return (tonumber(a.Created) or 0) > (tonumber(b.Created) or 0) end)
    local trimmed = {}
    for i = 1, math.min(#list, limit) do trimmed[i] = list[i] end
    return trimmed
end

local peerStatusThreadCache, peerStatusThreadCount = {}, 0

function fed.FetchPeerStatusThread(domain, statusId)
    if blank(domain) or fed.IsBanned(domain) or not fed.PeerAllows(domain, "AllowFeed") then
        return nil
    end
    statusId = tonumber(statusId) or 0
    local key = tostring(domain):lower() .. ":" .. tostring(statusId)
    local cached = peerStatusThreadCache[key]
    if cached and os.time() - cached.Time < 30 then return cached.Value end
    local base = fed.ResolveBaseUrl(domain)
    if blank(base) then return nil end
    local res = httpGet(base .. "/fed/v1/statuses?status=" .. tostring(statusId), 4)
    local value = res and parseJson(res.Body)
    if peerStatusThreadCount >= 256 then peerStatusThreadCache, peerStatusThreadCount = {}, 0 end
    if peerStatusThreadCache[key] == nil then peerStatusThreadCount = peerStatusThreadCount + 1 end
    peerStatusThreadCache[key] = { Time = os.time(), Value = value }
    return value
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
        local parent = firstRow(db():QueryTyped("SELECT AuthorIdentity FROM Status WHERE Id = ?;", parentStatusId))
        if not parent then
            return false, "that status doesn't exist"
        end
        local fromIdentity = _G.MASTERSERVER_FULL_IDENTITY(fromUsername)
        local localAuthor, authorDomain = fed.ParseIdentity(parent.AuthorIdentity)
        if localAuthor and authorDomain and fed.IsLocalDomain(authorDomain) then
            local authorRow = localUserRow(localAuthor)
            if authorRow and fed.UserBlocked(authorRow.Id, fromIdentity) then
                return false, "author has blocked you"
            end
        end
        db():QueryTyped("INSERT INTO Status (AuthorIdentity, Body, ParentId) VALUES (?, ?, ?);",
            fromIdentity, body, parentStatusId)
        return true
    end
    if not fed.PeerAllows(parentOrigin, "AllowFeed") then
        return false, "that server does not federate its feed"
    end

    local actionId = hash.GenerateToken()
    local canonical = statusReplyCanonical(parentStatusId, body)
    if not recordOutbound(actionId, fromUserId, fromUsername, "status:" .. parentOrigin, canonical) then
        return false, "failed to record outbound reply"
    end
    fed.AutoAddPeer(parentOrigin, nil)
    local fromIdentity = _G.MASTERSERVER_FULL_IDENTITY(fromUsername)
    if not fed.QueueOutbound(parentOrigin, "/fed/v1/status-reply", actionId, fromIdentity, canonical,
            { From = fromIdentity, ParentStatusId = parentStatusId, Body = body }) then
        return false, "failed to queue reply"
    end
    return true
end

function fed.ReceiveStatusReply(from, parentStatusId, body, actionId, signature, timestamp)
    if not fed.ParseIdentity(from) then return false, "malformed sender identity", false end
    if blank(actionId) then return false, "missing action id", false end
    if fed.ActionSeen(actionId) then return false, "duplicate reply", false end
    parentStatusId = tonumber(parentStatusId)
    if not parentStatusId then return false, "invalid parent status", false end
    if blank(body) then return false, "empty reply", false end
    body = tostring(body)

    local parent = firstRow(db():QueryTyped(
        "SELECT AuthorIdentity FROM Status WHERE Id = ?;", parentStatusId))
    if not parent then
        return false, "no such status", false
    end

    local _, domain = fed.ParseIdentity(from)
    if peerKnown(domain) and not fed.PeerAllows(domain, "AllowFeed") then
        return false, "that server may not reply to the feed here", false
    end

    local localAuthor, authorDomain = fed.ParseIdentity(parent.AuthorIdentity)
    if localAuthor and authorDomain and fed.IsLocalDomain(authorDomain) then
        local m = core.GetMasterDatabase()
        local authorRow = m and firstRow(m:QueryTyped("SELECT Id FROM User WHERE Name = ? COLLATE NOCASE;", localAuthor))
        if authorRow and fed.UserBlocked(authorRow.Id, from) then
            return false, "author has blocked that identity", false
        end
    end

    local ok, err, retry = fed.VerifyRemoteAction(from, actionId,
        statusReplyCanonical(parentStatusId, body), signature, timestamp)
    if not ok then return false, err, retry end

    db():QueryTyped("INSERT INTO Status (AuthorIdentity, Body, ParentId, ActionId) VALUES (?, ?, ?, ?);",
        from, body, parentStatusId, actionId)
    fed.MarkActionSeen(actionId, "status-reply")
    return true
end

local lastMaintenance = 0

function fed.MaintenanceSweep(force)
    local now = os.time()
    if not force and now - lastMaintenance < 300 then return end
    lastMaintenance = now
    local grace = configSeconds("master.federation.action_max_age_secs", 300) + 3600
    db():QueryTyped("DELETE FROM ReceivedAction WHERE ReceivedAt < unixepoch() - ?;", grace)
    db():QueryTyped("DELETE FROM OutboundMessage WHERE CreatedTimestamp < unixepoch() - ?;", grace)
    db():QueryTyped("DELETE FROM OutboundQueue WHERE CreatedTimestamp < unixepoch() - ?;", grace + 86400)
    local deadDays = configNumber("master.federation.prune_dead_days", 14)
    if deadDays > 0 then
        db():QueryTyped("DELETE FROM Peer WHERE Status <> 'banned' AND LastSeen < unixepoch() - ?;",
            math.floor(deadDays * 86400))
    end
end

function fed.Tick()
    fed.MaintenanceSweep()
    fed.DrainOutbound()
end

return fed
