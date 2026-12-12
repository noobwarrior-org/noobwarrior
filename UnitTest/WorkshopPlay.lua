-- Run from the repository root with luajit UnitTest/WorkshopPlay.lua.
local root = "AppDistribution/priv-plugins/master-server/"
local volunteer = dofile(root .. "lua/volunteer.lua")
MASTERSERVER_VOLUNTEER = volunteer
local user = { Name = "host" }
local manifest = { Id = 1, Hash = "abc", EngineDate = 1767225600, Version = 1, SizeBytes = 100, PlaceId = 3354216 }
function volunteer.ResolveManifest() return manifest end
reg = { GetKeyValue = function() return nil end }
hash = { GenerateToken = function() return "job" end }
function MASTERSERVER_BLANK(value) return not value end
function MASTERSERVER_DOMAIN() return "localhost" end
function MASTERSERVER_FULL_IDENTITY(name) return name end
function MASTERSERVER_RESOLVE_SESSION_USER(token) if token == "saved" then return user end end
core = { HasWasmClient = function() return true end }
EMU_SERVERS = { { Ip = "127.0.0.1", Port = 8080 } }
local main = assert(io.open(root .. "lua/main.lua"))
local helpers = main:read("*a"):match("(function _G.MASTERSERVER_ENGINE_DATE.-)function _G.MASTERSERVER_SIGN_WORKSHOP")
main:close()
assert(loadstring(helpers))()
assert(MASTERSERVER_ENGINE_DATE(1767225600) == 1767225600)
assert(MASTERSERVER_ENGINE_DATE("") == nil)
assert(MASTERSERVER_WORKSHOP_MANIFEST_CANONICAL(1, 1, "abc", 100, 1767225600, 3354216)
    == "nw-workshop1\n1\n1\nabc\n100\ndate:1767225600\n3354216")
MASTERSERVER_PUBKEY = "key"
MASTERSERVER_FEDERATION = {
    IsLocalDomain = function() return true end,
    VerifyWorkshopManifest = function() return true end,
    SelfBaseUrl = function() return "http://localhost" end,
}

local file = assert(io.open(root .. "src/api/workshop/play.lhp"))
local endpoint = assert(loadstring(file:read("*a"):match("<%?lua(.-)%?>")))
file:close()
_SERVER = { REQUEST_METHOD = "POST" }
json = { parse = function(body) return body end, stringify = function(body) return body end }
local status
function header() end
function http_response_code(code) status = code end
function die(body) error(body, 0) end
local function play(token, expectedHash, expectedStatus)
    status = nil
    _COOKIE = { [".ROBLOSECURITY"] = token }
    _RAW_POST = { SubmissionId = 1, ExpectedHash = expectedHash }
    local ok, result = pcall(endpoint)
    assert(not ok and type(result) == "table", tostring(result))
    assert(status == expectedStatus, tostring(status))
    return result
end

play(nil, "abc", 401)
play("expired", "abc", 401)
play("saved", "old", 409)
assert(play("saved", "abc", 503).Error == "no_volunteers_available")
VOLUNTEER_POOL.host = {
    Identity = "host", Ip = "127.0.0.1", Port = 8080, HttpsPort = 53640, MaxDbSizeMb = 100, LastSeen = os.time(),
    Reachable = true, FreeSlots = 1, Verified = true,
}
-- A legacy volunteer must not interpret a date as a build number.
play("saved", "abc", 503)
VOLUNTEER_POOL.host.SupportsEngineDate = true
local request = play("saved", "abc", 200)
assert(request.Status == "starting")
local id = request.JobId
assert(volunteer.Status(id).Status == "pending")
local job = volunteer.PublicJob(volunteer.Poll(user))
assert(job.JobId == id and job.EngineDate == manifest.EngineDate and job.EngineEra == nil)
assert(volunteer.Status(id).Status == "assigned")
for _, state in ipairs({"downloading", "starting", "ready"}) do
    assert(volunteer.Update(user, { JobId = id, State = state, GamePort = 53641, EngineVersion = "0.749.0" }))
    assert(volunteer.Status(id).Status == state)
end
assert(volunteer.Status(id).WebPort == 8080 and volunteer.Status(id).EmulatorPort == 53640)
local reused = play("saved", nil, 200)
assert(reused.Status == "ready" and reused.JobId == id and reused.GamePort == 53641)
assert(reused.EngineVersion == "0.749.0" and reused.WebPort == 8080)
EMU_SERVERS = {}
assert(play("saved", nil, 200).WebPort == nil)
manifest.EngineDate = nil
play("saved", "abc", 503)
manifest.EngineDate = 1767225600
manifest.PlaceId = 2
play("saved", "abc", 503)
print("Workshop play tests passed")
