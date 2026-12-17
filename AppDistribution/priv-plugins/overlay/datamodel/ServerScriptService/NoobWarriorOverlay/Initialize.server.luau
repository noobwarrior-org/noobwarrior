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
