-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Overlay
-- File: init.server.lua
-- Description: Server-side bridge for the in-game admin overlay (permissions,
--              admin commands, Luau execution, host CLI, spawn menu, and tools).
-- Started by: Hattozo
-- Started on: 8/16/2026
-- ////////////////////////////////////////////////////////////////////////////////
local ReplicatedStorage = game:GetService("ReplicatedStorage")
local ServerStorage = game:GetService("ServerStorage")
local HttpService = game:GetService("HttpService")
local InsertService = game:GetService("InsertService")
local CollectionService = game:GetService("CollectionService")
local LogService = game:GetService("LogService")
local Lighting = game:GetService("Lighting")
local Players = game:GetService("Players")

pcall(function()
    HttpService.HttpEnabled = true
end)

local spawnThread = (task and task.spawn) or spawn
local sleep = (task and task.wait) or wait
local deferThread = (task and task.defer) or spawn

local OVERLAY_API = "http://noobwarrior.org/emu/v1/overlay"
local SPAWN_TAG = "NoobWarriorSpawned"
local MAX_UNDO = 40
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

-- Undo stack helpers
local function pushUndo(player, entry)
    local stack = undoStacks[player.UserId]
    if not stack then
        stack = {}
        undoStacks[player.UserId] = stack
    end
    stack[#stack + 1] = entry
    while #stack > MAX_UNDO do
        local dropped = table.remove(stack, 1)
        if dropped and dropped.kind == "remove" and dropped.instance and dropped.instance.Parent == UndoBin then
            pcall(function() dropped.instance:Destroy() end)
        end
    end
end

local function performUndo(player)
    local stack = undoStacks[player.UserId]
    if not stack or #stack == 0 then
        return false, "Nothing to undo."
    end
    local entry = table.remove(stack)
    if entry.kind == "destroy" then
        if entry.instance and entry.instance.Parent then
            pcall(function() entry.instance:Destroy() end)
        end
        return true, "Undid " .. tostring(entry.label or "spawn") .. "."
    elseif entry.kind == "destroy_list" then
        for _, inst in ipairs(entry.instances or {}) do
            if inst and inst.Parent then
                pcall(function() inst:Destroy() end)
            end
        end
        return true, "Undid " .. tostring(entry.label or "action") .. "."
    elseif entry.kind == "remove" then
        if entry.instance and entry.originalParent and entry.originalParent.Parent then
            pcall(function() entry.instance.Parent = entry.originalParent end)
            return true, "Restored " .. tostring(entry.label or entry.instance.Name) .. "."
        end
        return false, "Could not restore removed object."
    elseif entry.kind == "restore_props" then
        for _, item in ipairs(entry.items or {}) do
            if item.instance and item.instance.Parent then
                for prop, val in pairs(item.props) do
                    pcall(function() item.instance[prop] = val end)
                end
            end
        end
        return true, "Undid " .. tostring(entry.label or "edit") .. "."
    end
    return false, "Unknown undo entry."
end

-- Ownership / tagging helpers
local spawnCounter = 0
local function tagSpawned(inst, ownerId, assetId)
    spawnCounter = spawnCounter + 1
    pcall(function() CollectionService:AddTag(inst, SPAWN_TAG) end)
    pcall(function()
        inst:SetAttribute("nw_owner", ownerId)
        inst:SetAttribute("nw_spawn_id", spawnCounter)
        if assetId then
            inst:SetAttribute("nw_asset_id", assetId)
        end
    end)
    -- ValueObject fallback for older engines without Attributes
    local meta = Instance.new("IntValue")
    meta.Name = "__nw_owner"
    meta.Value = ownerId
    meta.Parent = inst
end

local function isSpawnedInstance(inst)
    if not inst then return false end
    local cur = inst
    while cur and cur ~= workspace and cur ~= game do
        local ok, tagged = pcall(CollectionService.HasTag, CollectionService, cur, SPAWN_TAG)
        if ok and tagged then return true, cur end
        if cur:FindFirstChild("__nw_owner") then return true, cur end
        cur = cur.Parent
    end
    return false, nil
end

local function getOwnerId(inst)
    if not inst then return nil end
    local ok, attr = pcall(function() return inst:GetAttribute("nw_owner") end)
    if ok and type(attr) == "number" then return attr end
    local val = inst:FindFirstChild("__nw_owner")
    if val and val:IsA("IntValue") then return val.Value end
    return nil
end

local function getTargetRoot(inst)
    if not inst or inst == workspace then return nil end
    local isSpawned, root = isSpawnedInstance(inst)
    if isSpawned and root then return root end
    local cur = inst
    while cur and cur.Parent and cur.Parent ~= workspace do
        if cur.Parent:IsA("Model") and not Players:GetPlayerFromCharacter(cur.Parent) then
            cur = cur.Parent
        else
            break
        end
    end
    return cur
end

local function placeInstanceAt(inst, position, normal)
    local up = (normal and normal.Magnitude > 0.01) and normal.Unit or Vector3.new(0, 1, 0)
    if inst:IsA("Model") then
        local ok, cf, size = pcall(function() return inst:GetBoundingBox() end)
        local halfY = (ok and size) and (size.Y * 0.5) or 2
        local targetPos = position + up * halfY
        local moved = pcall(function()
            inst:PivotTo(CFrame.new(targetPos))
        end)
        if not moved then
            pcall(function() inst:MoveTo(targetPos) end)
        end
    elseif inst:IsA("BasePart") then
        local halfY = inst.Size.Y * 0.5
        inst.CFrame = CFrame.new(position + up * halfY)
    end
end

local function getParts(inst, wholeModel)
    local parts = {}
    if not inst then return parts end
    if inst:IsA("BasePart") and not wholeModel then
        parts[1] = inst
        return parts
    end
    local root = wholeModel and getTargetRoot(inst) or inst
    if root:IsA("BasePart") then
        parts[#parts + 1] = root
    end
    for _, d in ipairs(root:GetDescendants()) do
        if d:IsA("BasePart") then
            parts[#parts + 1] = d
        end
    end
    return parts
end

-- Primitive builder
local function createPrimitive(kind)
    if kind == "Part" then
        local p = Instance.new("Part")
        p.Name = "Block"
        p.Size = Vector3.new(4, 2, 4)
        p.Color = Color3.fromRGB(163, 162, 165)
        p.TopSurface = Enum.SurfaceType.Smooth
        p.BottomSurface = Enum.SurfaceType.Smooth
        return p
    elseif kind == "Wedge" then
        local p = Instance.new("WedgePart")
        p.Name = "Wedge"
        p.Size = Vector3.new(4, 3, 4)
        p.Color = Color3.fromRGB(163, 162, 165)
        return p
    elseif kind == "Sphere" then
        local p = Instance.new("Part")
        p.Name = "Sphere"
        p.Shape = Enum.PartType.Ball
        p.Size = Vector3.new(4, 4, 4)
        p.Color = Color3.fromRGB(163, 162, 165)
        return p
    elseif kind == "Cylinder" then
        local p = Instance.new("Part")
        p.Name = "Cylinder"
        p.Shape = Enum.PartType.Cylinder
        p.Size = Vector3.new(4, 3, 3)
        p.Color = Color3.fromRGB(163, 162, 165)
        return p
    elseif kind == "Truss" then
        local p = Instance.new("TrussPart")
        p.Name = "Truss"
        p.Size = Vector3.new(2, 10, 2)
        p.Anchored = true
        return p
    elseif kind == "Seat" then
        local p = Instance.new("Seat")
        p.Name = "Seat"
        p.Size = Vector3.new(2, 1, 2)
        return p
    elseif kind == "VehicleSeat" then
        local p = Instance.new("VehicleSeat")
        p.Name = "VehicleSeat"
        p.Size = Vector3.new(2, 1, 2)
        return p
    elseif kind == "SpawnLocation" then
        local p = Instance.new("SpawnLocation")
        p.Name = "SpawnLocation"
        p.Size = Vector3.new(6, 1, 6)
        p.Anchored = true
        return p
    elseif kind == "Light" then
        local p = Instance.new("Part")
        p.Name = "Lamp"
        p.Shape = Enum.PartType.Ball
        p.Size = Vector3.new(1.5, 1.5, 1.5)
        p.Material = Enum.Material.Neon
        p.Color = Color3.fromRGB(255, 244, 214)
        p.Anchored = true
        local light = Instance.new("PointLight")
        light.Brightness = 2
        light.Range = 28
        light.Color = Color3.fromRGB(255, 244, 214)
        light.Parent = p
        return p
    elseif kind == "Dummy" then
        local model = Instance.new("Model")
        model.Name = "Dummy"
        local torso = Instance.new("Part")
        torso.Name = "Torso"
        torso.Size = Vector3.new(2, 2, 1)
        torso.Color = Color3.fromRGB(51, 95, 255)
        torso.Parent = model
        local hrp = Instance.new("Part")
        hrp.Name = "HumanoidRootPart"
        hrp.Size = Vector3.new(2, 2, 1)
        hrp.Transparency = 1
        hrp.CanCollide = false
        hrp.Parent = model
        local head = Instance.new("Part")
        head.Name = "Head"
        head.Size = Vector3.new(2, 1, 1)
        head.Color = Color3.fromRGB(245, 205, 48)
        head.Position = Vector3.new(0, 1.5, 0)
        head.Parent = model
        local mesh = Instance.new("SpecialMesh")
        mesh.MeshType = Enum.MeshType.Head
        mesh.Scale = Vector3.new(1.25, 1.25, 1.25)
        mesh.Parent = head
        local function limb(name, pos, color)
            local p = Instance.new("Part")
            p.Name = name
            p.Size = Vector3.new(1, 2, 1)
            p.Color = color
            p.Position = pos
            p.Parent = model
            return p
        end
        local la = limb("Left Arm", Vector3.new(-1.5, 0, 0), Color3.fromRGB(245, 205, 48))
        local ra = limb("Right Arm", Vector3.new(1.5, 0, 0), Color3.fromRGB(245, 205, 48))
        local ll = limb("Left Leg", Vector3.new(-0.5, -2, 0), Color3.fromRGB(164, 189, 71))
        local rl = limb("Right Leg", Vector3.new(0.5, -2, 0), Color3.fromRGB(164, 189, 71))
        local function motor(name, p0, p1, c0, c1)
            local m = Instance.new("Motor6D")
            m.Name = name
            m.Part0 = p0
            m.Part1 = p1
            m.C0 = c0
            m.C1 = c1
            m.Parent = p0
        end
        motor("RootJoint", hrp, torso, CFrame.new(), CFrame.new())
        motor("Neck", torso, head, CFrame.new(0, 1, 0), CFrame.new(0, -0.5, 0))
        motor("Left Shoulder", torso, la, CFrame.new(-1.5, 0.5, 0), CFrame.new(0, 0.5, 0))
        motor("Right Shoulder", torso, ra, CFrame.new(1.5, 0.5, 0), CFrame.new(0, 0.5, 0))
        motor("Left Hip", torso, ll, CFrame.new(-0.5, -1, 0), CFrame.new(0, 1, 0))
        motor("Right Hip", torso, rl, CFrame.new(0.5, -1, 0), CFrame.new(0, 1, 0))
        local hum = Instance.new("Humanoid")
        hum.Parent = model
        model.PrimaryPart = hrp
        return model
    end
    return nil
end

-- Target selector for admin commands
local function resolveTargets(speaker, selector)
    if not selector or selector == "" or string.lower(selector) == "me" then
        return { speaker }
    end
    local low = string.lower(selector)
    local all = Players:GetPlayers()
    if low == "all" then
        return all
    elseif low == "others" then
        local out = {}
        for _, p in ipairs(all) do
            if p ~= speaker then out[#out + 1] = p end
        end
        return out
    elseif low == "random" then
        if #all == 0 then return {} end
        return { all[math.random(1, #all)] }
    end
    local exact, prefix, substr = {}, {}, {}
    for _, p in ipairs(all) do
        local name = string.lower(p.Name)
        local display = string.lower(p.DisplayName or p.Name)
        if name == low or display == low or tostring(p.UserId) == selector then
            exact[#exact + 1] = p
        elseif string.sub(name, 1, #low) == low or string.sub(display, 1, #low) == low then
            prefix[#prefix + 1] = p
        elseif string.find(name, low, 1, true) or string.find(display, low, 1, true) then
            substr[#substr + 1] = p
        end
    end
    if #exact > 0 then return exact end
    if #prefix > 0 then return prefix end
    return substr
end

local function splitArgs(text)
    local args = {}
    local i = 1
    local len = #text
    while i <= len do
        while i <= len and string.match(string.sub(text, i, i), "%s") do
            i = i + 1
        end
        if i > len then break end
        local ch = string.sub(text, i, i)
        if ch == '"' or ch == "'" then
            local q = ch
            i = i + 1
            local start = i
            while i <= len and string.sub(text, i, i) ~= q do
                i = i + 1
            end
            args[#args + 1] = string.sub(text, start, i - 1)
            i = i + 1
        else
            local start = i
            while i <= len and not string.match(string.sub(text, i, i), "%s") do
                i = i + 1
            end
            args[#args + 1] = string.sub(text, start, i - 1)
        end
    end
    return args
end

local function getCharacterRoot(player)
    local char = player and player.Character
    if not char then return nil end
    return char:FindFirstChild("HumanoidRootPart") or char:FindFirstChild("Torso") or char.PrimaryPart
end

local function getHumanoid(player)
    local char = player and player.Character
    return char and char:FindFirstChildOfClass("Humanoid") or nil
end

-- Admin command table
local AdminCommands = {}

local function registerAdminCmd(names, usage, desc, cap, fn)
    local entry = { names = names, usage = usage, desc = desc, cap = cap, fn = fn }
    for _, n in ipairs(names) do
        AdminCommands[string.lower(n)] = entry
    end
end

registerAdminCmd({"help", "?"}, "help", "List available server admin commands", "Console", function(speaker, args)
    local seen = {}
    local lines = { { Type = "Info", Message = "Server Admin Commands (targets: me, all, others, random, or partial name):" } }
    local ordered = {}
    for _, entry in pairs(AdminCommands) do
        if not seen[entry] then
            seen[entry] = true
            ordered[#ordered + 1] = entry
        end
    end
    table.sort(ordered, function(a, b) return a.names[1] < b.names[1] end)
    for _, entry in ipairs(ordered) do
        lines[#lines + 1] = { Type = "Output", Message = string.format("  %-26s %s", entry.usage, entry.desc) }
    end
    return true, lines
end)

registerAdminCmd({"players", "who"}, "players", "List connected players", "Console", function()
    local list = Players:GetPlayers()
    local lines = { { Type = "Info", Message = "Players online (" .. tostring(#list) .. "):" } }
    for _, p in ipairs(list) do
        lines[#lines + 1] = { Type = "Output", Message = string.format("  %s (UserId: %d)", p.Name, p.UserId) }
    end
    return true, lines
end)

registerAdminCmd({"kick"}, "kick <player> [reason]", "Kick player(s) from the server", "Kick", function(speaker, args, rawRest)
    if not args[2] then return false, "Usage: kick <player> [reason]" end
    local targets = resolveTargets(speaker, args[2])
    if #targets == 0 then return false, "No matching player: " .. args[2] end
    local reason = table.concat(args, " ", 3)
    if reason == "" then reason = "Kicked by " .. speaker.Name end
    local names = {}
    for _, p in ipairs(targets) do
        names[#names + 1] = p.Name
        p:Kick(reason)
    end
    return true, "Kicked: " .. table.concat(names, ", ")
end)

registerAdminCmd({"respawn", "re"}, "respawn [player]", "Respawn player(s)", "Console", function(speaker, args)
    local targets = resolveTargets(speaker, args[2])
    if #targets == 0 then return false, "No matching player." end
    for _, p in ipairs(targets) do p:LoadCharacter() end
    return true, "Respawned " .. tostring(#targets) .. " player(s)."
end)

registerAdminCmd({"tp", "teleport"}, "tp <player> <dest>", "Teleport player(s) to another player", "Console", function(speaker, args)
    if not args[2] or not args[3] then return false, "Usage: tp <player> <dest>" end
    local fromList = resolveTargets(speaker, args[2])
    local toList = resolveTargets(speaker, args[3])
    if #fromList == 0 or #toList == 0 then return false, "Could not resolve players." end
    local destRoot = getCharacterRoot(toList[1])
    if not destRoot then return false, toList[1].Name .. " has no character." end
    for i, p in ipairs(fromList) do
        local r = getCharacterRoot(p)
        if r then r.CFrame = destRoot.CFrame * CFrame.new((i - 1) * 3, 2, -4) end
    end
    return true, "Teleported " .. tostring(#fromList) .. " player(s) to " .. toList[1].Name .. "."
end)

registerAdminCmd({"bring"}, "bring <player>", "Bring player(s) to you", "Console", function(speaker, args)
    if not args[2] then return false, "Usage: bring <player>" end
    local destRoot = getCharacterRoot(speaker)
    if not destRoot then return false, "You have no character." end
    local targets = resolveTargets(speaker, args[2])
    if #targets == 0 then return false, "No matching player." end
    for i, p in ipairs(targets) do
        local r = getCharacterRoot(p)
        if r then r.CFrame = destRoot.CFrame * CFrame.new((i - 1) * 3, 2, -5) end
    end
    return true, "Brought " .. tostring(#targets) .. " player(s)."
end)

registerAdminCmd({"goto", "to"}, "goto <player>", "Teleport yourself to a player", "Console", function(speaker, args)
    if not args[2] then return false, "Usage: goto <player>" end
    local targets = resolveTargets(speaker, args[2])
    if #targets == 0 then return false, "No matching player." end
    local myRoot = getCharacterRoot(speaker)
    local destRoot = getCharacterRoot(targets[1])
    if not myRoot or not destRoot then return false, "Missing character." end
    myRoot.CFrame = destRoot.CFrame * CFrame.new(0, 2, -5)
    return true, "Teleported to " .. targets[1].Name .. "."
end)

registerAdminCmd({"speed", "ws"}, "speed [player] <num>", "Set WalkSpeed", "Console", function(speaker, args)
    local targetArg, numArg = args[2], args[3]
    if not numArg then targetArg, numArg = "me", args[2] end
    local speed = tonumber(numArg)
    if not speed then return false, "Usage: speed [player] <number>" end
    local targets = resolveTargets(speaker, targetArg)
    for _, p in ipairs(targets) do
        local hum = getHumanoid(p)
        if hum then hum.WalkSpeed = speed end
    end
    return true, "Set WalkSpeed to " .. tostring(speed) .. " for " .. tostring(#targets) .. " player(s)."
end)

registerAdminCmd({"jumppower", "jp"}, "jumppower [player] <num>", "Set JumpPower", "Console", function(speaker, args)
    local targetArg, numArg = args[2], args[3]
    if not numArg then targetArg, numArg = "me", args[2] end
    local jp = tonumber(numArg)
    if not jp then return false, "Usage: jumppower [player] <number>" end
    local targets = resolveTargets(speaker, targetArg)
    for _, p in ipairs(targets) do
        local hum = getHumanoid(p)
        if hum then
            pcall(function() hum.UseJumpPower = true end)
            hum.JumpPower = jp
        end
    end
    return true, "Set JumpPower to " .. tostring(jp) .. "."
end)

registerAdminCmd({"god"}, "god [player]", "Grant infinite health", "Console", function(speaker, args)
    local targets = resolveTargets(speaker, args[2])
    for _, p in ipairs(targets) do
        local hum = getHumanoid(p)
        if hum then hum.MaxHealth = math.huge; hum.Health = math.huge end
    end
    return true, "Enabled god mode for " .. tostring(#targets) .. " player(s)."
end)

registerAdminCmd({"ungod"}, "ungod [player]", "Restore normal 100 health", "Console", function(speaker, args)
    local targets = resolveTargets(speaker, args[2])
    for _, p in ipairs(targets) do
        local hum = getHumanoid(p)
        if hum then hum.MaxHealth = 100; hum.Health = 100 end
    end
    return true, "Disabled god mode for " .. tostring(#targets) .. " player(s)."
end)

registerAdminCmd({"heal"}, "heal [player]", "Restore full health", "Console", function(speaker, args)
    local targets = resolveTargets(speaker, args[2])
    for _, p in ipairs(targets) do
        local hum = getHumanoid(p)
        if hum then hum.Health = hum.MaxHealth end
    end
    return true, "Healed " .. tostring(#targets) .. " player(s)."
end)

registerAdminCmd({"kill"}, "kill <player>", "Kill player(s)", "Console", function(speaker, args)
    if not args[2] then return false, "Usage: kill <player>" end
    local targets = resolveTargets(speaker, args[2])
    for _, p in ipairs(targets) do
        local hum = getHumanoid(p)
        if hum then hum.Health = 0 end
    end
    return true, "Killed " .. tostring(#targets) .. " player(s)."
end)

registerAdminCmd({"ff"}, "ff [player]", "Add ForceField", "Console", function(speaker, args)
    local targets = resolveTargets(speaker, args[2])
    for _, p in ipairs(targets) do
        if p.Character and not p.Character:FindFirstChildOfClass("ForceField") then
            Instance.new("ForceField").Parent = p.Character
        end
    end
    return true, "Added ForceField."
end)

registerAdminCmd({"unff"}, "unff [player]", "Remove ForceField", "Console", function(speaker, args)
    local targets = resolveTargets(speaker, args[2])
    for _, p in ipairs(targets) do
        if p.Character then
            for _, c in ipairs(p.Character:GetChildren()) do
                if c:IsA("ForceField") then c:Destroy() end
            end
        end
    end
    return true, "Removed ForceField."
end)

registerAdminCmd({"give"}, "give [player] <assetId>", "Give a Gear/Tool asset to player(s)", "Spawn", function(speaker, args)
    local targetArg, idArg = args[2], args[3]
    if not idArg then targetArg, idArg = "me", args[2] end
    local assetId = tonumber(idArg)
    if not assetId then return false, "Usage: give [player] <assetId>" end
    local targets = resolveTargets(speaker, targetArg)
    local ok, loaded = pcall(InsertService.LoadAsset, InsertService, assetId)
    if not ok or not loaded then return false, "Failed to load asset " .. tostring(assetId) .. ": " .. tostring(loaded) end
    local count = 0
    for _, p in ipairs(targets) do
        local bp = p:FindFirstChildOfClass("Backpack")
        if bp then
            for _, child in ipairs(loaded:GetChildren()) do
                if child:IsA("Tool") or child:IsA("HopperBin") then
                    child:Clone().Parent = bp
                    count = count + 1
                end
            end
        end
    end
    loaded:Destroy()
    if count == 0 then return false, "Asset " .. tostring(assetId) .. " did not contain a Tool." end
    return true, "Gave asset " .. tostring(assetId) .. " to " .. tostring(#targets) .. " player(s)."
end)

registerAdminCmd({"time"}, "time <hours>", "Set Lighting.ClockTime (0-24)", "Console", function(speaker, args)
    local t = tonumber(args[2])
    if not t then return false, "Usage: time <0-24>" end
    Lighting.ClockTime = t
    return true, "Set ClockTime to " .. tostring(t) .. "."
end)

registerAdminCmd({"gravity"}, "gravity <num>", "Set workspace.Gravity (default 196.2)", "Console", function(speaker, args)
    local g = tonumber(args[2])
    if not g then return false, "Usage: gravity <number>" end
    workspace.Gravity = g
    return true, "Set Gravity to " .. tostring(g) .. "."
end)

registerAdminCmd({"undo"}, "undo", "Undo your last spawn or tool action", "Spawn", function(speaker)
    return performUndo(speaker)
end)

registerAdminCmd({"clean"}, "clean [all]", "Remove spawned props (yours, or all)", "Spawn", function(speaker, args)
    local cleanAll = args[2] and string.lower(args[2]) == "all"
    local removed = 0
    for _, inst in ipairs(CollectionService:GetTagged(SPAWN_TAG)) do
        if cleanAll or getOwnerId(inst) == speaker.UserId then
            pcall(function() inst:Destroy() end)
            removed = removed + 1
        end
    end
    return true, "Cleaned up " .. tostring(removed) .. " spawned object(s)."
end)

registerAdminCmd({"lua", "s", "run"}, "lua <code>", "Execute Luau code on the server", "Lua", function(speaker, args, rawRest)
    if not rawRest or rawRest == "" then return false, "Usage: lua <code>" end
    local fn, err = loadstring("return " .. rawRest, "=overlay")
    if not fn then
        fn, err = loadstring(rawRest, "=overlay")
    end
    if not fn then
        return false, "Compile error: " .. tostring(err)
    end
    local results = { pcall(fn) }
    local ok = table.remove(results, 1)
    if not ok then
        return false, "Runtime error: " .. tostring(results[1])
    end
    if #results == 0 then
        return true, "Executed."
    end
    local out = {}
    for i = 1, #results do
        out[i] = tostring(results[i])
    end
    return true, table.concat(out, "\t")
end)

-- RemoteFunction handlers
RegisterFunc("GetSessionInfo", function(player)
    local session = getSession(player, true)
    return session
end)

RegisterFunc("RunAdminCommand", function(player, rawInput)
    if not hasCap(player, "Console") then
        return { Ok = false, Lines = { { Type = "Error", Message = "Unauthorized." } } }
    end
    if type(rawInput) ~= "string" then
        return { Ok = false, Lines = { { Type = "Error", Message = "Command must be a string." } } }
    end
    local trimmed = string.match(rawInput, "^%s*(.-)%s*$")
    if trimmed == "" then
        return { Ok = true, Lines = {} }
    end
    local cmdName, rest = string.match(trimmed, "^(%S+)%s*(.*)$")
    local entry = cmdName and AdminCommands[string.lower(cmdName)] or nil
    if not entry then
        return { Ok = false, Lines = { { Type = "Error", Message = "Unknown command '" .. tostring(cmdName) .. "'. Type 'help' for commands." } } }
    end
    if entry.cap and not hasCap(player, entry.cap) then
        return { Ok = false, Lines = { { Type = "Error", Message = "Permission denied for '" .. cmdName .. "'." } } }
    end
    local args = splitArgs(trimmed)
    local ok, result = entry.fn(player, args, rest)
    if type(result) == "table" then
        return { Ok = ok == true, Lines = result }
    end
    return {
        Ok = ok == true,
        Lines = { { Type = ok and "Info" or "Error", Message = tostring(result or "") } },
    }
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

RegisterFunc("SpawnAsset", function(player, req)
    if not hasCap(player, "Spawn") then
        return { Ok = false, Message = "Unauthorized." }
    end
    if type(req) ~= "table" then
        return { Ok = false, Message = "Invalid request." }
    end

    local pos = typeof(req.position) == "Vector3" and req.position or nil
    local normal = typeof(req.normal) == "Vector3" and req.normal or Vector3.new(0, 1, 0)
    if not pos then
        local root = getCharacterRoot(player)
        pos = root and (root.CFrame * CFrame.new(0, 0, -10)).Position or Vector3.new(0, 5, 0)
    end

    if req.kind == "primitive" then
        local inst = createPrimitive(tostring(req.primitive or "Part"))
        if not inst then
            return { Ok = false, Message = "Unknown primitive: " .. tostring(req.primitive) }
        end
        tagSpawned(inst, player.UserId, nil)
        inst.Parent = workspace
        placeInstanceAt(inst, pos, normal)
        pushUndo(player, { kind = "destroy", instance = inst, label = inst.Name })
        return { Ok = true, Message = "Spawned " .. inst.Name .. "." }
    end

    local assetId = tonumber(req.assetId)
    if not assetId then
        return { Ok = false, Message = "Missing assetId." }
    end

    local ok, loaded = pcall(InsertService.LoadAsset, InsertService, assetId)
    if not ok or not loaded then
        return { Ok = false, Message = "LoadAsset(" .. tostring(assetId) .. ") failed: " .. tostring(loaded) }
    end

    local children = loaded:GetChildren()
    if #children == 0 then
        loaded:Destroy()
        return { Ok = false, Message = "Asset " .. tostring(assetId) .. " is empty." }
    end

    -- Handle Decal directly onto target part if clicked
    if #children == 1 and children[1]:IsA("Decal") and typeof(req.targetInstance) == "Instance" and req.targetInstance:IsA("BasePart") then
        local decal = children[1]
        decal.Face = req.targetFace or Enum.NormalId.Top
        decal.Parent = req.targetInstance
        loaded:Destroy()
        pushUndo(player, { kind = "destroy", instance = decal, label = "Decal " .. tostring(assetId) })
        return { Ok = true, Message = "Applied decal " .. tostring(assetId) .. "." }
    end

    -- Handle Sound by placing a small speaker part
    if #children == 1 and children[1]:IsA("Sound") then
        local speaker = Instance.new("Part")
        speaker.Name = "Audio_" .. tostring(assetId)
        speaker.Size = Vector3.new(2, 2, 2)
        speaker.Color = Color3.fromRGB(35, 38, 45)
        speaker.Material = Enum.Material.SmoothPlastic
        speaker.Anchored = true
        local snd = children[1]
        snd.Looped = true
        snd.Parent = speaker
        loaded:Destroy()
        tagSpawned(speaker, player.UserId, assetId)
        speaker.Parent = workspace
        placeInstanceAt(speaker, pos, normal)
        pcall(function() snd:Play() end)
        pushUndo(player, { kind = "destroy", instance = speaker, label = speaker.Name })
        return { Ok = true, Message = "Spawned audio " .. tostring(assetId) .. "." }
    end

    -- Handle Gear / Tool
    local firstTool = nil
    for _, c in ipairs(children) do
        if c:IsA("Tool") or c:IsA("HopperBin") then
            firstTool = c
            break
        end
    end
    if firstTool and req.toBackpack ~= false then
        local bp = player:FindFirstChildOfClass("Backpack")
        if bp then
            firstTool.Parent = bp
            loaded:Destroy()
            pushUndo(player, { kind = "destroy", instance = firstTool, label = firstTool.Name })
            return { Ok = true, Message = "Equipped " .. firstTool.Name .. " to Backpack." }
        end
    end

    -- Unwrap single Model/BasePart/Accessory, otherwise keep container Model
    local target = loaded
    if #children == 1 and (children[1]:IsA("Model") or children[1]:IsA("BasePart") or children[1]:IsA("Accessory") or children[1]:IsA("Hat")) then
        target = children[1]
        target.Parent = workspace
        loaded:Destroy()
    else
        loaded.Name = "Asset_" .. tostring(assetId)
        loaded.Parent = workspace
    end

    -- Equip hat/accessory if requested, otherwise place in world
    if (target:IsA("Accessory") or target:IsA("Hat")) and req.equipAccessory and player.Character then
        target.Parent = player.Character
        pushUndo(player, { kind = "destroy", instance = target, label = target.Name })
        return { Ok = true, Message = "Equipped " .. target.Name .. "." }
    end

    tagSpawned(target, player.UserId, assetId)
    placeInstanceAt(target, pos, normal)
    pushUndo(player, { kind = "destroy", instance = target, label = target.Name })
    return { Ok = true, Message = "Spawned " .. target.Name .. " (" .. tostring(assetId) .. ")." }
end)

RegisterFunc("ToolAction", function(player, req)
    if not hasCap(player, "Tools") then
        return { Ok = false, Message = "Unauthorized." }
    end
    if type(req) ~= "table" or type(req.action) ~= "string" then
        return { Ok = false, Message = "Invalid tool request." }
    end

    local action = req.action
    if action == "undo" then
        local ok, msg = performUndo(player)
        return { Ok = ok, Message = msg }
    elseif action == "cleanup" then
        local cleanAll = req.all == true
        local count = 0
        for _, inst in ipairs(CollectionService:GetTagged(SPAWN_TAG)) do
            if cleanAll or getOwnerId(inst) == player.UserId then
                pcall(function() inst:Destroy() end)
                count = count + 1
            end
        end
        return { Ok = true, Message = "Cleaned up " .. tostring(count) .. " object(s)." }
    end

    local target = req.target
    if typeof(target) ~= "Instance" or not target:IsDescendantOf(workspace) then
        return { Ok = false, Message = "No valid target." }
    end
    if Players:GetPlayerFromCharacter(target) or (target.Parent and Players:GetPlayerFromCharacter(target.Parent)) then
        if action == "remover" then
            return { Ok = false, Message = "Cannot remove a player character." }
        end
    end

    if action == "remover" then
        local isSpawned, spawnRoot = isSpawnedInstance(target)
        if req.spawnedOnly ~= false and not isSpawned then
            return { Ok = false, Message = "Target is not a spawned prop (turn off 'Spawned Only' to remove map parts)." }
        end
        local toRemove = (isSpawned and spawnRoot) or (req.wholeModel and getTargetRoot(target)) or target
        local origParent = toRemove.Parent
        toRemove.Parent = UndoBin
        pushUndo(player, { kind = "remove", instance = toRemove, originalParent = origParent, label = toRemove.Name })
        return { Ok = true, Message = "Removed " .. toRemove.Name .. "." }

    elseif action == "freeze" then
        local parts = getParts(target, req.wholeModel ~= false)
        if #parts == 0 then return { Ok = false, Message = "No parts found." } end
        local newAnchored = req.anchored
        if newAnchored == nil then
            newAnchored = not parts[1].Anchored
        end
        local saved = {}
        for _, p in ipairs(parts) do
            saved[#saved + 1] = { instance = p, props = { Anchored = p.Anchored } }
            p.Anchored = newAnchored
            if newAnchored then
                pcall(function() p.AssemblyLinearVelocity = Vector3.new(); p.AssemblyAngularVelocity = Vector3.new() end)
            end
        end
        pushUndo(player, { kind = "restore_props", items = saved, label = newAnchored and "Freeze" or "Unfreeze" })
        return { Ok = true, Message = (newAnchored and "Froze " or "Unfroze ") .. tostring(#parts) .. " part(s)." }

    elseif action == "paint" then
        local parts = getParts(target, req.wholeModel == true)
        if #parts == 0 then return { Ok = false, Message = "No parts found." } end
        local saved = {}
        local matEnum = nil
        if type(req.material) == "string" and req.material ~= "" and Enum.Material[req.material] then
            matEnum = Enum.Material[req.material]
        end
        for _, p in ipairs(parts) do
            saved[#saved + 1] = { instance = p, props = { Color = p.Color, Material = p.Material } }
            if typeof(req.color) == "Color3" then
                p.Color = req.color
            end
            if matEnum then
                p.Material = matEnum
            end
        end
        pushUndo(player, { kind = "restore_props", items = saved, label = "Paint" })
        return { Ok = true, Message = "Painted " .. tostring(#parts) .. " part(s)." }

    elseif action == "scale" then
        local factor = tonumber(req.factor) or 1.25
        factor = math.clamp(factor, 0.2, 5)
        local root = req.wholeModel and getTargetRoot(target) or target
        if root:IsA("Model") and root.ScaleTo then
            local prev = root:GetScale()
            local ok = pcall(function() root:ScaleTo(math.clamp(prev * factor, 0.1, 20)) end)
            if ok then
                return { Ok = true, Message = "Scaled " .. root.Name .. "." }
            end
        end
        local parts = getParts(target, false)
        if #parts == 0 then return { Ok = false, Message = "No parts to scale." } end
        local saved = {}
        for _, p in ipairs(parts) do
            saved[#saved + 1] = { instance = p, props = { Size = p.Size } }
            p.Size = p.Size * factor
        end
        pushUndo(player, { kind = "restore_props", items = saved, label = "Scale" })
        return { Ok = true, Message = "Scaled part by " .. string.format("%.2fx", factor) .. "." }

    elseif action == "light" then
        if not target:IsA("BasePart") then return { Ok = false, Message = "Click a part to add a light." } end
        local light = Instance.new("PointLight")
        light.Brightness = tonumber(req.brightness) or 2
        light.Range = tonumber(req.range) or 24
        light.Color = typeof(req.color) == "Color3" and req.color or Color3.fromRGB(255, 244, 214)
        light.Parent = target
        pushUndo(player, { kind = "destroy", instance = light, label = "Light" })
        return { Ok = true, Message = "Added PointLight to " .. target.Name .. "." }

    elseif action == "duplicate" then
        local root = getTargetRoot(target)
        if not root then return { Ok = false, Message = "Cannot duplicate target." } end
        local prevArch = root.Archivable
        root.Archivable = true
        local clone = root:Clone()
        root.Archivable = prevArch
        if not clone then return { Ok = false, Message = "Failed to clone object." } end
        tagSpawned(clone, player.UserId, nil)
        clone.Parent = workspace
        local pos = typeof(req.position) == "Vector3" and req.position or (target:IsA("BasePart") and (target.Position + Vector3.new(0, 4, 0)) or Vector3.new(0, 5, 0))
        placeInstanceAt(clone, pos, req.normal)
        pushUndo(player, { kind = "destroy", instance = clone, label = "Duplicate " .. clone.Name })
        return { Ok = true, Message = "Duplicated " .. clone.Name .. "." }

    elseif action == "weld" or action == "rope" or action == "hinge" or action == "spring" then
        local p0 = target
        local p1 = req.target2
        if not p0:IsA("BasePart") or typeof(p1) ~= "Instance" or not p1:IsA("BasePart") or p0 == p1 then
            return { Ok = false, Message = "Select two different parts." }
        end
        if action == "weld" then
            local w = Instance.new("WeldConstraint")
            w.Part0 = p0
            w.Part1 = p1
            w.Parent = p0
            pushUndo(player, { kind = "destroy", instance = w, label = "Weld" })
            return { Ok = true, Message = "Welded " .. p0.Name .. " to " .. p1.Name .. "." }
        end
        local a0 = Instance.new("Attachment")
        a0.WorldPosition = typeof(req.pos1) == "Vector3" and req.pos1 or p0.Position
        a0.Parent = p0
        local a1 = Instance.new("Attachment")
        a1.WorldPosition = typeof(req.pos2) == "Vector3" and req.pos2 or p1.Position
        a1.Parent = p1
        local constraint
        if action == "rope" then
            constraint = Instance.new("RopeConstraint")
            constraint.Visible = true
            constraint.Length = (a0.WorldPosition - a1.WorldPosition).Magnitude + 1
        elseif action == "hinge" then
            constraint = Instance.new("HingeConstraint")
        else
            constraint = Instance.new("SpringConstraint")
            constraint.Visible = true
            constraint.FreeLength = math.max(1, (a0.WorldPosition - a1.WorldPosition).Magnitude)
        end
        constraint.Attachment0 = a0
        constraint.Attachment1 = a1
        constraint.Parent = p0
        pushUndo(player, { kind = "destroy_list", instances = { constraint, a0, a1 }, label = action })
        return { Ok = true, Message = "Created " .. action .. " between " .. p0.Name .. " and " .. p1.Name .. "." }

    elseif action == "physgun_move" then
        local root = req.wholeModel and getTargetRoot(target) or target
        if typeof(req.cframe) ~= "CFrame" then
            return { Ok = false, Message = "Missing CFrame." }
        end
        local parts = getParts(root, false)
        for _, p in ipairs(parts) do
            p.Anchored = true
            pcall(function() p.AssemblyLinearVelocity = Vector3.new(); p.AssemblyAngularVelocity = Vector3.new() end)
        end
        if root:IsA("Model") then
            local moved = pcall(function() root:PivotTo(req.cframe) end)
            if not moved then pcall(function() root:MoveTo(req.cframe.Position) end) end
        elseif root:IsA("BasePart") then
            root.CFrame = req.cframe
        end
        return { Ok = true }

    elseif action == "physgun_release" then
        local root = req.wholeModel and getTargetRoot(target) or target
        local parts = getParts(root, false)
        local anchored = req.freeze == true
        for _, p in ipairs(parts) do
            p.Anchored = anchored
            if anchored then
                pcall(function() p.AssemblyLinearVelocity = Vector3.new(); p.AssemblyAngularVelocity = Vector3.new() end)
            end
        end
        return { Ok = true, Message = anchored and "Frozen." or "Released." }
    end

    return { Ok = false, Message = "Unknown tool action: " .. action }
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
