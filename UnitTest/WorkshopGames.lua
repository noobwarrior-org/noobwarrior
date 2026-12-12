-- Run from the repository root with luajit UnitTest/WorkshopGames.lua.
local root = "AppDistribution/priv-plugins/master-server/"

local PLACE_A = string.rep("a", 64)
local PLACE_MOD = string.rep("b", 64)
local FILE_1 = string.rep("1", 64)
local FILE_2 = string.rep("2", 64)
local FILE_3 = string.rep("3", 64)

MASTERSERVER_PLUGINDATA = "data://master"
ItemType = { Asset = 1, Badge = 2, Pass = 3, DevProduct = 4, Universe = 5, User = 6 }
function MASTERSERVER_BLANK(s) return s == nil or tostring(s):match("^%s*$") ~= nil end
function MASTERSERVER_DOMAIN() return "here.test" end
function MASTERSERVER_URL_ENCODE(s) return tostring(s) end
function MASTERSERVER_FIRST_ROW(r) return type(r) == "table" and r[1] or nil end
function MASTERSERVER_RESOLVE_UPLOADER_NAME(id) return "user" .. tostring(id) end

local opened, closed = 0, 0
local files = { [FILE_1] = PLACE_A, [FILE_2] = PLACE_MOD }
SqlDb = {
    new = function(url, _, readOnly)
        assert(readOnly == true, "submissions must be opened read-only")
        opened = opened + 1
        local fileHash = url:match("/master/submissions/(%x+)%.nwdb$")
        local placeHash = files[fileHash]
        return {
            Fail = function() return placeHash == nil end,
            Close = function() closed = closed + 1 end,
            QueryTyped = function(_, sql)
                assert(sql:find("FROM AssetData"))
                return { { DataHash = placeHash } }
            end,
        }
    end,
}

local submissions = {
    { Id = 1, Name = "Crossroads", Type = "database", Hash = FILE_1, PlaceId = 1818, UploaderId = 7,
      CreatedTimestamp = 100, UpdatedTimestamp = 100 },
    { Id = 2, Name = "Crossroads Admin", Type = "database", Hash = FILE_2, PlaceId = 1818, UploaderId = 8,
      CreatedTimestamp = 200, UpdatedTimestamp = 200 },
    { Id = 3, Name = "A plugin", Type = "plugin", Hash = FILE_3, UploaderId = 9,
      CreatedTimestamp = 300, UpdatedTimestamp = 300 },
}
local function copy(t) local c = {} for k, v in pairs(t) do c[k] = v end return c end
MASTERSERVER_DB = {
    QueryTyped = function(_, sql, ...)
        local args = { ... }
        if sql:find("^UPDATE WorkshopSubmission SET PlaceHash") then
            for _, s in ipairs(submissions) do
                if s.Id == args[2] and s.Hash == args[3] then s.PlaceHash = args[1] end
            end
            return nil
        end
        if sql:find("WHERE PlaceHash = %?") then
            for _, s in ipairs(submissions) do
                if s.PlaceHash == args[1] then return { copy(s) } end
            end
            return nil
        end
        if sql:find("ServerOnly = 1 ORDER BY") then
            for _, s in ipairs(submissions) do
                if s.UploaderId == args[1] and s.PlaceId == args[2] and s.ServerOnly == 1 then return { copy(s) } end
            end
            return nil
        end
        if sql:find("GROUP BY PlaceId") then
            local counts, out = {}, {}
            for _, s in ipairs(submissions) do
                if s.Type == "database" and (s.PlaceId or 0) > 0 then counts[s.PlaceId] = (counts[s.PlaceId] or 0) + 1 end
            end
            for placeId, n in pairs(counts) do
                if n > 1 then out[#out + 1] = { PlaceId = placeId } end
            end
            return #out > 0 and out or nil
        end
        if sql:find("PlaceId = %? ORDER BY") then
            local best
            for _, s in ipairs(submissions) do
                if s.Type == "database" and s.PlaceId == args[1] and (best == nil or s.UpdatedTimestamp > best.UpdatedTimestamp) then best = s end
            end
            return best and { copy(best) } or nil
        end
        if sql:find("WHERE Id = %?") then
            for _, s in ipairs(submissions) do
                if s.Id == args[1] then return { copy(s) } end
            end
            return nil
        end
        local rows = {}
        for _, s in ipairs(submissions) do
            if s.Type == "database" and (s.PlaceId or 0) > 0 then rows[#rows + 1] = copy(s) end
        end
        return #rows > 0 and rows or nil
    end,
}

local peerItems = {}
local localGames, peerGames = {}, {}
MASTERSERVER_FEDERATION = {
    LocalGames = function() return localGames end,
    AggregatePeerGames = function() return peerGames end,
    AggregatePeerWorkshop = function() return peerItems end,
    ResolveBaseUrl = function(domain) return "https://" .. domain end,
    IsLocalDomain = function(domain) return domain == "here.test" end,
    FetchPeerWorkshopItem = function() return nil end,
}

local games = dofile(root .. "lua/games.lua")

assert(games.SubmissionPlaceHash(copy(submissions[1])) == PLACE_A)
assert(submissions[1].PlaceHash == PLACE_A)
assert(opened == 1 and closed == 1)
assert(games.SubmissionPlaceHash(copy(submissions[1])) == PLACE_A)
assert(opened == 1, "a cached place hash must not reopen the file")

local missing = { Id = 9, Type = "database", Hash = string.rep("9", 64), PlaceId = 5 }
assert(games.SubmissionPlaceHash(missing) == nil)
assert(missing.PlaceHash == nil)
assert(closed == opened, "every opened submission must be closed")

assert(games.SubmissionPlaceHash(copy(submissions[3])) == nil)
assert(games.ValidHash("xyz") == nil and games.ValidHash(PLACE_A:upper()) == PLACE_A)

localGames = {
    { EmulatorIp = "10.0.0.1", EmulatorPort = 8080, EmulatorName = "Alice", RootPlaceId = 1818,
      PlaceHash = PLACE_A, Players = 3 },
    { EmulatorIp = "10.0.0.2", EmulatorPort = 8080, EmulatorName = "Bob", RootPlaceId = 1818,
      PlaceHash = PLACE_MOD, Players = 9 },
    { EmulatorIp = "10.0.0.3", EmulatorPort = 8080, EmulatorName = "NoHash", RootPlaceId = 1818, Players = 50 },
}
peerGames = {
    { PeerDomain = "peer.test", EmulatorIp = "10.0.0.4", EmulatorPort = 8080, EmulatorName = "Carol",
      RootPlaceId = 1818, PlaceHash = PLACE_A, Players = 5 },
}
peerItems = {
    { Id = 40, OriginDomain = "peer.test", Name = "Crossroads mirror", Type = "database", Hash = FILE_1,
      PlaceId = 1818, PlaceHash = PLACE_A, UploaderIdentity = "x@peer.test", HasThumbnail = true },
    { Id = 41, OriginDomain = "peer.test", Name = "Peer Game", Type = "database", Hash = FILE_3,
      PlaceId = 77, UploaderIdentity = "y@peer.test", CreatedTimestamp = 999 },
    { Id = 42, OriginDomain = "peer.test", Name = "Peer Plugin", Type = "plugin", Hash = FILE_3 },
}

local list = games.List()
assert(#list == 3, "expected 2 local games + 1 peer game, got " .. #list)
local byName = {}
for _, g in ipairs(list) do byName[g.Name] = g end
assert(byName["Crossroads mirror"] == nil, "a peer copy of a local file must not show twice")
assert(byName["Peer Plugin"] == nil)

local original = byName["Crossroads"]
assert(original.ServerCount == 2 and original.Players == 8, "original should merge Alice and Carol")
assert(original.Servers[1].Name == "Carol", "servers sort busiest first")
assert(original.Servers[1].JoinUrl == "https://peer.test/join?emu=10.0.0.4&port=8080&placeId=1818")
assert(original.Url == "/games/1818/Crossroads?submission=1", original.Url)

local modded = byName["Crossroads Admin"]
assert(modded.ServerCount == 1 and modded.Servers[1].Name == "Bob", "a modded place must not merge into the original")

local peer = byName["Peer Game"]
assert(peer.Remote and peer.ServerCount == 0 and peer.Url == "/games/77/Peer-Game?origin=peer.test&submission=41")

assert(list[1].Name == "Crossroads Admin", "9 players beats 8")
assert(games.List({ Sort = "new" })[1].Name == "Peer Game")
assert(#games.List({ Federated = false }) == 2)
assert(#games.List({ Limit = 1 }) == 1)

local page = games.Get(1, "")
assert(page and page.Name == "Crossroads" and page.ServerCount == 2)
assert(games.Get(3, "") == nil, "plugins have no game page")
assert(games.Get(41, "peer.test") == nil, "an unreachable peer gives no page")

assert(games.Slug("City RP+") == "City-RP")

assert(games.Resolve(1818).Id == 2, "a bare place id picks the most recently updated local game")
assert(games.Resolve(1818, 1).Id == 1)
assert(games.Resolve(9999, 1) == nil, "the submission must hold that place")
assert(games.Resolve(1818, 3) == nil)

local view = games.SanitizeView({
    Name = "x", Description = string.rep("d", 5000), PlaceId = "<script>", MaxPlayers = "lots",
    Badges = { { Id = "5", Name = "B", Awarded = "7", Evil = "<b>" }, { Name = "no id" } },
    ThumbnailIds = { 1, "2", "bad" }, Unknown = "dropped",
}, 1818)
assert(view.PlaceId == 1818 and view.MaxPlayers == 50 and #view.Description == 4000)
assert(#view.Badges == 1 and view.Badges[1].Id == 5 and view.Badges[1].Awarded == 7 and view.Badges[1].Evil == nil)
assert(#view.ThumbnailIds == 2 and view.Unknown == nil)
assert(games.SanitizeView("nope", 1) == nil)

local peerImage
MASTERSERVER_FEDERATION.PeerWorkshopGameImage = function(domain, id, kind, item)
    peerImage = { domain, id, kind, item }
    return "img"
end
assert(games.Image(41, "peer.test", "Badge", 5) == "img")
assert(peerImage[1] == "peer.test" and peerImage[2] == 41 and peerImage[3] == "Badge" and peerImage[4] == 5)
assert(games.Image(41, "peer.test", "User", 5) == nil, "only game image types are served")

local PLACE_SO = string.rep("c", 64)
submissions[#submissions + 1] = { Id = 4, Name = "Closed Game", Type = "database", Hash = "", PlaceId = 555,
    PlaceHash = PLACE_SO, ServerOnly = 1, UploaderId = 7, MaxPlayers = 2, CreatedTimestamp = 400, UpdatedTimestamp = 400 }
local opensBefore = opened
localGames = {
    { EmulatorIp = "10.0.0.5", EmulatorPort = 8080, EmulatorName = "Full", RootPlaceId = 555, PlaceHash = PLACE_SO, Players = 2 },
    { EmulatorIp = "10.0.0.6", EmulatorPort = 8080, EmulatorName = "Busy", RootPlaceId = 555, PlaceHash = PLACE_SO, Players = 1 },
    { EmulatorIp = "10.0.0.7", EmulatorPort = 8080, EmulatorName = "Empty", RootPlaceId = 555, PlaceHash = PLACE_SO, Players = 0 },
}
peerGames = {}
local closed_ = games.Get(4, "")
assert(opened == opensBefore, "a server-only listing has no file to open")
assert(closed_.ServerOnly and closed_.FileHash == nil and closed_.ServerCount == 3)
local best = games.BestLiveHost(closed_)
assert(best.Name == "Busy" and best.Ip == "10.0.0.6" and best.Port == 8080, "fullest server with room wins")
localGames = { localGames[1] }
assert(games.BestLiveHost(games.Get(4, "")) == nil, "a full server is never picked")

function MASTERSERVER_FULL_IDENTITY(name) return tostring(name) .. "@here.test" end
function MASTERSERVER_SWEEP_EMU_GAMES() end
EMU_GAMES = {
    ["1.2.3.4:8080"] = { HostIdentity = "alice@here.test", Games = {
        { RootPlaceId = 1818, PlaceHash = PLACE_A, Name = "Crossroads" },
        { RootPlaceId = 900, PlaceHash = string.rep("d", 64), Name = "Secret" },
        { RootPlaceId = 901, Name = "Old emulator" },
    } },
}
local alice, bob = { Id = 7, Name = "alice" }, { Id = 8, Name = "bob" }
local _, e1 = games.FindOwnHostedGame(nil, "1.2.3.4", 8080, 900)
assert(e1:find("Log in"))
local _, e2 = games.FindOwnHostedGame(bob, "1.2.3.4", 8080, 900)
assert(e2:find("Only the account"), "only the announcing account may list")
local _, e3 = games.FindOwnHostedGame(alice, "1.2.3.4", 8080, 901)
assert(e3:find("too old"))
local _, e4 = games.FindOwnHostedGame(alice, "9.9.9.9", 8080, 900)
assert(e4:find("isn't listing"))
local okHosted = games.FindOwnHostedGame(alice, "1.2.3.4", 8080, 900)
assert(okHosted and okHosted.PlaceHash == string.rep("d", 64) and okHosted.Name == "Secret" and okHosted.Existing == nil)

print("WorkshopGames: all tests passed")
