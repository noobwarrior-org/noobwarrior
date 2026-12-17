-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Sandbox
-- File: SpawnMenu.luau
-- Description: The spawn menu!!!
-- Started by: Hattozo
-- Started on: 12/17/2026
-- ////////////////////////////////////////////////////////////////////////////////
local SpawnMenu = {}
local Common = require(script.Parent.Common)
local ContextActionService = game:GetService("ContextActionService")
local Players = game:GetService("Players")
local Player = Players.LocalPlayer
local PlayerGui = Player:WaitForChild("PlayerGui")

local function build()
    local gui = Common.GetGui()

    local menu = Instance.new("Frame")
    menu.Size = UDim2.new(0.5, 0, 0.5, 0)
    menu.Visible = false
    menu.Parent = gui

    ContextActionService:BindAction("NWSandboxToggleSpawnMenu", function(actionName, inputState, inputObject)
        if actionName == "NWSandboxToggleSpawnMenu" and inputState == Enum.UserInputState.Begin then
            menu.Visible = not menu.Visible
        end
    end, false, Enum.KeyCode.Q)

    return menu
end

function SpawnMenu.Open()
    local menu = build()
end

return SpawnMenu
