-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Overlay
-- File: CommandRegistry.lua
-- Description: ModuleScript-based admin command registry and execution context.
-- ////////////////////////////////////////////////////////////////////////////////
local Players = game:GetService("Players")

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

local function getCharacterRoot(player)
    local char = player and player.Character
    if not char then return nil end
    return char:FindFirstChild("HumanoidRootPart") or char:FindFirstChild("Torso") or char.PrimaryPart
end

local function getHumanoid(player)
    local char = player and player.Character
    return char and char:FindFirstChildOfClass("Humanoid") or nil
end

local CommandContext = {}
CommandContext.__index = CommandContext

function CommandContext:ResolveTargets(selector)
    return resolveTargets(self.Executor, selector)
end

function CommandContext:GetCharacterRoot(player)
    return getCharacterRoot(player or self.Executor)
end

function CommandContext:GetHumanoid(player)
    return getHumanoid(player or self.Executor)
end

function CommandContext:GetCommands()
    return self.Registry:GetCommands()
end

function CommandContext:PerformUndo()
    local fn = self.Registry._deps.performUndo
    if not fn then
        return false, "Undo is unavailable."
    end
    return fn(self.Executor)
end

function CommandContext:CleanupSpawned(cleanAll)
    local fn = self.Registry._deps.cleanupSpawned
    if not fn then
        return 0
    end
    return fn(self.Executor, cleanAll == true)
end

local CommandRegistry = {}
CommandRegistry.__index = CommandRegistry

function CommandRegistry.new(deps)
    local self = setmetatable({}, CommandRegistry)
    self._commands = {}
    self._ordered = {}
    self._deps = deps or {}
    return self
end

function CommandRegistry:RegisterCommand(defOrModule)
    local def = defOrModule
    if typeof(defOrModule) == "Instance" then
        if not defOrModule:IsA("ModuleScript") then
            return false
        end
        local ok, loaded = pcall(require, defOrModule)
        if not ok then
            warn("NoobWarriorOverlay: failed to load command '" .. defOrModule.Name .. "': " .. tostring(loaded))
            return false
        end
        def = loaded
    end

    if type(def) ~= "table" or type(def.Name) ~= "string" or type(def.Run) ~= "function" then
        warn("NoobWarriorOverlay: invalid command module (expected Name and Run)")
        return false
    end

    local primary = string.lower(def.Name)
    self._commands[primary] = def
    if type(def.Aliases) == "table" then
        for _, alias in ipairs(def.Aliases) do
            if type(alias) == "string" and alias ~= "" then
                self._commands[string.lower(alias)] = def
            end
        end
    end

    self._ordered[#self._ordered + 1] = def
    table.sort(self._ordered, function(a, b)
        return string.lower(a.Name) < string.lower(b.Name)
    end)
    return true
end

function CommandRegistry:RegisterCommandsIn(container)
    if not container then return end
    for _, child in ipairs(container:GetChildren()) do
        if child:IsA("ModuleScript") then
            self:RegisterCommand(child)
        elseif child:IsA("Folder") then
            self:RegisterCommandsIn(child)
        end
    end
end

function CommandRegistry:GetCommand(name)
    if type(name) ~= "string" then return nil end
    return self._commands[string.lower(name)]
end

function CommandRegistry:GetCommands()
    return self._ordered
end

function CommandRegistry:Execute(player, rawInput)
    local hasCap = self._deps.hasCap
    if hasCap and not hasCap(player, "Console") then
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
    local def = cmdName and self:GetCommand(cmdName) or nil
    if not def then
        return {
            Ok = false,
            Lines = { { Type = "Error", Message = "Unknown command '" .. tostring(cmdName) .. "'. Type 'help' for commands." } },
        }
    end
    if def.Capability and hasCap and not hasCap(player, def.Capability) then
        return {
            Ok = false,
            Lines = { { Type = "Error", Message = "Permission denied for '" .. cmdName .. "'." } },
        }
    end

    local args = splitArgs(rest or "")
    local context = setmetatable({
        Executor = player,
        Command = def,
        CommandName = cmdName,
        RawText = trimmed,
        RawArgs = rest or "",
        Args = args,
        Registry = self,
    }, CommandContext)

    local callOk, ok, result = pcall(def.Run, context, args)
    if not callOk then
        return {
            Ok = false,
            Lines = { { Type = "Error", Message = "Command error: " .. tostring(ok) } },
        }
    end
    if type(result) == "table" then
        return { Ok = ok == true, Lines = result }
    end
    return {
        Ok = ok == true,
        Lines = { { Type = ok and "Info" or "Error", Message = tostring(result or "") } },
    }
end

return CommandRegistry
