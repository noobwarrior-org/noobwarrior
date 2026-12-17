-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Sandbox
-- File: Common.luau
-- Description: Common functions for sandbox plugin
-- Started by: Hattozo
-- Started on: 12/17/2026
-- ////////////////////////////////////////////////////////////////////////////////
local Players = game:GetService("Players")
local Player = Players.LocalPlayer
local PlayerGui = Player:WaitForChild("PlayerGui")

local Common = {}

local Gui = nil

-- reason why these functions exist is for backwards compatability with older engines.
function Common.TryNew(className)
	local ok, instance = pcall(Instance.new, className)
	if ok then
		return instance
	end
	return nil
end

function Common.TrySet(instance, property, value)
	if instance == nil then
		return false
	end
	local ok = pcall(function()
		instance[property] = value
	end)
	return ok
end

function Common.FetchEnum(enumName, itemName)
	local ok, value = pcall(function()
		return Enum[enumName][itemName]
	end)
	if ok then
		return value
	end
	return nil
end

function Common.PickFont(names)
	for _, name in ipairs(names) do
		local ok, font = pcall(function()
			return Enum.Font[name]
		end)
		if ok and font then
			return font
		end
	end
	return Enum.Font.SourceSans
end

function Common.GetGui()
    if Gui then
		return Gui
	end
	Gui = Instance.new("ScreenGui")
	Gui.Name = "NoobWarriorSandbox"
	Gui.ResetOnSpawn = false
	Gui.ZIndexBehavior = Enum.ZIndexBehavior.Sibling
	Gui.DisplayOrder = 100
	Common.TrySet(Gui, "IgnoreGuiInset", true)
	Gui.Parent = PlayerGui
    return Gui
end

return Common
