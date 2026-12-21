-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Overlay
-- File: Initialize.server.lua
-- Description: Server-side bridge for the in-game admin overlay (permissions,
--              admin commands, Luau execution, host CLI, spawn menu, and tools).
-- Started by: Hattozo
-- Started on: 8/16/2026
-- ////////////////////////////////////////////////////////////////////////////////
local ReplicatedStorage = game:GetService("ReplicatedStorage")
local ServerStorage = game:GetService("ServerStorage")
local HttpService = game:GetService("HttpService")
local CollectionService = game:GetService("CollectionService")
local LogService = game:GetService("LogService")
local Players = game:GetService("Players")

pcall(function()
    HttpService.HttpEnabled = true
end)

local spawnThread = (task and task.spawn) or spawn
local sleep = (task and task.wait) or wait
local deferThread = (task and task.defer) or spawn

local OVERLAY_API = "http://noobwarrior.org/emu/v1/overlay"
local MAX_LOG_HISTORY = 200

local RNoob = Instance.new("Folder")
RNoob.Name = "NoobWarriorOverlay"
RNoob.Parent = ReplicatedStorage

local UndoBin = Instance.new("Folder")
UndoBin.Name = "__NoobWarriorUndoBin"
UndoBin.Parent = ServerStorage

local LogStream = Instance.new("RemoteEvent")
LogStream.Name = "LogStream"
LogStream.Parent = RNoob

local function RegisterFunc(name, func)
    local r = Instance.new("RemoteFunction")
    r.Name = name
    r.OnServerInvoke = func
    r.Parent = RNoob
    return r
end

local function urlEncode(str)
    local ok, encoded = pcall(HttpService.UrlEncode, HttpService, tostring(str or ""))
    if ok then return encoded end
    return tostring(str or "")
end

local function httpPostJson(url, payload)
    local encoded = HttpService:JSONEncode(payload)
    local ok, res = pcall(HttpService.PostAsync, HttpService, url, encoded, Enum.HttpContentType.ApplicationJson)
    if not ok then
        return nil, tostring(res)
    end
    local decOk, data = pcall(HttpService.JSONDecode, HttpService, res)
    if not decOk or type(data) ~= "table" then
        return nil, "Invalid JSON response from emulator"
    end
    return data, nil
end

local function httpGetJson(url)
    local ok, res = pcall(HttpService.GetAsync, HttpService, url)
    if not ok then
        return nil, tostring(res)
    end
    local decOk, data = pcall(HttpService.JSONDecode, HttpService, res)
    if not decOk or type(data) ~= "table" then
        return nil, "Invalid JSON response from emulator"
    end
    return data, nil
end

-- Session / capability cache per UserId
local sessionCache = {}
local undoStacks = {}

local function getSession(player, forceRefresh)
    if not player then return nil end
    local cached = sessionCache[player.UserId]
    if cached and not forceRefresh then
        return cached
    end
    local data, err = httpPostJson(OVERLAY_API .. "/auth", { UserId = player.UserId })
    if not data then
        -- If emulator is unreachable (e.g. Studio local test), fall back safely to unauthorized
        -- unless we are in Studio where the local user owns the session.
        local runService = game:GetService("RunService")
        if runService:IsStudio() then
            data = {
                Authorized = true,
                Rank = 255,
                Capabilities = {
                    Console = true,
                    HostShell = false,
                    Lua = true,
                    Kick = true,
                    Spawn = true,
                    Tools = true,
                },
                Prefs = { ToggleKey = "F1", Layout = "default" },
            }
        else
            return {
                Authorized = false,
                Rank = 0,
                Capabilities = {},
                Prefs = { ToggleKey = "F1", Layout = "default" },
                Error = err,
            }
        end
    end
    sessionCache[player.UserId] = data
    return data
end

local function hasCap(player, capName)
    local session = getSession(player, false)
    if not session or not session.Authorized then
        return false
    end
    if not capName then
        return true
    end
    return session.Capabilities and session.Capabilities[capName] == true
end

local CommandRegistry = require(script.Parent:WaitForChild("CommandRegistry"))
local Commands = CommandRegistry.new({
    hasCap = hasCap
})
Commands:RegisterCommandsIn(script.Parent:WaitForChild("Commands"))

-- RemoteFunction handlers
RegisterFunc("GetSessionInfo", function(player)
    local session = getSession(player, true)
    return session
end)

RegisterFunc("RunAdminCommand", function(player, rawInput)
    return Commands:Execute(player, rawInput)
end)

local function runHostCommand(player, cmd)
    if not hasCap(player, "HostShell") then
        return { Ok = false, Output = "Permission denied (needs emu.permissions.shell)." }
    end
    if type(cmd) ~= "string" or cmd == "" then
        return { Ok = true, Output = "" }
    end
    local data, err = httpPostJson(OVERLAY_API .. "/command", {
        UserId = player.UserId,
        Command = cmd,
    })
    if not data then
        return { Ok = false, Output = "Host shell error: " .. tostring(err) }
    end
    return data
end

RegisterFunc("RunHostCommand", runHostCommand)
RegisterFunc("SendCommand", runHostCommand)

RegisterFunc("BrowseCatalog", function(player, params)
    if not hasCap(player, "Spawn") then
        return { Error = "Unauthorized", Items = {} }
    end
    params = type(params) == "table" and params or {}
    local url = OVERLAY_API .. "/catalog?type=" .. urlEncode(params.type or 0)
        .. "&q=" .. urlEncode(params.q or "")
        .. "&db=" .. urlEncode(params.db or "")
        .. "&page=" .. urlEncode(params.page or 0)
        .. "&limit=" .. urlEncode(params.limit or 36)
    local data, err = httpGetJson(url)
    if not data then
        return { Error = err, Items = {}, Total = 0, Page = 0, PageCount = 1, Databases = {} }
    end
    return data
end)

RegisterFunc("SavePrefs", function(player, prefs)
    if not hasCap(player, "Console") then
        return { Error = "Unauthorized" }
    end
    prefs = type(prefs) == "table" and prefs or {}
    local data, err = httpPostJson(OVERLAY_API .. "/prefs", {
        UserId = player.UserId,
        ToggleKey = prefs.ToggleKey,
    })
    if data and sessionCache[player.UserId] then
        sessionCache[player.UserId].Prefs = data
    end
    return data or { Error = err }
end)

-- Live server log streaming to authorized overlay clients
local typeNames = {
    [Enum.MessageType.MessageOutput] = "Output",
    [Enum.MessageType.MessageInfo] = "Info",
    [Enum.MessageType.MessageWarning] = "Warning",
    [Enum.MessageType.MessageError] = "Error",
}

local pendingLogs = {}
local logHistory = {}

local function pushLog(kind, message)
    local entry = { Type = kind, Message = tostring(message), Time = os.time() }
    pendingLogs[#pendingLogs + 1] = entry
    logHistory[#logHistory + 1] = entry
    if #logHistory > MAX_LOG_HISTORY then
        table.remove(logHistory, 1)
    end
end

LogService.MessageOut:Connect(function(message, messageType)
    pushLog(typeNames[messageType] or "Output", message)
end)

RegisterFunc("GetLogHistory", function(player)
    if not hasCap(player, "Console") then
        return {}
    end
    return logHistory
end)

spawnThread(function()
    while true do
        if #pendingLogs > 0 then
            local batch = pendingLogs
            pendingLogs = {}
            for _, p in ipairs(Players:GetPlayers()) do
                local s = sessionCache[p.UserId]
                if s and s.Authorized then
                    LogStream:FireClient(p, batch)
                end
            end
        end
        sleep(0.4)
    end
end)

-- Tells the emulator who is in this server, for player counts and stopping idle servers.
local playersChanged = true
local lastReport = 0

local function reportPlayers()
    local ids = {}
    for _, player in ipairs(Players:GetPlayers()) do
        table.insert(ids, player.UserId)
    end
    playersChanged = false
    lastReport = os.clock()
    local body = HttpService:JSONEncode({ Event = "Players", PlaceId = game.PlaceId, Players = ids })
    local ok, err = pcall(HttpService.PostAsync, HttpService, "http://noobwarrior.org/emu/v1/process-ping", body)
    if not ok then
        warn("noobWarrior: couldn't report players: " .. tostring(err))
    end
end

Players.PlayerAdded:Connect(function()
    playersChanged = true
end)
Players.PlayerRemoving:Connect(function(player)
    sessionCache[player.UserId] = nil
    undoStacks[player.UserId] = nil
    -- The leaving player is still listed until this event finishes.
    deferThread(function()
        playersChanged = true
    end)
end)

spawnThread(function()
    while true do
        if playersChanged or os.clock() - lastReport >= 30 then
            reportPlayers()
        end
        sleep(1)
    end
end)

-- Live MCP bridge: polls the local emulator for inspect / players / eval requests.
local mcpServerId = (game.JobId and game.JobId ~= "" and game.JobId)
    or ("place-" .. tostring(game.PlaceId) .. "-" .. tostring(math.floor(os.time())))

local function resolveLiveInstance(path)
    if not path or path == "" or path == "/" or path == "DataModel" then
        return game
    end
    local cur = game
    for seg in string.gmatch(path, "[^/\\]+") do
        if not (seg == "DataModel" and cur == game) then
            local child = cur:FindFirstChild(seg)
            if not child and cur == game then
                local ok, svc = pcall(game.GetService, game, seg)
                if ok and svc then
                    child = svc
                end
            end
            if not child then
                return nil
            end
            cur = child
        end
    end
    return cur
end

local function inspectLiveNode(inst, depth, maxDepth)
    local node = {
        Name = inst.Name,
        ClassName = inst.ClassName,
        FullName = inst:GetFullName(),
    }
    local okAttr, attrs = pcall(function() return inst:GetAttributes() end)
    if okAttr and type(attrs) == "table" then
        local outAttrs = {}
        local hasAny = false
        for k, v in pairs(attrs) do
            hasAny = true
            local tv = type(v)
            if tv == "string" or tv == "number" or tv == "boolean" then
                outAttrs[k] = v
            else
                outAttrs[k] = tostring(v)
            end
        end
        if hasAny then
            node.Attributes = outAttrs
        end
    end
    if inst:IsA("BasePart") then
        local p = inst.Position
        local s = inst.Size
        node.Position = { x = p.X, y = p.Y, z = p.Z }
        node.Size = { x = s.X, y = s.Y, z = s.Z }
        node.Anchored = inst.Anchored
    elseif inst:IsA("LuaSourceContainer") then
        local okSrc, src = pcall(function() return inst.Source end)
        if okSrc and type(src) == "string" then
            node.SourceLength = #src
        end
    end

    local children = inst:GetChildren()
    node.ChildCount = #children
    if depth < maxDepth and #children > 0 then
        local list = {}
        for i = 1, math.min(#children, 100) do
            list[i] = inspectLiveNode(children[i], depth + 1, maxDepth)
        end
        node.Children = list
    end
    return node
end

local function collectLivePlayers()
    local out = {}
    for _, p in ipairs(Players:GetPlayers()) do
        local info = {
            UserId = p.UserId,
            Name = p.Name,
            DisplayName = p.Name,
            Team = p.Team and p.Team.Name or nil,
        }
        local okDisplay, displayName = pcall(function() return p.DisplayName end)
        if okDisplay and type(displayName) == "string" then
            info.DisplayName = displayName
        end
        local char = p.Character
        if char then
            local hrp = char:FindFirstChild("HumanoidRootPart")
            if hrp and hrp:IsA("BasePart") then
                local pos = hrp.Position
                info.Position = { x = pos.X, y = pos.Y, z = pos.Z }
            end
            local hum = char:FindFirstChildOfClass("Humanoid")
            if hum then
                info.Health = hum.Health
                info.MaxHealth = hum.MaxHealth
            end
        end
        table.insert(out, info)
    end
    return out
end

local function runLiveMcpJob(job)
    local action = job.Action
    local args = type(job.Args) == "table" and job.Args or {}
    if action == "players" then
        return true, { PlaceId = game.PlaceId, Players = collectLivePlayers() }
    elseif action == "inspect" then
        local target = resolveLiveInstance(args.path or "")
        if not target then
            return false, "Instance not found at path: " .. tostring(args.path or "")
        end
        local maxDepth = math.max(0, math.min(tonumber(args.max_depth) or 2, 6))
        return true, inspectLiveNode(target, 0, maxDepth)
    elseif action == "eval" then
        local code = tostring(args.code or "")
        local fn, err = loadstring("return " .. code, "=mcp")
        if not fn then
            fn, err = loadstring(code, "=mcp")
        end
        if not fn then
            return false, "Compile error: " .. tostring(err)
        end
        local results = { pcall(fn) }
        local ok = table.remove(results, 1)
        if not ok then
            return false, "Runtime error: " .. tostring(results[1])
        end
        local formatted = {}
        for i = 1, #results do
            formatted[i] = tostring(results[i])
        end
        return true, { Values = formatted, Output = table.concat(formatted, "\t") }
    end
    return false, "Unknown live MCP action: " .. tostring(action)
end

spawnThread(function()
    while true do
        local playerSummaries = {}
        for _, p in ipairs(Players:GetPlayers()) do
            table.insert(playerSummaries, { UserId = p.UserId, Name = p.Name })
        end
        local data = httpPostJson(OVERLAY_API .. "/mcp/poll", {
            ServerId = mcpServerId,
            PlaceId = game.PlaceId,
            JobId = game.JobId,
            Players = playerSummaries,
        })
        if data and type(data.Jobs) == "table" then
            for _, job in ipairs(data.Jobs) do
                if type(job) == "table" and type(job.Id) == "string" then
                    spawnThread(function()
                        local callOk, ok, payload = pcall(runLiveMcpJob, job)
                        if not callOk then
                            ok, payload = false, "Live MCP job error: " .. tostring(ok)
                        end
                        if ok then
                            httpPostJson(OVERLAY_API .. "/mcp/result", {
                                Id = job.Id,
                                Ok = true,
                                Data = payload,
                            })
                        else
                            httpPostJson(OVERLAY_API .. "/mcp/result", {
                                Id = job.Id,
                                Ok = false,
                                Error = tostring(payload),
                            })
                        end
                    end)
                end
            end
        end
        sleep(0.5)
    end
end)
