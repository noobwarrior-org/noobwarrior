-- 0.574 Players fetch their voice join token through this RemoteEvent. RCCService creates and
-- answers it; a Studio team test server does neither. Core accepts any token.
if not string.find(version(), "^0%.574%.") then
    return
end

local ok, storage = pcall(game.GetService, game, "RobloxReplicatedStorage")
if not ok then
    warn("noobWarrior voice: RobloxReplicatedStorage is unavailable: " .. tostring(storage))
    return
end

local event = storage:FindFirstChild("VoiceChatTokenRequest")
if not event then
    event = Instance.new("RemoteEvent")
    event.Name = "VoiceChatTokenRequest"
    event.Parent = storage
end

event.OnServerEvent:Connect(function(player, requestId)
    event:FireClient(player, requestId, { token = "noobwarrior", expires = os.time() + 3600 })
end)
