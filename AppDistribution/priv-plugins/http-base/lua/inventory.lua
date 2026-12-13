-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: HTTP Server Base
-- File: inventory.lua
-- Description: Users' inventories: what they own, granting items, and listing them by category.
-- Started by: Hattozo
-- Started on: 12/13/2026
-- ////////////////////////////////////////////////////////////////////////////////
local inventory = {}

inventory.KINDS = {
    Asset  = { Col = "AssetId",  Table = "Asset",  Enum = function() return ItemType.Asset end },
    Bundle = { Col = "BundleId", Table = "Bundle", Enum = function() return ItemType.Bundle end },
    Pass   = { Col = "PassId",   Table = "Pass",   Enum = function() return ItemType.Pass end },
    Badge  = { Col = "BadgeId",  Table = "Badge",  Enum = function() return ItemType.Badge end },
}

inventory.ASSET_TYPE_NAMES = {
    [1] = "Image", [2] = "TShirt", [3] = "Audio", [4] = "Mesh", [5] = "Lua", [8] = "Hat", [9] = "Place",
    [10] = "Model", [11] = "Shirt", [12] = "Pants", [13] = "Decal", [17] = "Head", [18] = "Face", [19] = "Gear",
    [21] = "Badge", [24] = "Animation", [27] = "Torso", [28] = "RightArm", [29] = "LeftArm", [30] = "LeftLeg",
    [31] = "RightLeg", [32] = "Package", [34] = "GamePass", [38] = "Plugin", [40] = "MeshPart",
    [41] = "HairAccessory", [42] = "FaceAccessory", [43] = "NeckAccessory", [44] = "ShoulderAccessory",
    [45] = "FrontAccessory", [46] = "BackAccessory", [47] = "WaistAccessory", [48] = "ClimbAnimation",
    [49] = "DeathAnimation", [50] = "FallAnimation", [51] = "IdleAnimation", [52] = "JumpAnimation",
    [53] = "RunAnimation", [54] = "SwimAnimation", [55] = "WalkAnimation", [56] = "PoseAnimation",
    [57] = "EarAccessory", [58] = "EyeAccessory", [61] = "EmoteAnimation", [62] = "Video",
    [64] = "TShirtAccessory", [65] = "ShirtAccessory", [66] = "PantsAccessory", [67] = "JacketAccessory",
    [68] = "SweaterAccessory", [69] = "ShortsAccessory", [70] = "LeftShoeAccessory", [71] = "RightShoeAccessory",
    [72] = "DressSkirtAccessory", [76] = "EyebrowAccessory", [77] = "EyelashAccessory", [78] = "MoodAnimation",
    [79] = "DynamicHead",
}
inventory.ASSET_TYPE_IDS = {}
for id, name in pairs(inventory.ASSET_TYPE_NAMES) do inventory.ASSET_TYPE_IDS[name:lower()] = id end

inventory.CATEGORIES = {
    { Key = "accessories", Label = "Hats & Accessories", Kind = "Asset", Types = { 8,41,42,43,44,45,46,47,57,58,64,65,66,67,68,69,70,71,72,76,77 } },
    { Key = "clothing",    Label = "Clothing",           Kind = "Asset", Types = { 2,11,12 } },
    { Key = "faces",       Label = "Faces & Heads",      Kind = "Asset", Types = { 17,18,79 } },
    { Key = "gear",        Label = "Gear",               Kind = "Asset", Types = { 19 } },
    { Key = "body",        Label = "Body Parts",         Kind = "Asset", Types = { 27,28,29,30,31,32 } },
    { Key = "animations",  Label = "Animations",         Kind = "Asset", Types = { 48,49,50,51,52,53,54,55,56,61,78 } },
    { Key = "bundles",     Label = "Bundles",            Kind = "Bundle" },
    { Key = "passes",      Label = "Passes",             Kind = "Pass" },
    { Key = "badges",      Label = "Badges",             Kind = "Badge" },
    { Key = "library",     Label = "Models & Library",   Kind = "Asset", Types = { 1,3,4,5,9,10,13,24,38,40,62 } },
}

local function master()
    return core.GetMasterDatabase()
end

local function first(rows)
    return type(rows) == "table" and rows[1] or nil
end

function inventory.Owns(userId, kind, id)
    local spec = inventory.KINDS[kind]
    local db = master()
    userId, id = tonumber(userId), tonumber(id)
    if spec == nil or db == nil or not userId or not id then return false end
    return first(db:QueryTyped(string.format("SELECT 1 AS Found FROM UserInventory WHERE Id = ? AND %s = ? LIMIT 1;", spec.Col),
        userId, id)) ~= nil
end

function inventory.Grant(userId, kind, id)
    local spec = inventory.KINDS[kind]
    local db = master()
    userId, id = tonumber(userId), tonumber(id)
    if spec == nil or db == nil or not userId or not id then return false end
    if inventory.Owns(userId, kind, id) then return true, false end
    local ok = db:QueryTyped(string.format("INSERT INTO UserInventory (Id, %s, PurchasedTimestamp) VALUES (?, ?, unixepoch());", spec.Col),
        userId, id) ~= false
    if ok then db:MarkDirty() end
    return ok, ok
end

function inventory.Revoke(userId, kind, id)
    local spec = inventory.KINDS[kind]
    local db = master()
    userId, id = tonumber(userId), tonumber(id)
    if spec == nil or db == nil or not userId or not id then return false end
    local ok = db:QueryTyped(string.format("DELETE FROM UserInventory WHERE Id = ? AND %s = ?;", spec.Col),
        userId, id) ~= false
    if ok then db:MarkDirty() end
    return ok
end

-- Finds the mounted database holding an item, and its row.
function inventory.Resolve(kind, id)
    local spec = inventory.KINDS[kind]
    local dbm = core.GetEmuDbManager()
    id = tonumber(id)
    if spec == nil or dbm == nil or not id then return nil end
    local db = dbm:GetFirstDbWhereItemExists(spec.Enum(), id)
    if db == nil then return nil end
    local cols = kind == "Asset" and "Id, Name, Type, Description" or (kind == "Badge" and "Id, Name, Description, Enabled" or "Id, Name, Description")
    local row = first(db:QueryTyped(string.format('SELECT %s FROM "%s" WHERE Id = ?;', cols, spec.Table), id))
    if row == nil then return nil end
    row.Database = db:GetFileName()
    return row
end

-- opts: Kind, Types (asset type ids), Limit, Offset. Newest first. Returns items, total.
function inventory.List(userId, opts)
    opts = opts or {}
    local kind = opts.Kind or "Asset"
    local spec = inventory.KINDS[kind]
    local db = master()
    if spec == nil or db == nil or not tonumber(userId) then return {}, 0 end
    local rows = db:QueryTyped(string.format(
        "SELECT %s AS ItemId, MAX(PurchasedTimestamp) AS Acquired FROM UserInventory WHERE Id = ? AND %s IS NOT NULL " ..
        "GROUP BY %s ORDER BY Acquired DESC, ItemId DESC LIMIT 5000;", spec.Col, spec.Col, spec.Col), tonumber(userId))
    local typeSet
    if opts.Types then
        typeSet = {}
        for _, t in ipairs(opts.Types) do typeSet[tonumber(t)] = true end
    end
    local matched = {}
    for _, r in ipairs(type(rows) == "table" and rows or {}) do
        local item = inventory.Resolve(kind, r.ItemId)
        if item and (typeSet == nil or typeSet[tonumber(item.Type)]) then
            matched[#matched + 1] = {
                Kind = kind,
                Id = tonumber(r.ItemId),
                Name = tostring(item.Name or (kind .. " #" .. tostring(r.ItemId))),
                Type = tonumber(item.Type),
                TypeName = inventory.ASSET_TYPE_NAMES[tonumber(item.Type)],
                Database = item.Database,
                Acquired = tonumber(r.Acquired) or 0,
            }
        end
    end
    local offset = math.max(0, math.floor(tonumber(opts.Offset) or 0))
    local limit = math.max(1, math.min(math.floor(tonumber(opts.Limit) or 100), 500))
    local out = {}
    for i = offset + 1, math.min(#matched, offset + limit) do out[#out + 1] = matched[i] end
    return out, #matched
end

function inventory.Count(userId)
    local db = master()
    if db == nil or not tonumber(userId) then return 0 end
    local row = first(db:QueryTyped("SELECT COUNT(*) AS N FROM UserInventory WHERE Id = ?;", tonumber(userId)))
    return row and tonumber(row.N) or 0
end

return inventory
