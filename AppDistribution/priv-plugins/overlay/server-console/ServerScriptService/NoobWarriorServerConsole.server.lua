-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Overlay
-- File: NoobWarriorServerConsole.server.lua
-- Description: Console bridge for game servers started headless. Sends this server's output and
--              players to the emulator and runs the commands typed into its status window.
--              noobWarrior also runs it as RCCService's gameserver.json script, so it must work on
--              every supported engine, 0.463 included: no task library, no type annotations.
-- Started by: Hattozo
-- Started on: 12/8/2026
-- ////////////////////////////////////////////////////////////////////////////////
local HttpService = game:GetService("HttpService")
local LogService = game:GetService("LogService")
local Players = game:GetService("Players")

pcall(function()
    HttpService.HttpEnabled = true
end)

local URL = "http://noobwarrior.org/emu/v1/server-console"
local MAX_PENDING = 2000
local spawnThread = (task and task.spawn) or spawn
local sleep = (task and task.wait) or wait

local typeNames = {
    [Enum.MessageType.MessageOutput] = "Output",
    [Enum.MessageType.MessageInfo] = "Info",
    [Enum.MessageType.MessageWarning] = "Warning",
    [Enum.MessageType.MessageError] = "Error",
}

local pending = {}
local dropped = 0
local lastPostError = nil

local function push(kind, message, time)
    if #pending >= MAX_PENDING then
        dropped = dropped + 1
        return
    end
    pending[#pending + 1] = { Type = kind, Message = tostring(message), Time = time or os.time() }
end

local gotHistory, history = pcall(function()
    return LogService:GetLogHistory()
end)
if gotHistory and type(history) == "table" then
    for _, entry in ipairs(history) do
        push(typeNames[entry.messageType] or "Output", entry.message, entry.timestamp)
    end
end

LogService.MessageOut:connect(function(message, messageType)
    push(typeNames[messageType] or "Output", message)
end)

local function runCommand(source)
    local fn, err = loadstring(source, "=console")
    if not fn then
        push("Error", err)
        return
    end
    spawnThread(function()
        local ran, failure = pcall(fn)
        if not ran then
            push("Error", failure)
        end
    end)
end

local function getUserId(player)
    local ok, id = pcall(function() return player.UserId end)
    if ok and type(id) == "number" then
        return id
    end
    return player.userId
end

local function playerList()
    local list = {}
    for _, player in ipairs(Players:GetPlayers()) do
        list[#list + 1] = { UserId = getUserId(player), Name = player.Name }
    end
    return list
end

spawnThread(function()
    while true do
        local batch = pending
        pending = {}
        if dropped > 0 then
            batch[#batch + 1] = { Type = "Warning", Message = dropped .. " lines of output were dropped", Time = os.time() }
            dropped = 0
        end

        local body = HttpService:JSONEncode({
            PlaceId = game.PlaceId,
            Logs = batch,
            Players = playerList(),
            MaxPlayers = Players.MaxPlayers,
        })
        local sent, response = pcall(HttpService.PostAsync, HttpService, URL, body, Enum.HttpContentType.ApplicationJson)
        if sent then
            lastPostError = nil
            local decoded, reply = pcall(HttpService.JSONDecode, HttpService, response)
            if decoded and type(reply) == "table" and type(reply.Commands) == "table" then
                for _, command in ipairs(reply.Commands) do
                    if type(command) == "string" then
                        runCommand(command)
                    end
                end
            end
        else
            -- Said once per distinct error, so the output explains a console that stays empty.
            if tostring(response) ~= lastPostError then
                lastPostError = tostring(response)
                warn("noobWarrior server console can't reach noobWarrior: " .. lastPostError)
            end
            -- Kept for the next try, oldest dropped first.
            for _, line in ipairs(pending) do
                batch[#batch + 1] = line
            end
            while #batch > MAX_PENDING do
                table.remove(batch, 1)
            end
            pending = batch
        end
        sleep(0.5)
    end
end)
