-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: HTTP Server Base
-- File: lua/game_view.lua
-- Description: Reads a place's game page data out of an EmuDb as plain values.
-- Started by: Hattozo
-- Started on: 12/12/2026
-- ////////////////////////////////////////////////////////////////////////////////
local view = {}

local GENRES = {
    [0] = "All", [1] = "Building", [2] = "Horror", [3] = "Town and City",
    [4] = "Military", [5] = "Comedy", [6] = "Medieval", [7] = "Adventure",
    [8] = "Sci-Fi", [9] = "Naval", [10] = "FPS", [11] = "RPG",
    [12] = "Sports", [13] = "Fighting", [14] = "Western", [15] = "All",
}

local GEAR_PERMISSIONS = {
    [0] = "None",
    [1] = "All Genres",
    [2] = "Matching Genre",
}

local function firstRow(rows)
    return type(rows) == "table" and rows[1] or nil
end

local function lookup(db, dbm, itemType, sql, id)
    local row = firstRow(db:QueryTyped(sql, id))
    if not row and dbm then
        local other = dbm:GetFirstDbWhereItemExists(itemType, id)
        if other then row = firstRow(other:QueryTyped(sql, id)) end
    end
    return row
end

-- dbm is optional: with it, creators missing from db are looked up in the other mounted databases.
function view.Gather(db, placeId, dbm)
    placeId = tonumber(placeId)
    if db == nil or placeId == nil then return nil end
    local place = firstRow(db:QueryTyped('SELECT * FROM "Asset" WHERE Id = ? LIMIT 1;', placeId))
    if place == nil then return nil end

    local v = {
        PlaceId = placeId,
        Name = (place.Name and not tostring(place.Name):match("^%s*$")) and tostring(place.Name) or ("Place #" .. tostring(placeId)),
        Created = tonumber(place.Created),
        Updated = tonumber(place.Updated),
        DbFile = db:GetFileName(),
        DbTitle = db:GetTitle(),
    }
    if v.DbTitle == nil or v.DbTitle:match("^%s*$") then v.DbTitle = v.DbFile end

    local universeId = db:GetUniverseIdForPlace(placeId)
    if (universeId == nil or universeId <= 0) and dbm then
        universeId = dbm:GetUniverseIdForPlace(placeId)
    end
    local universe, universeMisc
    if universeId and universeId > 0 then
        v.UniverseId = universeId
        universe = firstRow(db:QueryTyped('SELECT * FROM "Universe" WHERE Id = ? LIMIT 1;', universeId))
        universeMisc = firstRow(db:QueryTyped('SELECT * FROM "UniverseMisc" WHERE Id = ? LIMIT 1;', universeId))
    end

    local creatorUserId = tonumber(place.UserId or (universe and universe.UserId))
    local creatorGroupId = tonumber(place.GroupId or (universe and universe.GroupId))
    if creatorUserId and creatorUserId > 0 then
        local u = lookup(db, dbm, ItemType.User, "SELECT Name, DisplayName FROM User WHERE Id = ? LIMIT 1;", creatorUserId)
        v.CreatorName = (u and (u.Name or u.DisplayName)) or ("User #" .. tostring(creatorUserId))
        v.CreatorUserId = creatorUserId
    elseif creatorGroupId and creatorGroupId > 0 then
        local g = lookup(db, dbm, ItemType.Group, 'SELECT Name FROM "Group" WHERE Id = ? LIMIT 1;', creatorGroupId)
        v.CreatorName = (g and g.Name) or ("Group #" .. tostring(creatorGroupId))
        v.CreatorGroupId = creatorGroupId
    end

    local attrs = firstRow(db:QueryTyped('SELECT * FROM "AssetPlaceAttributes" WHERE Id = ? LIMIT 1;', placeId))
    local historical = firstRow(db:QueryTyped('SELECT * FROM "AssetHistorical" WHERE Id = ? LIMIT 1;', placeId))
    v.Favorites = (historical and tonumber(historical.Favorites)) or 0
    v.Likes = (historical and tonumber(historical.Likes)) or 0
    v.Dislikes = (historical and tonumber(historical.Dislikes)) or 0

    local blob = firstRow(db:QueryTyped([[
        SELECT LENGTH(b.Blob) AS sz
        FROM AssetData d
        INNER JOIN BlobStorage b ON b.Hash = d.DataHash
        WHERE d.Id = ?
        ORDER BY d.Version DESC LIMIT 1;
    ]], placeId))
    if blob and tonumber(blob.sz) and tonumber(blob.sz) > 0 then
        v.DataSize = tonumber(blob.sz)
    end

    v.ThumbnailIds = {}
    for _, t in ipairs(db:QueryTyped('SELECT Thumbnail FROM "AssetPlaceThumbnail" WHERE Id = ?;', placeId) or {}) do
        if tonumber(t.Thumbnail) then v.ThumbnailIds[#v.ThumbnailIds + 1] = tonumber(t.Thumbnail) end
    end

    v.Badges, v.Passes, v.DevProducts = {}, {}, {}
    if universeId and universeId > 0 then
        v.Badges = db:QueryTyped('SELECT Id, Name, Description, Awarded, Enabled FROM "Badge" WHERE UniverseId = ? ORDER BY Id DESC LIMIT 24;', universeId) or {}
        v.Passes = db:QueryTyped('SELECT Id, Name, PriceInRobux, IsForSale FROM "Pass" WHERE UniverseId = ? ORDER BY Id DESC LIMIT 24;', universeId) or {}
        v.DevProducts = db:QueryTyped('SELECT Id, Name, CurrencyType, Price FROM "DevProduct" WHERE UniverseId = ? ORDER BY Id DESC LIMIT 24;', universeId) or {}
    end

    v.Description = place.Description
    if (v.Description == nil or tostring(v.Description):match("^%s*$")) and universe then
        v.Description = universe.Description
    end
    v.Description = v.Description and tostring(v.Description) or nil
    v.Visits = (universe and tonumber(universe.Visits)) or 0
    v.MaxPlayers = (attrs and tonumber(attrs.MaxPlayers) and tonumber(attrs.MaxPlayers) > 0) and tonumber(attrs.MaxPlayers) or 50
    v.Genre = (universeMisc and tonumber(universeMisc.Genre) and GENRES[tonumber(universeMisc.Genre)]) or "All"
    v.AllowedGear = (attrs and tonumber(attrs.GearGenrePermission) and GEAR_PERMISSIONS[tonumber(attrs.GearGenrePermission)]) or "None"
    return v
end

return view
