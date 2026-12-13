-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Master Server
-- File: workshop_scan.lua
-- Description: Reads an uploaded workshop file to fill in its name, type, place and date.
-- Started by: Hattozo
-- Started on: 12/13/2026
-- ////////////////////////////////////////////////////////////////////////////////
local scan = {}

local SQLITE_MAGIC = "SQLite format 3\0"
local DEFAULT_TITLES = { [""] = true, ["untitled"] = true }
local DEFAULT_DESCRIPTIONS = { [""] = true, ["no description available."] = true }

local B64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
local B64_INDEX = {}
for i = 1, #B64 do B64_INDEX[B64:byte(i)] = i - 1 end

local function base64Decode(s)
    s = tostring(s or ""):gsub("[^%w%+/]", "")
    local out, bits, count = {}, 0, 0
    for i = 1, #s do
        bits = bits * 64 + B64_INDEX[s:byte(i)]
        count = count + 6
        if count >= 8 then
            count = count - 8
            local byte = math.floor(bits / 2 ^ count)
            out[#out + 1] = string.char(byte)
            bits = bits - byte * 2 ^ count
        end
    end
    return table.concat(out)
end

local function base64Encode(s)
    local out = {}
    for i = 1, #s, 3 do
        local a, b, c = s:byte(i, i + 2)
        local n = a * 65536 + (b or 0) * 256 + (c or 0)
        local d1, d2 = math.floor(n / 262144), math.floor(n / 4096) % 64
        local d3, d4 = math.floor(n / 64) % 64, n % 64
        out[#out + 1] = B64:sub(d1 + 1, d1 + 1) .. B64:sub(d2 + 1, d2 + 1)
            .. (b and B64:sub(d3 + 1, d3 + 1) or "=") .. (c and B64:sub(d4 + 1, d4 + 1) or "=")
    end
    return table.concat(out)
end

local function trim(s)
    return (tostring(s or ""):gsub("^%s+", ""):gsub("%s+$", ""))
end

local function first(rows)
    return type(rows) == "table" and rows[1] or nil
end

local function imageMime(bytes)
    if bytes:sub(1, 8) == "\137PNG\r\n\26\n" then return "image/png" end
    if bytes:sub(1, 3) == "\255\216\255" then return "image/jpeg" end
    if bytes:sub(1, 4) == "GIF8" then return "image/gif" end
    if bytes:sub(1, 4) == "RIFF" and bytes:sub(9, 12) == "WEBP" then return "image/webp" end
    return nil
end

local function dayStamp(ts)
    ts = tonumber(ts)
    if not ts or ts < 86400 then return nil end
    return ts - ts % 86400
end

local function baseName(filename)
    local name = tostring(filename or ""):gsub("^.*[/\\]", ""):gsub("%.[^%.]*$", ""):gsub("[_%-]+", " ")
    return trim(name)
end

local function hasTable(db, name)
    return first(db:QueryTyped("SELECT 1 AS Found FROM sqlite_master WHERE type = 'table' AND name = ?;", name)) ~= nil
end

local function scanDatabase(db, result)
    local meta = {}
    for _, r in ipairs(db:Query("SELECT Key, Value FROM Meta;") or {}) do
        meta[tostring(r.Key)] = r.Value
    end
    local title = trim(meta.Title)
    if not DEFAULT_TITLES[title:lower()] then result.Name = title end
    local desc = trim(meta.Description)
    if not DEFAULT_DESCRIPTIONS[desc:lower()] then result.Description = desc end
    local author = trim(meta.Author)
    if author ~= "" and author ~= "N/A" then result.Author = author end
    if trim(meta.Version) ~= "" then result.DatabaseVersion = trim(meta.Version) end

    local icon = (type(meta.Icon) == "string" and #meta.Icon <= 6 * 1024 * 1024) and base64Decode(meta.Icon) or ""
    if #icon > 0 and imageMime(icon) then
        result.Icon, result.IconMime = icon, imageMime(icon)
    end

    local places = db:Query(
        "SELECT a.Id, a.Name, a.Description, a.Created, a.Updated FROM Asset a " ..
        "WHERE a.Type = 9 AND EXISTS (SELECT 1 FROM AssetData d WHERE d.Id = a.Id AND d.DataHash IS NOT NULL) " ..
        "ORDER BY a.Id LIMIT 50;") or {}
    local byId = {}
    result.Places = {}
    for _, p in ipairs(places) do
        local id = tonumber(p.Id)
        if id then
            byId[id] = p
            result.Places[#result.Places + 1] = { Id = id, Name = tostring(p.Name or ("Place " .. id)) }
        end
    end

    local universe = hasTable(db, "Universe") and first(db:Query(
        "SELECT Name, Description, StartPlaceId FROM Universe WHERE StartPlaceId IS NOT NULL " ..
        "ORDER BY COALESCE(Visits, 0) DESC, Id LIMIT 1;")) or nil
    local root = universe and byId[tonumber(universe.StartPlaceId)] or places[1]
    if root then
        result.PlaceId = tonumber(root.Id)
        result.PlaceName = tostring(root.Name or "")
        result.EngineDate = dayStamp(root.Updated) or dayStamp(root.Created)
    end

    if result.Name == nil then
        local candidate = universe and trim(universe.Name) or ""
        if candidate == "" and root then candidate = trim(root.Name) end
        if candidate ~= "" then result.Name = candidate end
    end
    if result.Description == nil then
        local candidate = universe and trim(universe.Description) or ""
        if candidate == "" and root then candidate = trim(root.Description) end
        if candidate ~= "" then result.Description = candidate end
    end

    result.Detected.Name = result.Name ~= nil
    result.Detected.Description = result.Description ~= nil
    result.Detected.PlaceId = result.PlaceId ~= nil
    result.Detected.EngineDate = result.EngineDate ~= nil
    result.Detected.Icon = result.Icon ~= nil

    local counts = first(db:Query("SELECT COUNT(*) AS N FROM Asset;"))
    result.AssetCount = counts and tonumber(counts.N) or 0
end

local function manifestField(source, key)
    local value = source:match(key .. "%s*=%s*\"([^\"\n]*)\"") or source:match(key .. "%s*=%s*'([^'\n]*)'")
    return value and trim(value) or nil
end

local function scanPlugin(archiveUrl, result)
    local manifest = core.ReadArchiveFile(archiveUrl, "manifest.luau", 65536)
        or core.ReadArchiveFile(archiveUrl, "manifest.lua", 65536)
    if manifest == nil then
        result.Warning = "This archive has no manifest at its root, so noobWarrior won't load it as a plugin."
        return
    end
    result.Name = manifestField(manifest, "title")
    result.Description = manifestField(manifest, "description")
    result.Identifier = manifestField(manifest, "identifier")
    result.PluginVersion = manifestField(manifest, "version")
    result.Detected.Name = result.Name ~= nil and result.Name ~= ""
    result.Detected.Description = result.Description ~= nil and result.Description ~= ""
    local iconPath = manifestField(manifest, "icon")
    if iconPath and not iconPath:find("..", 1, true) then
        local icon = core.ReadArchiveFile(archiveUrl, iconPath, 4 * 1024 * 1024)
        if icon and imageMime(icon) then
            result.Icon, result.IconMime = icon, imageMime(icon)
            result.Detected.Icon = true
        end
    end
end

-- path is a data:// URL to the stored file. Returns a table; Type is nil when the file isn't recognized.
function scan.Run(path, filename, magic)
    local result = { Detected = {} }
    if magic:sub(1, 4) == "PK\3\4" then
        result.Type = "plugin"
        scanPlugin(path, result)
    elseif magic:sub(1, 16) == SQLITE_MAGIC then
        local db = SqlDb.new(path, "WorkshopScan", true)
        local ok, err = pcall(function()
            if db:Fail() then
                error("it couldn't be opened")
            elseif hasTable(db, "sqlar") then
                result.Type = "plugin"
            elseif hasTable(db, "Meta") and hasTable(db, "Asset") then
                result.Type = "database"
                scanDatabase(db, result)
            end
        end)
        db:Close()
        if not ok then
            print("[workshop] scanning " .. tostring(filename) .. " failed: " .. tostring(err))
        elseif result.Type == "plugin" then
            scanPlugin(path, result)
        end
    end
    result.Detected.Type = result.Type ~= nil
    if result.Name == nil or result.Name == "" then
        local fallback = baseName(filename)
        result.Name = fallback ~= "" and fallback or nil
    end
    if result.Name and #result.Name > 64 then result.Name = result.Name:sub(1, 64) end
    if result.Description and #result.Description > 4096 then result.Description = result.Description:sub(1, 4096) end
    return result
end

local SUBMISSIONS_FOLDER = "data/master/submissions"

local function isGameDatabase(path)
    local db = SqlDb.new(path, "WorkshopSniff", true)
    local ok = not db:Fail() and hasTable(db, "Meta") and hasTable(db, "Asset") and not hasTable(db, "sqlar")
    db:Close()
    return ok
end

-- Joins the chunks, stores the file under its hash and scans it once. A game database first has its
-- private data stripped on a worker thread. Returns "ready", "pending", or nil and a message.
function scan.Prepare(up)
    if up.Digest then return "ready" end
    if up.PrepareError then return nil, up.PrepareError end
    if up.Preparing then
        up.LastActivity = os.time()
        return "pending"
    end
    if up.ReceivedBytes == 0 then return nil, "No data was uploaded" end
    if up.ExpectedBytes > 0 and up.ReceivedBytes ~= up.ExpectedBytes then
        return nil, string.format("Incomplete upload: expected %d bytes but received %d", up.ExpectedBytes, up.ReceivedBytes)
    end
    local vfs = url.GetVfs(_G.MASTERSERVER_PLUGINDATA .. "/")
    if vfs == nil then return nil, "Submission storage is unavailable" end

    local data = table.concat(up.Chunks)
    up.Chunks = nil
    local magic = data:sub(1, 16)

    if magic == SQLITE_MAGIC then
        local tempName = "tmp-" .. tostring(up.Token) .. ".nwdb"
        if not vfs:WriteFile("/master/submissions/" .. tempName, data) then
            return nil, "Failed to write submission to storage"
        end
        local tempUrl = _G.MASTERSERVER_PLUGINDATA .. "/submissions/" .. tempName
        if isGameDatabase(tempUrl) then
            data = nil
            up.TempName = tempName
            up.Preparing = true
            core.StripWorkshopDatabaseAsync(tempUrl, function(ok, digest, removed, err)
                up.Preparing = false
                up.LastActivity = os.time()
                if _G.WORKSHOP_UPLOADS == nil or _G.WORKSHOP_UPLOADS[up.Token] ~= up then
                    up.TempName = nil
                    core.DeleteFiles("data", { SUBMISSIONS_FOLDER .. "/" .. tempName })
                    return
                end
                if not ok then
                    up.PrepareError = "The database couldn't be cleaned of private data: " .. tostring(err)
                    core.DeleteFiles("data", { SUBMISSIONS_FOLDER .. "/" .. tempName })
                    return
                end
                local final = digest .. ".nwdb"
                if core.StatFile("data", SUBMISSIONS_FOLDER .. "/" .. final) then
                    core.DeleteFiles("data", { SUBMISSIONS_FOLDER .. "/" .. tempName })
                elseif not core.RenameFile("data", SUBMISSIONS_FOLDER .. "/" .. tempName, final) then
                    up.PrepareError = "Failed to store the cleaned database"
                    return
                end
                up.TempName = nil
                local stat = core.StatFile("data", SUBMISSIONS_FOLDER .. "/" .. final)
                up.StoredBytes = stat and tonumber(stat.Size) or up.ReceivedBytes
                up.Digest = digest
                up.Scan = scan.Run(_G.MASTERSERVER_PLUGINDATA .. "/submissions/" .. final, up.Filename, magic)
                up.Scan.Stripped = removed
            end)
            return "pending"
        end
        core.DeleteFiles("data", { SUBMISSIONS_FOLDER .. "/" .. tempName })
    end

    return scan.Store(up, vfs, hash.Sha256(data), data, magic)
end

function scan.Store(up, vfs, digest, data, magic)
    local storedPath = "/master/submissions/" .. digest .. ".nwdb"
    if not vfs:EntryExists(storedPath) and (data == nil or not vfs:WriteFile(storedPath, data)) then
        return nil, "Failed to write submission to storage"
    end
    up.Digest = digest
    up.StoredBytes = up.ReceivedBytes
    up.Scan = scan.Run(_G.MASTERSERVER_PLUGINDATA .. "/submissions/" .. digest .. ".nwdb", up.Filename, magic)
    return "ready"
end

-- Drops a stored file that an abandoned upload left behind.
function scan.Discard(up)
    if up.TempName and not up.Preparing then
        core.DeleteFiles("data", { SUBMISSIONS_FOLDER .. "/" .. up.TempName })
        up.TempName = nil
    end
    if not up.Digest or _G.MASTERSERVER_DB == nil then return end
    for _, other in pairs(_G.WORKSHOP_UPLOADS or {}) do
        if other ~= up and other.Digest == up.Digest then return end
    end
    local used = first(_G.MASTERSERVER_DB:QueryTyped("SELECT 1 AS Found FROM WorkshopSubmission WHERE Hash = ? LIMIT 1;", up.Digest))
    if used then return end
    local vfs = url.GetVfs(_G.MASTERSERVER_PLUGINDATA .. "/")
    local path = "/master/submissions/" .. up.Digest .. ".nwdb"
    if vfs and vfs:EntryExists(path) then vfs:DeleteEntry(path) end
end

local storedCache, storedCount = {}, 0

-- Scans a submission's stored file again, to know which fields it decides. Cached by hash.
function scan.Stored(fileHash, filename)
    fileHash = tostring(fileHash or ""):lower()
    if not fileHash:match("^[0-9a-f]+$") or #fileHash ~= 64 then return { Detected = {} } end
    if storedCache[fileHash] then return storedCache[fileHash] end
    local vfs = url.GetVfs(_G.MASTERSERVER_PLUGINDATA .. "/")
    local path = "/master/submissions/" .. fileHash .. ".nwdb"
    if vfs == nil or not vfs:EntryExists(path) then return { Detected = {} } end
    local handle = vfs:OpenHandle(path)
    local magic = ""
    if handle then
        local _, chunk = vfs:ReadHandleChunkString(handle, 16)
        magic = chunk or ""
    end
    if handle then vfs:CloseHandle(handle) end
    local result = scan.Run(_G.MASTERSERVER_PLUGINDATA .. "/submissions/" .. fileHash .. ".nwdb", filename, magic)
    if storedCount >= 64 then storedCache, storedCount = {}, 0 end
    storedCache[fileHash] = result
    storedCount = storedCount + 1
    return result
end

-- Overwrites the fields the file decides. target uses Name/Description/Type/PlaceId/EngineDate.
function scan.Lock(target, scanned)
    local d = scanned.Detected or {}
    for _, key in ipairs({ "Name", "Description", "Type", "PlaceId", "EngineDate" }) do
        if d[key] then target[key] = scanned[key] end
    end
    return target
end

function scan.Summary(up)
    local s = up.Scan or {}
    local date = s.EngineDate and os.date("!%Y-%m-%d", s.EngineDate) or nil
    return {
        Type = s.Type,
        Name = s.Name,
        Description = s.Description,
        Author = s.Author,
        PlaceId = s.PlaceId,
        PlaceName = s.PlaceName,
        Places = s.Places,
        EngineDate = date,
        AssetCount = s.AssetCount,
        Identifier = s.Identifier,
        Version = s.PluginVersion or s.DatabaseVersion,
        HasIcon = s.Icon ~= nil,
        IconDataUrl = (s.Icon and #s.Icon <= 524288) and ("data:" .. s.IconMime .. ";base64," .. base64Encode(s.Icon)) or nil,
        Warning = s.Warning,
        Detected = s.Detected or {},
        Stripped = s.Stripped,
        SizeBytes = up.StoredBytes or up.ReceivedBytes,
    }
end

return scan
