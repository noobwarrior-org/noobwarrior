-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Overlay
-- File: init.server.lua
-- Description: Main file for HTTP Server Base
-- Started by: Hattozo
-- Started on: 8/16/2026
-- ////////////////////////////////////////////////////////////////////////////////
local ReplicatedStorage = game:GetService("ReplicatedStorage")
local HttpService = game:GetService("HttpService")

local RNoob = Instance.new("Folder")
RNoob.Name = "NoobWarriorOverlay"
RNoob.Parent = ReplicatedStorage

local function RegisterFunc(name, func)
    local r = Instance.new("RemoteFunction")
    r.Name = name
    r.OnServerInvoke = func
    r.Parent = RNoob
    return r
end

local SendCommand = RegisterFunc("SendCommand", function(player: Player, cmd)
    -- HttpService blocks any requests to roblox.com so that they dont DoS their own servers.
    -- noobHook redirects every URL call to our server emulator regardless if it has roblox.com in the name, so we're just doing that for now.
    HttpService:PostAsync("http://noobwarrior.org/emu/v1/")
    return nil
end)

-- Tells the emulator who is in this server, for player counts and stopping idle servers.
local Players = game:GetService("Players")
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
Players.PlayerRemoving:Connect(function()
    -- The leaving player is still listed until this event finishes.
    task.defer(function()
        playersChanged = true
    end)
end)

task.spawn(function()
    while true do
        if playersChanged or os.clock() - lastReport >= 30 then
            reportPlayers()
        end
        task.wait(1)
    end
end)
