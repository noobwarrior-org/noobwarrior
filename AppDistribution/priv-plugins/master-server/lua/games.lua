-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Master Server
-- File: games.lua
-- Description: Playable Workshop databases, matched to live hosts by root place hash.
-- Started by: Hattozo
-- Started on: 12/12/2026
-- ////////////////////////////////////////////////////////////////////////////////
local games = {}

local function fed() return _G.MASTERSERVER_FEDERATION end
local function db() return _G.MASTERSERVER_DB end

local function validHash(value)
    local h = tostring(value or ""):lower()
    if #h == 64 and h:match("^%x+$") then return h end
    return nil
end
games.ValidHash = validHash

function games.SubmissionPlaceHash(row)
    if row == nil then return nil end
    if row.PlaceHash ~= nil or tonumber(row.ServerOnly) == 1 then return validHash(row.PlaceHash) end
    local placeId = tonumber(row.PlaceId) or 0
    local fileHash = validHash(row.Hash)
    if tostring(row.Type or "") ~= "database" or placeId <= 0 or not fileHash then
        return nil
    end

    local file = SqlDb.new(_G.MASTERSERVER_PLUGINDATA .. "/submissions/" .. fileHash .. ".nwdb",
        "WorkshopPlaceHash", true)
    if file:Fail() then
        file:Close()
        return nil
    end
    local found = file:QueryTyped(
        "SELECT DataHash FROM AssetData WHERE Id = ? AND DataHash IS NOT NULL ORDER BY Version DESC LIMIT 1;",
        placeId)
    file:Close()

    local placeHash = validHash(type(found) == "table" and found[1] and found[1].DataHash) or ""
    db():QueryTyped("UPDATE WorkshopSubmission SET PlaceHash = ? WHERE Id = ? AND Hash = ?;",
        placeHash, tonumber(row.Id) or 0, fileHash)
    row.PlaceHash = placeHash
    return validHash(placeHash)
end

function games.LiveHostIndex()
    local index = {}
    local function add(g, peerDomain)
        local placeHash = validHash(g.PlaceHash)
        local placeId = tonumber(g.RootPlaceId) or 0
        local ip, port = tostring(g.EmulatorIp or ""), tonumber(g.EmulatorPort) or 0
        if not placeHash or placeId <= 0 or ip == "" or port <= 0 then return end
        local joinUrl = string.format("/join?emu=%s&port=%d&placeId=%d",
            _G.MASTERSERVER_URL_ENCODE(ip), port, placeId)
        if peerDomain then
            local base = fed().ResolveBaseUrl(peerDomain)
            if _G.MASTERSERVER_BLANK(base) then return end
            joinUrl = base .. joinUrl
        end
        local list = index[placeHash]
        if list == nil then list = {}; index[placeHash] = list end
        list[#list + 1] = {
            Name       = (not _G.MASTERSERVER_BLANK(g.EmulatorName)) and tostring(g.EmulatorName) or (ip .. ":" .. port),
            HostName   = tostring(g.HostName or ""),
            HostIdentity = tostring(g.HostIdentity or ""),
            PeerDomain = peerDomain,
            Players    = tonumber(g.Players) or 0,
            PlaceId    = placeId,
            Ip         = ip,
            Port       = port,
            PlayerIds  = (not peerDomain and type(g.PlayerIds) == "table") and g.PlayerIds or nil,
            Version    = g.Version and tostring(g.Version) or nil,
            FirstSeen  = tonumber(g.FirstSeen),
            JoinUrl    = joinUrl,
        }
    end
    for _, g in ipairs(fed().LocalGames() or {}) do add(g, nil) end
    for _, g in ipairs(fed().AggregatePeerGames() or {}) do
        if not _G.MASTERSERVER_BLANK(g.PeerDomain) then add(g, tostring(g.PeerDomain)) end
    end
    for _, list in pairs(index) do
        table.sort(list, function(a, b) return a.Players > b.Players end)
    end
    return index
end

function games.Slug(name)
    local slug = tostring(name or ""):gsub("[^%w]+", "-"):gsub("^%-+", ""):gsub("%-+$", "")
    return slug ~= "" and slug or "unnamed"
end

-- A local game's URL names its submission only when another local game shares the place.
local function pageQuery(game, ambiguous)
    if game.Remote then
        return string.format("origin=%s&submission=%d", _G.MASTERSERVER_URL_ENCODE(game.OriginDomain), game.Id)
    end
    return ambiguous and string.format("submission=%d", game.Id) or nil
end

local function setUrl(game, ambiguous)
    game.Query = pageQuery(game, ambiguous)
    game.Url = string.format("/games/%d/%s", game.PlaceId, games.Slug(game.Name)) ..
        (game.Query and ("?" .. game.Query) or "")
end

local function thumbnailUrl(id, origin, remote)
    if remote then
        return string.format("/v1/workshop/thumbnail?origin=%s&id=%d", _G.MASTERSERVER_URL_ENCODE(origin), id)
    end
    return string.format("/v1/workshop/thumbnail?id=%d", id)
end

local function toGame(item, remote)
    local id = tonumber(item.Id) or 0
    local placeId = tonumber(item.PlaceId) or 0
    if id <= 0 or placeId <= 0 or tostring(item.Type or "database") ~= "database" then return nil end
    local origin = remote and tostring(item.OriginDomain or "") or _G.MASTERSERVER_DOMAIN()
    if remote and origin == "" then return nil end
    local creator = remote and tostring(item.UploaderIdentity or origin)
        or _G.MASTERSERVER_RESOLVE_UPLOADER_NAME(item.UploaderId)
    local hasThumb = remote and item.HasThumbnail == true or (not remote and not _G.MASTERSERVER_BLANK(item.ThumbnailHash))
    local serverOnly = item.ServerOnly == true or tonumber(item.ServerOnly) == 1
    return {
        ServerOnly   = serverOnly,
        Id           = id,
        OriginDomain = origin,
        Remote       = remote,
        Name         = tostring(item.Name or "Untitled"),
        Description  = tostring(item.Description or ""),
        Creator      = creator,
        UploaderId   = tonumber(item.UploaderId) or 0,
        PlaceId      = placeId,
        PlaceHash    = remote and validHash(item.PlaceHash) or games.SubmissionPlaceHash(item),
        FileHash     = (not serverOnly) and validHash(item.Hash) or nil,
        SizeBytes    = tonumber(item.SizeBytes) or 0,
        Version      = tonumber(item.Version) or 1,
        EngineDate   = tonumber(item.EngineDate),
        MaxPlayers   = tonumber(item.MaxPlayers) or 16,
        Updated      = tonumber(item.UpdatedTimestamp) or tonumber(item.CreatedTimestamp) or 0,
        Created      = tonumber(item.CreatedTimestamp) or 0,
        HasThumbnail = hasThumb,
        ThumbnailUrl = hasThumb and thumbnailUrl(id, origin, remote)
            or (not serverOnly and string.format("/v1/workshop/game-image?id=%d%s&type=PlaceThumbnail&item=%d", id,
                remote and ("&origin=" .. _G.MASTERSERVER_URL_ENCODE(origin)) or "", placeId)) or nil,
        WorkshopUrl  = remote
            and string.format("/workshop?type=details&origin=%s&id=%d", _G.MASTERSERVER_URL_ENCODE(origin), id)
            or string.format("/workshop?type=details&id=%d", id),
    }
end

local function attachLive(game, index)
    local hosts = (game.PlaceHash and index[game.PlaceHash]) or {}
    local players = 0
    for _, h in ipairs(hosts) do players = players + h.Players end
    game.Servers = hosts
    game.ServerCount = #hosts
    game.Players = players
    return game
end

local LOCAL_COLUMNS = "SELECT Id, Name, Description, Type, SizeBytes, Hash, UploaderId, CreatedTimestamp, " ..
    "UpdatedTimestamp, ThumbnailHash, Version, EngineDate, PlaceId, MaxPlayers, PlaceHash, ServerOnly FROM WorkshopSubmission"

local function sharedPlaceIds()
    local shared = {}
    if db() == nil then return shared end
    local rows = db():QueryTyped("SELECT PlaceId FROM WorkshopSubmission WHERE Type = 'database' AND PlaceId > 0 " ..
        "GROUP BY PlaceId HAVING COUNT(*) > 1;")
    for _, r in ipairs(type(rows) == "table" and rows or {}) do shared[tonumber(r.PlaceId)] = true end
    return shared
end

function games.List(opts)
    opts = opts or {}
    local search = opts.Search
    if _G.MASTERSERVER_BLANK(search) then search = nil end
    local limit = math.max(1, math.min(tonumber(opts.Limit) or 500, 500))

    local out = {}
    if db() ~= nil then
        local sql = LOCAL_COLUMNS .. " WHERE Type = 'database' AND PlaceId > 0"
        local rows
        if search then
            local pattern = "%" .. tostring(search) .. "%"
            rows = db():QueryTyped(sql .. " AND (Name LIKE ? OR Description LIKE ?) ORDER BY UpdatedTimestamp DESC LIMIT 500;",
                pattern, pattern)
        else
            rows = db():QueryTyped(sql .. " ORDER BY UpdatedTimestamp DESC LIMIT 500;")
        end
        for _, row in ipairs(type(rows) == "table" and rows or {}) do
            local game = toGame(row, false)
            if game then out[#out + 1] = game end
        end
    end

    if opts.Federated ~= false then
        local seenFiles = {}
        for _, g in ipairs(out) do
            if g.FileHash then seenFiles[g.FileHash] = true end
        end
        for _, item in ipairs(fed().AggregatePeerWorkshop("database", search) or {}) do
            local game = toGame(item, true)
            if game and not (game.FileHash and seenFiles[game.FileHash]) then
                if game.FileHash then seenFiles[game.FileHash] = true end
                out[#out + 1] = game
            end
        end
    end

    local index, shared = games.LiveHostIndex(), sharedPlaceIds()
    for _, g in ipairs(out) do
        attachLive(g, index)
        setUrl(g, shared[g.PlaceId])
    end

    if opts.Sort == "new" then
        table.sort(out, function(a, b) return a.Created > b.Created end)
    else
        table.sort(out, function(a, b)
            if a.Players ~= b.Players then return a.Players > b.Players end
            if a.ServerCount ~= b.ServerCount then return a.ServerCount > b.ServerCount end
            return a.Updated > b.Updated
        end)
    end

    while #out > limit do out[#out] = nil end
    return out
end

function games.Get(id, origin)
    id = tonumber(id) or 0
    if id <= 0 then return nil end
    origin = tostring(origin or "")
    local remote = origin ~= "" and not fed().IsLocalDomain(origin)
    local game
    if remote then
        local item = fed().FetchPeerWorkshopItem(origin, id)
        if type(item) ~= "table" then return nil end
        item.OriginDomain = origin
        game = toGame(item, true)
    elseif db() ~= nil then
        game = toGame(_G.MASTERSERVER_FIRST_ROW(db():QueryTyped(LOCAL_COLUMNS .. " WHERE Id = ?;", id)) or {}, false)
    end
    if game == nil then return nil end
    setUrl(game, not game.Remote and sharedPlaceIds()[game.PlaceId])
    return attachLive(game, games.LiveHostIndex())
end

-- The game at /games/:placeId. Without a submission, the most recently updated local one.
function games.Resolve(placeId, submissionId, origin)
    placeId = tonumber(placeId) or 0
    if placeId <= 0 then return nil end
    local game
    if tonumber(submissionId) then
        game = games.Get(submissionId, origin)
    elseif db() ~= nil then
        local row = _G.MASTERSERVER_FIRST_ROW(db():QueryTyped(LOCAL_COLUMNS ..
            " WHERE Type = 'database' AND PlaceId = ? ORDER BY UpdatedTimestamp DESC LIMIT 1;", placeId))
        game = row and games.Get(row.Id) or nil
    end
    if game == nil or game.PlaceId ~= placeId then return nil end
    return game
end

local function submissionPath(game)
    return _G.MASTERSERVER_PLUGINDATA .. "/submissions/" .. tostring(game.FileHash) .. ".nwdb"
end

local function withSubmission(game, fn)
    if game.Remote or not game.FileHash then return nil end
    local file = EmuDb.new(submissionPath(game), false, true)
    local ok, result = false, nil
    if not file:Fail() then ok, result = pcall(fn, file) end
    file:Close()
    return ok and result or nil
end

local function text(v, limit)
    if v == nil then return nil end
    return tostring(v):sub(1, limit or 200)
end

local function rows(list, fields)
    local out = {}
    for _, r in ipairs(type(list) == "table" and list or {}) do
        if type(r) == "table" and tonumber(r.Id) and #out < 24 then
            local copy = { Id = tonumber(r.Id) }
            for name, kind in pairs(fields) do
                copy[name] = kind == "number" and tonumber(r[name]) or text(r[name], 1000)
            end
            out[#out + 1] = copy
        end
    end
    return out
end

-- Only known fields with the expected types, so a peer can't inject anything into the page.
function games.SanitizeView(raw, placeId)
    if type(raw) ~= "table" then return nil end
    local thumbs = {}
    for _, id in ipairs(type(raw.ThumbnailIds) == "table" and raw.ThumbnailIds or {}) do
        if tonumber(id) and #thumbs < 16 then thumbs[#thumbs + 1] = tonumber(id) end
    end
    return {
        PlaceId = placeId,
        Name = text(raw.Name),
        Description = text(raw.Description, 4000),
        Created = tonumber(raw.Created),
        Updated = tonumber(raw.Updated),
        UniverseId = tonumber(raw.UniverseId),
        CreatorName = text(raw.CreatorName),
        Favorites = tonumber(raw.Favorites) or 0,
        Likes = tonumber(raw.Likes) or 0,
        Dislikes = tonumber(raw.Dislikes) or 0,
        DataSize = tonumber(raw.DataSize),
        Visits = tonumber(raw.Visits) or 0,
        MaxPlayers = tonumber(raw.MaxPlayers) or 50,
        Genre = text(raw.Genre, 40),
        AllowedGear = text(raw.AllowedGear, 40),
        ThumbnailIds = thumbs,
        Badges = rows(raw.Badges, { Name = "text", Description = "text", Awarded = "number", Enabled = "number" }),
        Passes = rows(raw.Passes, { Name = "text", PriceInRobux = "number", IsForSale = "number" }),
        DevProducts = rows(raw.DevProducts, { Name = "text", CurrencyType = "number", Price = "number" }),
    }
end

function games.LocalView(game)
    return withSubmission(game, function(file)
        return require("plugin://http-base@noobwarrior.org/lua/game_view.lua").Gather(file, game.PlaceId)
    end)
end

-- The page data for a game: read from its .nwdb (or the peer's), named after its Workshop listing.
function games.View(game)
    local v
    if game.Remote then
        v = games.SanitizeView(fed().FetchPeerWorkshopGame(game.OriginDomain, game.Id), game.PlaceId)
    else
        v = games.LocalView(game)
    end
    v = v or { PlaceId = game.PlaceId, MaxPlayers = game.MaxPlayers, Created = game.Created, Updated = game.Updated }
    v.Name = game.Name
    if not game.Description:match("^%s*$") then v.Description = game.Description end
    v.DbFile, v.DbTitle = nil, nil
    return v
end

-- The live server a player should join: the fullest one with room, this master's hosts first.
function games.BestLiveHost(game)
    local best, bestScore
    for _, h in ipairs(game.Servers or {}) do
        if h.PlaceId == game.PlaceId and h.Players < (tonumber(game.MaxPlayers) or 16) then
            local score = h.Players * 2 + (h.PeerDomain and 0 or 1)
            if bestScore == nil or score > bestScore then best, bestScore = h, score end
        end
    end
    return best
end

-- A game the signed-in user's own emulator is advertising right now, for a server-only listing.
function games.FindOwnHostedGame(user, ip, port, placeId)
    if user == nil then return nil, "Log in to list a game." end
    ip, port, placeId = tostring(ip or ""), tonumber(port) or 0, tonumber(placeId) or 0
    _G.MASTERSERVER_SWEEP_EMU_GAMES()
    local node = _G.EMU_GAMES[ip .. ":" .. tostring(port)]
    if node == nil then
        for _, candidate in pairs(_G.EMU_GAMES) do
            if tostring(candidate.Ip or ""):lower() == ip:lower() and tonumber(candidate.Port) == port then
                node = candidate
                break
            end
        end
    end
    if node == nil then return nil, "That server isn't listing any games right now." end
    if tostring(node.HostIdentity or ""):lower() ~= _G.MASTERSERVER_FULL_IDENTITY(user.Name):lower() then
        return nil, "Only the account that server is signed in to can list its games."
    end
    local entry
    for _, g in ipairs(node.Games or {}) do
        if tonumber(g.RootPlaceId) == placeId then entry = g end
    end
    local placeHash = entry and validHash(entry.PlaceHash)
    if placeHash == nil then
        return nil, "That server isn't hosting this game, or is running a version of noobWarrior too old to identify it."
    end
    local taken = _G.MASTERSERVER_FIRST_ROW(db():QueryTyped(
        "SELECT Id, ServerOnly, UploaderId FROM WorkshopSubmission WHERE PlaceHash = ? LIMIT 1;", placeHash))
    if taken and not (tonumber(taken.ServerOnly) == 1 and tonumber(taken.UploaderId) == tonumber(user.Id)) then
        return nil, "This game is already on Games."
    end
    local existingRow = _G.MASTERSERVER_FIRST_ROW(db():QueryTyped(
        "SELECT Id, Name, Description, MaxPlayers FROM WorkshopSubmission " ..
        "WHERE UploaderId = ? AND PlaceId = ? AND ServerOnly = 1 ORDER BY UpdatedTimestamp DESC LIMIT 1;", user.Id, placeId))
    local existing = existingRow and {
        Id = tonumber(existingRow.Id),
        Name = tostring(existingRow.Name or ""),
        Url = string.format("/games/%d/%s?submission=%d", placeId, games.Slug(existingRow.Name), tonumber(existingRow.Id)),
    }
    return {
        Ip = ip, Port = port, PlaceId = placeId, PlaceHash = placeHash, IconHash = entry.IconHash,
        Name = existingRow and tostring(existingRow.Name or "") or tostring(entry.Name or ""),
        Description = existingRow and tostring(existingRow.Description or "") or "",
        MaxPlayers = existingRow and tonumber(existingRow.MaxPlayers) or 16,
        Existing = existing,
    }
end

local function saveIconAsThumbnail(id, iconHash)
    local bytes = iconHash and _G.EMU_GAME_ICONS[iconHash]
    local iconType = bytes and _G.MASTERSERVER_ICON_TYPE(bytes)
    local vfs = url.GetVfs(_G.MASTERSERVER_PLUGINDATA .. "/")
    if not iconType or vfs == nil then return end
    local digest = hash.Sha256(bytes)
    if vfs:WriteFile("/master/thumbnails/" .. digest, bytes) then
        db():QueryTyped("UPDATE WorkshopSubmission SET ThumbnailHash = ?, ThumbnailMime = ? WHERE Id = ?;",
            digest, iconType.mime, id)
    end
end

function games.SaveServerOnly(user, form)
    local hosted, err = games.FindOwnHostedGame(user, form.emu, form.port, form.place)
    if hosted == nil then return nil, err end
    local name = tostring(form.name or ""):gsub("^%s+", ""):gsub("%s+$", ""):sub(1, 100)
    if name == "" then return nil, "Give your game a name." end
    local description = tostring(form.description or ""):sub(1, 4000)
    local maxPlayers = math.max(1, math.min(200, math.floor(tonumber(form.maxPlayers) or 16)))
    local id
    if hosted.Existing then
        id = hosted.Existing.Id
        db():QueryTyped("UPDATE WorkshopSubmission SET Name = ?, Description = ?, MaxPlayers = ?, PlaceHash = ?, " ..
            "Version = Version + 1, UpdatedTimestamp = unixepoch() WHERE Id = ?;",
            name, description, maxPlayers, hosted.PlaceHash, id)
    else
        if db():QueryTyped("INSERT INTO WorkshopSubmission (UploaderId, Name, Description, Type, SizeBytes, Hash, Version, " ..
            "PlaceId, MaxPlayers, PlaceHash, ServerOnly, UpdatedTimestamp) VALUES (?, ?, ?, 'database', 0, '', 1, ?, ?, ?, 1, unixepoch());",
            user.Id, name, description, hosted.PlaceId, maxPlayers, hosted.PlaceHash) == false then
            return nil, "Could not save the listing."
        end
        local row = _G.MASTERSERVER_FIRST_ROW(db():Query("SELECT last_insert_rowid() AS Id;"))
        id = row and tonumber(row.Id)
        if id then saveIconAsThumbnail(id, hosted.IconHash) end
    end
    if not id then return nil, "Could not save the listing." end
    return string.format("/games/%d/%s?submission=%d", hosted.PlaceId, games.Slug(name), id)
end

local IMAGE_TYPES = { "Asset", "Badge", "Pass", "DevProduct", "Universe", "PlaceThumbnail" }

function games.Image(id, origin, kind, itemId)
    local itemType
    for _, name in ipairs(IMAGE_TYPES) do
        if name == kind then itemType = ItemType[name] or ItemType.Asset end
    end
    id, itemId = tonumber(id), tonumber(itemId)
    if itemType == nil or id == nil or itemId == nil then return nil end
    origin = tostring(origin or "")
    if origin ~= "" and not fed().IsLocalDomain(origin) then
        return fed().PeerWorkshopGameImage(origin, id, kind, itemId)
    end
    if db() == nil then return nil end
    local row = _G.MASTERSERVER_FIRST_ROW(db():QueryTyped(
        "SELECT Hash FROM WorkshopSubmission WHERE Id = ? AND Type = 'database';", id))
    if row == nil then return nil end
    local bytes = withSubmission({ FileHash = validHash(row.Hash) }, function(file)
        if kind == "PlaceThumbnail" then
            local thumb = _G.MASTERSERVER_FIRST_ROW(file:QueryTyped(
                'SELECT Thumbnail FROM "AssetPlaceThumbnail" WHERE Id = ? LIMIT 1;', itemId))
            local first = thumb and tonumber(thumb.Thumbnail)
            local data = first and file:RetrieveImageData(ItemType.Asset, first) or ""
            if #data > 0 then return data end
        end
        return file:RetrieveImageData(itemType, itemId)
    end)
    return (bytes and #bytes > 0) and bytes or nil
end

return games
