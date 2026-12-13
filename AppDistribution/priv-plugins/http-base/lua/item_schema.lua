-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: HTTP Server Base
-- File: item_schema.lua
-- Description: What the control panel's item editor shows for each item type, after QtGui's ItemDialog.
-- Started by: Hattozo
-- Started on: 12/12/2026
-- ////////////////////////////////////////////////////////////////////////////////
local schema = {}

local function options(list)
    local out = {}
    for i = 1, #list, 2 do
        out[#out + 1] = { Value = list[i], Label = list[i + 1] }
    end
    return out
end

schema.Options = {
    Membership = options({ 0, "None", 1, "Builders Club", 2, "Turbo Builders Club", 3, "Outrageous Builders Club", 4, "Premium" }),
    Currency = options({ 0, "Default", 1, "Robux", 2, "Tix" }),
    Limited = options({ 0, "None", 1, "Limited", 2, "Limited Unique" }),
    GearGenre = options({ 0, "All genres", 1, "Matching genre only" }),
    BundleType = options({ 1, "Body Parts", 2, "Animations", 3, "Shoes", 4, "Dynamic Head", 5, "Dynamic Head Avatar" }),
    Genre = options({ 0, "All", 1, "Town and City", 2, "Fantasy", 3, "Sci-Fi", 4, "Ninja", 5, "Scary", 6, "Pirate",
        7, "Adventure", 8, "Sports", 9, "Funny", 10, "Wild West", 11, "War", 12, "Skate Park", 13, "Tutorial" }),
    AvatarType = options({ 1, "R6", 2, "Player choice", 3, "R15" }),
    AccessType = options({ 0, "Public", 1, "Private", 2, "Friends only" }),
    PaymentType = options({ 0, "Free", 1, "Paid access" }),
    AgeRating = options({ 0, "Unspecified", 1, "All ages", 2, "9+", 3, "13+", 4, "17+" }),
    GearTypes = options({ 0, "Melee weapons", 1, "Ranged weapons", 2, "Explosives", 3, "Power ups", 4, "Navigation enhancers",
        5, "Musical instruments", 6, "Social items", 7, "Building tools", 8, "Transport" }),
}

-- A field is { column, label, kind, extra }. Kinds: text, textarea, int, number, bool, select, datetime, date.
local function F(col, label, kind, extra)
    local field = extra or {}
    field.Col, field.Label, field.Kind = col, label, kind or "text"
    return field
end

local DETAILS = { Title = "Details", Fields = {
    F("Description", "Description", "textarea"),
    F("Created", "Created", "datetime"),
    F("Updated", "Updated", "datetime"),
    F("UserId", "Creator user id", "int", { Ref = "User" }),
    F("GroupId", "Creator group id", "int", { Ref = "Group", Note = "Set either a user or a group as the creator." }),
} }

local function general(extra)
    local fields = { F("Name", "Name", "text", { Required = true }) }
    for _, f in ipairs(extra or {}) do fields[#fields + 1] = f end
    return { Title = "General", Fields = fields }
end

local IMAGE = F("ImageId", "Icon image id", "int", { Ref = "Asset", Image = true,
    Note = "The id of an Image asset. You can also upload a picture below, which makes a new Image asset for it." })

schema.Types = {
    Asset = {
        general({ F("Type", "Asset type", "assettype", { Required = true }), IMAGE }),
        DETAILS,
        { Title = "Visibility", Fields = {
            F("Public", "Public", "bool"),
            F("MinimumMembershipLevel", "Minimum membership", "select", { Options = schema.Options.Membership }),
            F("ContentRatingTypeId", "Marked 13+", "bool"),
        } },
        { Title = "Sale", Table = "AssetMicrotransaction", Fields = {
            F("CurrencyType", "Currency", "select", { Options = schema.Options.Currency }),
            F("Price", "Price", "int"),
            F("LimitedType", "Limited", "select", { Options = schema.Options.Limited }),
            F("Remaining", "Remaining", "int"),
        } },
        { Title = "Statistics", Table = "AssetHistorical", Fields = {
            F("IsNew", "Marked new", "bool"),
            F("Sales", "Sales", "int"),
            F("Favorites", "Favorites", "int"),
            F("Likes", "Likes", "int"),
            F("Dislikes", "Dislikes", "int"),
        } },
        { Title = "Place", Table = "AssetPlaceAttributes", When = function(item) return tonumber(item.Type) == 9 end, Fields = {
            F("MaxPlayers", "Max players", "int"),
            F("AllowDirectAccess", "Allow direct access", "bool"),
            F("GearGenrePermission", "Gear genre", "select", { Options = schema.Options.GearGenre }),
        }, Checks = { Table = "AssetPlaceGearType", Col = "GearType", Label = "Allowed gear types", Options = schema.Options.GearTypes } },
        { Title = "Engine", When = function(item) return tonumber(item.Type) == 9 end, Fields = {
            F("EngineDate", "Engine date", "date", { Note = "Use the earliest installed server built on or after this date, or the newest available. Leave it empty to use the universe's date, then the place's last update." }),
        } },
        { Title = "Files", Files = true },
    },
    Badge = {
        general({ IMAGE }),
        DETAILS,
        { Title = "Badge", Fields = {
            F("Enabled", "Enabled", "bool"),
            F("UniverseId", "Universe id", "int", { Ref = "Universe", Required = true }),
            F("Awarded", "Times awarded", "int"),
            F("AwardedYesterday", "Awarded yesterday", "int"),
        } },
    },
    Bundle = {
        general({ F("Type", "Bundle type", "select", { Options = schema.Options.BundleType, Required = true }) }),
        DETAILS,
        { Title = "Sale", Fields = {
            F("PriceInRobux", "Price (Robux)", "int"),
            F("IsForSale", "For sale", "bool"),
            F("IsNew", "Marked new", "bool"),
            F("IsLimited", "Limited", "bool"),
            F("IsLimitedUnique", "Limited unique", "bool"),
            F("Remaining", "Remaining", "int"),
            F("MinimumMembershipLevel", "Minimum membership", "select", { Options = schema.Options.Membership }),
            F("ContentRatingTypeId", "Marked 13+", "bool"),
        } },
        { Title = "Statistics", Fields = {
            F("Historical_Sales", "Sales", "int"),
            F("Historical_Favorites", "Favorites", "int"),
        } },
        { Title = "Assets", List = { Table = "BundleAsset", Col = "AssetId", Ref = "Asset", Label = "Asset ids in the bundle" } },
    },
    DevProduct = {
        general({ IMAGE }),
        { Title = "Details", Fields = {
            F("Description", "Description", "textarea"),
            F("Created", "Created", "datetime"),
            F("Updated", "Updated", "datetime"),
        } },
        { Title = "Product", Fields = {
            F("UniverseId", "Universe id", "int", { Ref = "Universe", Required = true }),
            F("CurrencyType", "Currency", "select", { Options = schema.Options.Currency, Required = true }),
            F("Price", "Price", "int", { Required = true }),
        } },
    },
    Group = {
        general({ IMAGE }),
        { Title = "Details", Fields = {
            F("Description", "Description", "textarea"),
            F("Created", "Created", "datetime"),
            F("OwnerId", "Owner user id", "int", { Ref = "User" }),
            F("Funds", "Funds", "int", { Required = true }),
            F("Shout", "Shout", "textarea"),
            F("EnemyDeclarationsEnabled", "Enemy declarations", "bool"),
            F("PublicEntryAllowed", "Anyone can join", "bool"),
        } },
    },
    Outfit = {
        general(),
        { Title = "Details", Fields = {
            F("Created", "Created", "datetime"),
            F("Updated", "Updated", "datetime"),
            F("UserId", "Owner user id", "int", { Ref = "User" }),
        } },
        { Title = "Body", Fields = {
            F("BodyType", "Body type", "int"),
            F("Width", "Width", "number"),
            F("Height", "Height", "number"),
            F("Head", "Head", "number"),
            F("Proportions", "Proportions", "number"),
        } },
        { Title = "Items", List = { Table = "OutfitItem", Col = "AssetId", Ref = "Asset", Label = "Asset ids worn" } },
    },
    Pass = {
        general({ IMAGE }),
        DETAILS,
        { Title = "Pass", Fields = {
            F("UniverseId", "Universe id", "int", { Ref = "Universe", Required = true }),
            F("PriceInRobux", "Price (Robux)", "int", { Required = true }),
            F("IsForSale", "For sale", "bool"),
            F("Historical_Likes", "Likes", "int"),
            F("Historical_Dislikes", "Dislikes", "int"),
        } },
    },
    Set = {
        general({ IMAGE }),
        DETAILS,
        { Title = "Statistics", Fields = { F("Historical_Subscribers", "Subscribers", "int") } },
        { Title = "Assets", List = { Table = "SetAsset", Col = "AssetId", Ref = "Asset", Label = "Asset ids in the set" } },
    },
    Universe = {
        general({ F("StartPlaceId", "Start place id", "int", { Ref = "Asset" }), F("Active", "Active", "bool") }),
        { Title = "Details", Fields = {
            F("Created", "Created", "datetime"),
            F("Updated", "Updated", "datetime"),
            F("UserId", "Creator user id", "int", { Ref = "User" }),
            F("GroupId", "Creator group id", "int", { Ref = "Group", Note = "Set either a user or a group as the creator." }),
        } },
        { Title = "Settings", Table = "UniverseMisc", Fields = {
            F("Genre", "Genre", "select", { Options = schema.Options.Genre }),
            F("Subgenre", "Subgenre", "select", { Options = schema.Options.Genre }),
            F("AvatarType", "Avatar type", "select", { Options = schema.Options.AvatarType }),
            F("AccessType", "Access", "select", { Options = schema.Options.AccessType }),
            F("PaymentType", "Payment", "select", { Options = schema.Options.PaymentType }),
            F("AgeRating", "Age rating", "select", { Options = schema.Options.AgeRating }),
            F("AllowPrivateServers", "Allow private servers", "bool"),
            F("AllowDirectAccessToPlaces", "Allow direct access to places", "bool"),
            F("SupportedDevices", "Supported devices", "text", { Placeholder = "Computer,Phone,Tablet,Console" }),
            F("VoiceChatEnabled", "Voice chat", "bool"),
        } },
        { Title = "Statistics", Fields = { F("Visits", "Visits", "int") } },
        { Title = "Ratings", Table = "UniverseHistorical", Fields = {
            F("Favorites", "Favorites", "int"),
            F("Likes", "Likes", "int"),
            F("Dislikes", "Dislikes", "int"),
        } },
        { Title = "Engine", Fields = {
            F("EngineDate", "Engine date", "date", { Note = "Use the earliest installed server built on or after this date, or the newest available. Leave it empty to use each place's last update." }),
        } },
        { Title = "Places", List = { Table = "UniversePlace", Col = "PlaceId", Ref = "Asset", Label = "Place ids in the universe" } },
    },
    User = {
        { Title = "General", Fields = {
            F("Name", "Username", "text", { Required = true }),
            F("DisplayName", "Display name", "text"),
            F("Status", "Status", "text"),
            F("Bio", "Bio", "textarea"),
            F("Email", "Email", "text"),
            F("JoinDate", "Joined", "datetime"),
            F("LastOnline", "Last online", "datetime"),
        } },
        { Title = "Statistics", Fields = {
            F("PlaceVisits", "Place visits", "int"),
            F("Historical_FriendCount", "Friends", "int"),
            F("Historical_FollowersCount", "Followers", "int"),
            F("Historical_FollowingCount", "Following", "int"),
        } },
        { Title = "Character", Fields = {
            F("CharacterBodyType", "Body type", "int"),
            F("CharacterWidth", "Width", "number"),
            F("CharacterHeight", "Height", "number"),
            F("CharacterHead", "Head", "number"),
            F("CharacterProportions", "Proportions", "number"),
        } },
        { Title = "Avatar", List = { Table = "UserCharacterItem", Col = "AssetId", Ref = "Asset", Label = "Asset ids worn" } },
    },
}

-- Unix seconds in UTC, both ways, so a date means the same thing whatever the server's time zone is.
local function daysFromCivil(y, m, d)
    y = m <= 2 and y - 1 or y
    local era = math.floor(y / 400)
    local yoe = y - era * 400
    local doy = math.floor((153 * (m + (m > 2 and -3 or 9)) + 2) / 5) + d - 1
    local doe = yoe * 365 + math.floor(yoe / 4) - math.floor(yoe / 100) + doy
    return era * 146097 + doe - 719468
end

function schema.ParseUtc(text)
    local y, mo, d, h, mi = tostring(text or ""):match("^(%d%d%d%d)%-(%d%d)%-(%d%d)T?(%d?%d?):?(%d?%d?)")
    if y == nil then return nil end
    return daysFromCivil(tonumber(y), tonumber(mo), tonumber(d)) * 86400 + (tonumber(h) or 0) * 3600 + (tonumber(mi) or 0) * 60
end

function schema.FormatUtc(seconds, withTime)
    seconds = tonumber(seconds)
    if seconds == nil then return "" end
    return os.date(withTime and "!%Y-%m-%dT%H:%M" or "!%Y-%m-%d", math.floor(seconds))
end

-- Columns a table has in this database, so an older database just hides what it can't hold.
function schema.Columns(db, tableName)
    local cols = {}
    for _, row in ipairs(db:Query(string.format('PRAGMA table_info("%s");', tableName)) or {}) do
        cols[row.name] = { NotNull = tonumber(row.notnull) == 1 }
    end
    return cols
end

function schema.Applies(section, item)
    return section.When == nil or section.When(item)
end

_G.NW_ITEM_SCHEMA = schema
return schema
