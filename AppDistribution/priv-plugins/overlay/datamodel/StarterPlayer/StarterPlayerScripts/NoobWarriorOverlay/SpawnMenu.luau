-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Overlay
-- File: SpawnMenu.luau
-- Description: Builds the spawn menu
-- Started by: Hattozo
-- Started on: 12/15/2026
-- ////////////////////////////////////////////////////////////////////////////////
local SpawnMenu = {}
local Common = require(script.Parent.Common)

local modalSink

local function build()
	modalSink = Instance.new("TextButton")
	modalSink.Name = "ModalCursorUnlock"
	modalSink.Text = ""
	modalSink.BackgroundTransparency = 1
	modalSink.BorderSizePixel = 0
	modalSink.Size = UDim2.new(0, 0, 0, 0)
	modalSink.Visible = false
	Common.TrySet(modalSink, "Modal", true)
	modalSink.Parent = Common.GetOverlayGui()
end

function SpawnMenu.Start()
	build()
end

return SpawnMenu