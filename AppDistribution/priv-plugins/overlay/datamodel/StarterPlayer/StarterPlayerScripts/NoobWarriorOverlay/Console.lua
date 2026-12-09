-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Overlay
-- File: Console.lua
-- Description: Builds the in-game console window and runs its commands.
-- Started by: Hattozo
-- Started on: 12/9/2026
-- ////////////////////////////////////////////////////////////////////////////////
local UserInputService = game:GetService("UserInputService")
local TweenService = game:GetService("TweenService")
local TextService = game:GetService("TextService")

local Console = {}

local Theme = {
    Background = Color3.fromRGB(30, 32, 36),
    SurfaceSunken = Color3.fromRGB(22, 23, 27),
    Surface = Color3.fromRGB(43, 45, 51),
    SurfaceHover = Color3.fromRGB(56, 58, 65),
    SurfaceRaised = Color3.fromRGB(63, 66, 73),
    Text = Color3.fromRGB(245, 246, 248),
    TextMuted = Color3.fromRGB(154, 159, 168),
    TextDim = Color3.fromRGB(205, 209, 216),
    Accent = Color3.fromRGB(51, 95, 255),
    AccentHover = Color3.fromRGB(84, 121, 255),
    AccentPress = Color3.fromRGB(39, 74, 209),
    Error = Color3.fromRGB(255, 128, 128),
    Warning = Color3.fromRGB(255, 196, 107),
    Info = Color3.fromRGB(169, 196, 255),
}

local Metrics = {
    HeaderHeight = 44,
    Padding = 12,
    Gap = 8,
    OutputTop = 52,
    InputHeight = 34,
    BottomPadding = 10,
    InputWidthCut = 112,
    RunWidth = 80,
    LineSize = 13,
    LineHeight = 17,
}

local function tryNew(className)
    local ok, instance = pcall(Instance.new, className)
    if ok then
        return instance
    end
    return nil
end

local function trySet(instance, property, value)
    if instance == nil then
        return false
    end
    local ok = pcall(function()
        instance[property] = value
    end)
    return ok
end

local function fetchEnum(enumName, itemName)
    local ok, value = pcall(function()
        return Enum[enumName][itemName]
    end)
    if ok then
        return value
    end
    return nil
end

local function pickFont(names)
    for _, name in ipairs(names) do
        local ok, font = pcall(function()
            return Enum.Font[name]
        end)
        if ok and font then
            return font
        end
    end
    return Enum.Font.Gotham
end

local FontMedium = pickFont({ "BuilderSansMedium", "GothamMedium", "GothamBold" })
local FontBold = pickFont({ "BuilderSansBold", "GothamBold" })
local FontMono = pickFont({ "RobotoMono", "Code" })

local AutomaticSizeX = fetchEnum("AutomaticSize", "X")
local AutomaticSizeY = fetchEnum("AutomaticSize", "Y")
local StrokeBorderMode = fetchEnum("ApplyStrokeMode", "Border")
local ShadowShapeMode = fetchEnum("ApplyShadowMode", "Shape")
local ScrollingDirectionY = fetchEnum("ScrollingDirection", "Y")

local hasAutomaticSize = false
local supportsRichText = false
do
    local probe = Instance.new("TextLabel")
    if AutomaticSizeY then
        local ok = pcall(function()
            probe.AutomaticSize = AutomaticSizeY
        end)
        hasAutomaticSize = ok and probe.AutomaticSize == AutomaticSizeY
    end
    local okRich = pcall(function()
        probe.RichText = true
    end)
    if okRich then
        supportsRichText = probe.RichText == true
    end
    probe:Destroy()
end

local function addCorner(parent, radius)
    local corner = tryNew("UICorner")
    if corner then
        corner.CornerRadius = radius
        corner.Parent = parent
    end
    return corner
end

local function addPixelCorner(parent, pixels)
    return addCorner(parent, UDim.new(0, pixels))
end

local function hex(color)
    return string.format(
        "#%02X%02X%02X",
        math.floor(color.R * 255 + 0.5),
        math.floor(color.G * 255 + 0.5),
        math.floor(color.B * 255 + 0.5)
    )
end

local function escapeRich(text)
    text = string.gsub(text, "&", "&amp;")
    text = string.gsub(text, "<", "&lt;")
    text = string.gsub(text, ">", "&gt;")
    return text
end

local KindColors = {
    Output = Theme.TextDim,
    Info = Theme.Info,
    Warning = Theme.Warning,
    Error = Theme.Error,
    Input = Theme.Text,
}

local DEFAULT_SIZE = Vector2.new(680, 400)
local MIN_SIZE = Vector2.new(480, 280)
local SCREEN_MARGIN = 16
local EDGE_VISIBLE = 40

local parent
local remotes
local hasHostShell = false
local toggleKeyName = "F1"

local delayThread = (task and task.delay) or delay
local deferThread = (task and task.defer) or spawn

local gui
local modalSink
local panel
local header
local title
local tabBar
local closeButton
local output
local inputFrame
local inputBox
local runBtn
local grip
local gameServerTab
local shellTab

local tabEntries = {}
local activeTab = "server"
local buffers = { server = {}, host = {} }
local histories = { server = {}, host = {} }
local historyIndex = { server = 0, host = 0 }
local lineOrder = 0
local hasCentered = false
local isOpen = false
local reflowLines = nil

local function viewportSize()
    local size
    local ok = pcall(function()
        size = gui.AbsoluteSize
    end)
    if ok and size and size.X > 0 and size.Y > 0 then
        return size
    end

    local camera = workspace.CurrentCamera
    if camera then
        local okCamera, cameraSize = pcall(function()
            return camera.ViewportSize
        end)
        if okCamera and cameraSize and cameraSize.X > 0 and cameraSize.Y > 0 then
            return cameraSize
        end
    end

    return Vector2.new(1280, 720)
end

local function clampSize(width, height)
    local viewport = viewportSize()
    local maxWidth = math.max(MIN_SIZE.X, viewport.X - SCREEN_MARGIN * 2)
    local maxHeight = math.max(MIN_SIZE.Y, viewport.Y - SCREEN_MARGIN * 2)
    return Vector2.new(
        math.clamp(width, MIN_SIZE.X, maxWidth),
        math.clamp(height, MIN_SIZE.Y, maxHeight)
    )
end

local function clampWindowPosition(position, size)
    local viewport = viewportSize()
    local minX = math.min(0, EDGE_VISIBLE - size.X)
    local minY = math.min(0, EDGE_VISIBLE - size.Y)
    local maxX = math.max(0, viewport.X - EDGE_VISIBLE)
    local maxY = math.max(0, viewport.Y - EDGE_VISIBLE)
    return Vector2.new(
        math.clamp(position.X, minX, maxX),
        math.clamp(position.Y, minY, maxY)
    )
end

local function currentPosition()
    local viewport = viewportSize()
    return Vector2.new(
        panel.Position.X.Scale * viewport.X + panel.Position.X.Offset,
        panel.Position.Y.Scale * viewport.Y + panel.Position.Y.Offset
    )
end

local function applyPosition(position)
    local clamped = clampWindowPosition(position, panel.AbsoluteSize)
    panel.Position = UDim2.fromOffset(math.floor(clamped.X), math.floor(clamped.Y))
end

local function resizeTo(size)
    local clamped = clampSize(size.X, size.Y)
    panel.Size = UDim2.fromOffset(math.floor(clamped.X), math.floor(clamped.Y))
    applyPosition(currentPosition())
    if reflowLines then
        reflowLines()
    end
end

local function styleTab(entry)
    local button = entry.button
    if entry.id == activeTab then
        button.BackgroundTransparency = 0
        button.BackgroundColor3 = Theme.SurfaceRaised
        button.TextColor3 = Theme.Text
    elseif entry.hovered then
        button.BackgroundTransparency = 0
        button.BackgroundColor3 = Theme.SurfaceHover
        button.TextColor3 = Theme.Text
    else
        button.BackgroundTransparency = 1
        button.TextColor3 = Theme.TextMuted
    end
end

local function styleAllTabs()
    for _, entry in ipairs(tabEntries) do
        styleTab(entry)
    end
end

local function createTab(id, text, width, order)
    local button = Instance.new("TextButton")
    button.Name = id .. "Tab"
    button.Text = text
    button.Font = FontMedium
    button.TextSize = 12
    button.TextColor3 = Theme.TextMuted
    button.BackgroundTransparency = 1
    button.BackgroundColor3 = Theme.SurfaceRaised
    button.BorderSizePixel = 0
    button.AutoButtonColor = false
    button.Size = UDim2.fromOffset(width, 24)
    button.LayoutOrder = order
    button.ZIndex = 7
    button.Parent = tabBar

    addPixelCorner(button, 6)

    local entry = { id = id, button = button, hovered = false }
    tabEntries[#tabEntries + 1] = entry

    button.MouseEnter:Connect(function()
        entry.hovered = true
        styleTab(entry)
    end)
    button.MouseLeave:Connect(function()
        entry.hovered = false
        styleTab(entry)
    end)

    return button
end

local function updateCanvasFallback()
    if hasAutomaticSize then
        return
    end
    local height = 16
    for _, child in ipairs(output:GetChildren()) do
        if child:IsA("TextLabel") then
            height = height + child.Size.Y.Offset + 1
        end
    end
    output.CanvasSize = UDim2.fromOffset(0, height)
end

local function scrollBottom()
    pcall(function()
        output.CanvasPosition = Vector2.new(0, math.max(0, output.AbsoluteCanvasSize.Y))
    end)
end

local function measureLineHeight(plainText)
    local unformatted = string.gsub(tostring(plainText or ""), "<[^>]+>", "")
    unformatted = string.gsub(unformatted, "&lt;", "<")
    unformatted = string.gsub(unformatted, "&gt;", ">")
    unformatted = string.gsub(unformatted, "&amp;", "&")
    local width = output.AbsoluteSize.X - 16
    if width <= 0 then
        width = panel.AbsoluteSize.X - 32
    end
    if width <= 0 then
        width = 400
    end
    local ok, bounds = pcall(function()
        return TextService:GetTextSize(unformatted, Metrics.LineSize, FontMono, Vector2.new(width, 100000))
    end)
    if ok and bounds then
        return math.max(Metrics.LineHeight, bounds.Y + 1)
    end
    return Metrics.LineHeight
end

local function makeLine(message, kind)
    lineOrder = lineOrder + 1

    local label = Instance.new("TextLabel")
    label.Name = "Line_" .. tostring(lineOrder)
    label.LayoutOrder = lineOrder
    label.BackgroundTransparency = 1
    label.TextSize = Metrics.LineSize
    label.Font = FontMono
    label.TextColor3 = KindColors[kind] or KindColors.Output
    label.Text = tostring(message or "")
    if supportsRichText then
        trySet(label, "RichText", kind == "Input")
    end
    label.TextWrapped = true
    label.TextXAlignment = Enum.TextXAlignment.Left
    label.TextYAlignment = Enum.TextYAlignment.Top
    label.ZIndex = 2

    if hasAutomaticSize then
        label.Size = UDim2.new(1, 0, 0, Metrics.LineHeight)
        trySet(label, "AutomaticSize", AutomaticSizeY)
    else
        label.Size = UDim2.new(1, 0, 0, measureLineHeight(label.Text))
    end

    label.Parent = output
end

local function appendLine(tab, message, kind)
    local entry = { Message = tostring(message or ""), Kind = kind or "Output" }
    local buffer = buffers[tab]
    buffer[#buffer + 1] = entry
    if #buffer > 250 then
        table.remove(buffer, 1)
        if tab == activeTab then
            local oldest, oldestOrder = nil, nil
            for _, child in ipairs(output:GetChildren()) do
                if child:IsA("TextLabel") and (oldestOrder == nil or child.LayoutOrder < oldestOrder) then
                    oldest, oldestOrder = child, child.LayoutOrder
                end
            end
            if oldest then
                oldest:Destroy()
            end
        end
    end
    if tab == activeTab then
        makeLine(entry.Message, entry.Kind)
        updateCanvasFallback()
        scrollBottom()
    end
end

local function renderTab()
    for _, child in ipairs(output:GetChildren()) do
        if child:IsA("TextLabel") then
            child:Destroy()
        end
    end
    for _, entry in ipairs(buffers[activeTab]) do
        makeLine(entry.Message, entry.Kind)
    end
    updateCanvasFallback()
    scrollBottom()
    styleAllTabs()
end

local function echoMessage(tab, text)
    local promptText = tab == "server" and "server" or "shell"
    if supportsRichText then
        return '<font color="'
            .. hex(Theme.TextMuted)
            .. '">'
            .. promptText
            .. "&gt;</font> <font color=\""
            .. hex(Theme.Text)
            .. '">'
            .. escapeRich(text)
            .. "</font>"
    end
    return promptText .. "> " .. text
end

local function execute(cmdText)
    local trimmed = string.match(cmdText or "", "^%s*(.-)%s*$")
    if trimmed == "" then
        return
    end

    local tab = activeTab
    local hist = histories[tab]
    if hist[#hist] ~= trimmed then
        hist[#hist + 1] = trimmed
    end
    historyIndex[tab] = #hist + 1

    appendLine(tab, echoMessage(tab, trimmed), "Input")

    if tab == "server" then
        local ok, res = pcall(remotes.RunAdminCommand.InvokeServer, remotes.RunAdminCommand, trimmed)
        if not ok then
            appendLine(tab, "Error: " .. tostring(res), "Error")
        elseif type(res) == "table" and type(res.Lines) == "table" then
            for _, line in ipairs(res.Lines) do
                appendLine(tab, line.Message or "", line.Type or "Output")
            end
        end
    else
        local ok, res = pcall(remotes.RunHostCommand.InvokeServer, remotes.RunHostCommand, trimmed)
        if not ok then
            appendLine(tab, "Error: " .. tostring(res), "Error")
        elseif type(res) == "table" then
            local out = tostring(res.Output or "")
            local kind = res.Ok and "Info" or "Error"
            if out ~= "" then
                for line in string.gmatch(out .. "\n", "(.-)\n") do
                    if line ~= "" then
                        appendLine(tab, line, kind)
                    end
                end
            elseif not res.Ok then
                appendLine(tab, "(failed)", "Error")
            end
        end
    end
end

local function submit()
    local text = inputBox.Text
    inputBox.Text = ""
    execute(text)
end

local function showWindow()
    if isOpen then
        return
    end
    isOpen = true
    if modalSink then
        modalSink.Visible = true
    end
    panel.Visible = true
end

local function hideWindow()
    if not isOpen then
        return
    end
    isOpen = false
    inputBox:ReleaseFocus()
    if modalSink then
        modalSink.Visible = false
    end
    panel.Visible = false
end

local function inputPosition(input)
    return Vector2.new(input.Position.X, input.Position.Y)
end

local function pointerPosition(input, move)
    if input.UserInputType == Enum.UserInputType.Touch then
        return inputPosition(move)
    end
    local ok, location = pcall(function()
        return UserInputService:GetMouseLocation()
    end)
    if ok and location then
        return location
    end
    return inputPosition(move)
end

local stopActivePointer = nil

local function trackPointer(input, onMove)
    if stopActivePointer then
        stopActivePointer()
    end

    local startPointer = pointerPosition(input, input)
    local moveConnection
    local endConnection

    local function stop()
        if moveConnection then
            moveConnection:Disconnect()
            moveConnection = nil
        end
        if endConnection then
            endConnection:Disconnect()
            endConnection = nil
        end
        if stopActivePointer == stop then
            stopActivePointer = nil
        end
    end

    moveConnection = UserInputService.InputChanged:Connect(function(move)
        if move.UserInputType ~= Enum.UserInputType.MouseMovement and move.UserInputType ~= Enum.UserInputType.Touch then
            return
        end
        onMove(pointerPosition(input, move) - startPointer)
    end)

    endConnection = UserInputService.InputEnded:Connect(function(released)
        if released ~= input and released.UserInputType ~= input.UserInputType then
            return
        end
        stop()
    end)

    stopActivePointer = stop
end

pcall(function()
    UserInputService.WindowFocusReleased:Connect(function()
        if stopActivePointer then
            stopActivePointer()
        end
    end)
end)

local function centerOnce()
    if hasCentered then
        return
    end
    local viewport = viewportSize()
    if viewport.X <= 0 or viewport.Y <= 0 then
        return
    end
    hasCentered = true
    resizeTo(panel.AbsoluteSize)
    applyPosition((viewport - panel.AbsoluteSize) / 2)
end

local function build()
    gui = Instance.new("ScreenGui")
    gui.Name = "NoobWarriorOverlay"
    gui.ResetOnSpawn = false
    gui.ZIndexBehavior = Enum.ZIndexBehavior.Sibling
    gui.DisplayOrder = 100
    trySet(gui, "IgnoreGuiInset", true)
    gui.Parent = parent

    modalSink = Instance.new("TextButton")
    modalSink.Name = "ModalCursorUnlock"
    modalSink.Text = ""
    modalSink.BackgroundTransparency = 1
    modalSink.BorderSizePixel = 0
    modalSink.Size = UDim2.new(0, 0, 0, 0)
    modalSink.Visible = false
    trySet(modalSink, "Modal", true)
    modalSink.Parent = gui

    panel = Instance.new("Frame")
    panel.Name = "ConsoleFrame"
    panel.BackgroundColor3 = Theme.Background
    panel.BorderSizePixel = 0
    panel.Visible = false
    panel.Active = true
    panel.Parent = gui

    addPixelCorner(panel, 14)

    local shadow = tryNew("UIShadow")
    if shadow then
        local configured = trySet(shadow, "BlurRadius", UDim.new(0, 22))
        configured = trySet(shadow, "Color", Color3.fromRGB(0, 0, 0)) and configured
        trySet(shadow, "Offset", UDim2.fromOffset(0, 5))
        trySet(shadow, "Spread", UDim2.fromOffset(0, 0))
        trySet(shadow, "Transparency", 0.5)
        trySet(shadow, "ShowBehindParent", false)
        if ShadowShapeMode then
            trySet(shadow, "Mode", ShadowShapeMode)
        end
        if configured then
            shadow.Parent = panel
        end
    end

    local stroke = tryNew("UIStroke")
    if stroke then
        stroke.Color = Color3.fromRGB(255, 255, 255)
        trySet(stroke, "Transparency", 0.9)
        trySet(stroke, "Thickness", 1)
        if StrokeBorderMode then
            trySet(stroke, "ApplyStrokeMode", StrokeBorderMode)
        end
        stroke.Parent = panel
    end

    local initialSize = clampSize(DEFAULT_SIZE.X, DEFAULT_SIZE.Y)
    panel.Size = UDim2.fromOffset(initialSize.X, initialSize.Y)
    panel.Position = UDim2.new(0.5, -initialSize.X / 2, 0.5, -initialSize.Y / 2)

    header = Instance.new("Frame")
    header.Name = "Header"
    header.BackgroundTransparency = 1
    header.BorderSizePixel = 0
    header.Size = UDim2.new(1, 0, 0, Metrics.HeaderHeight)
    header.Active = true
    header.ZIndex = 5
    header.Parent = panel

    title = Instance.new("TextLabel")
    title.Name = "Title"
    title.BackgroundTransparency = 1
    title.Text = "Console"
    title.Font = FontBold
    title.TextSize = 17
    title.TextColor3 = Theme.Text
    title.TextXAlignment = Enum.TextXAlignment.Left
    title.TextYAlignment = Enum.TextYAlignment.Center
    title.Position = UDim2.new(0, 16, 0, 0)
    title.Size = UDim2.new(1, -240, 1, 0)
    title.ZIndex = 6
    title.Parent = header

    tabBar = Instance.new("Frame")
    tabBar.Name = "Tabs"
    tabBar.BackgroundColor3 = Theme.SurfaceSunken
    tabBar.BorderSizePixel = 0
    tabBar.AnchorPoint = Vector2.new(1, 0)
    tabBar.Position = UDim2.new(1, -46, 0, 8)
    tabBar.Size = UDim2.new(0, 0, 0, 28)
    tabBar.ZIndex = 6
    tabBar.Parent = header

    addPixelCorner(tabBar, 9)

    local tabPadding = Instance.new("UIPadding")
    tabPadding.PaddingTop = UDim.new(0, 2)
    tabPadding.PaddingBottom = UDim.new(0, 2)
    tabPadding.PaddingLeft = UDim.new(0, 2)
    tabPadding.PaddingRight = UDim.new(0, 2)
    tabPadding.Parent = tabBar

    local tabLayout = Instance.new("UIListLayout")
    tabLayout.FillDirection = Enum.FillDirection.Horizontal
    tabLayout.HorizontalAlignment = Enum.HorizontalAlignment.Left
    tabLayout.VerticalAlignment = Enum.VerticalAlignment.Center
    tabLayout.SortOrder = Enum.SortOrder.LayoutOrder
    tabLayout.Padding = UDim.new(0, 2)
    tabLayout.Parent = tabBar

    gameServerTab = createTab("server", "Game Server", 90, 1)
    shellTab = nil
    if hasHostShell then
        shellTab = createTab("host", "Shell", 56, 2)
    end

    do
        local width = 4
        for index, entry in ipairs(tabEntries) do
            width = width + entry.button.Size.X.Offset
            if index > 1 then
                width = width + 2
            end
        end
        tabBar.Size = UDim2.fromOffset(width, 28)
        if AutomaticSizeX then
            trySet(tabBar, "AutomaticSize", AutomaticSizeX)
        end
    end

    closeButton = Instance.new("TextButton")
    closeButton.Name = "CloseButton"
    closeButton.Text = ""
    closeButton.BackgroundTransparency = 1
    closeButton.BackgroundColor3 = Theme.SurfaceHover
    closeButton.BorderSizePixel = 0
    closeButton.AutoButtonColor = false
    closeButton.AnchorPoint = Vector2.new(1, 0)
    closeButton.Position = UDim2.new(1, -10, 0, 8)
    closeButton.Size = UDim2.fromOffset(28, 28)
    closeButton.ZIndex = 7
    closeButton.Parent = header

    addPixelCorner(closeButton, 7)

    for _, rotation in ipairs({ 45, -45 }) do
        local bar = Instance.new("Frame")
        bar.BackgroundColor3 = Theme.Text
        bar.BorderSizePixel = 0
        bar.AnchorPoint = Vector2.new(0.5, 0.5)
        bar.Position = UDim2.fromScale(0.5, 0.5)
        bar.Size = UDim2.fromOffset(12, 2)
        bar.Rotation = rotation
        bar.ZIndex = 8
        bar.Parent = closeButton

        addPixelCorner(bar, 1)
    end

    closeButton.MouseEnter:Connect(function()
        TweenService:Create(closeButton, TweenInfo.new(0.12), { BackgroundTransparency = 0 }):Play()
    end)
    closeButton.MouseLeave:Connect(function()
        TweenService:Create(closeButton, TweenInfo.new(0.12), { BackgroundTransparency = 1 }):Play()
    end)
    closeButton.Activated:Connect(hideWindow)

    output = Instance.new("ScrollingFrame")
    output.Name = "Output"
    output.BackgroundColor3 = Theme.SurfaceSunken
    output.BorderSizePixel = 0
    output.Position = UDim2.new(0, Metrics.Padding, 0, Metrics.OutputTop)
    output.Size = UDim2.new(1, -Metrics.Padding * 2, 1, -(Metrics.OutputTop + Metrics.InputHeight + Metrics.BottomPadding + Metrics.Gap))
    output.CanvasSize = UDim2.new()
    if hasAutomaticSize then
        trySet(output, "AutomaticCanvasSize", AutomaticSizeY)
    end
    output.ScrollBarThickness = 4
    output.ScrollBarImageColor3 = Theme.Text
    output.ScrollBarImageTransparency = 0.7
    if ScrollingDirectionY then
        trySet(output, "ScrollingDirection", ScrollingDirectionY)
    end
    output.ClipsDescendants = true
    output.ZIndex = 2
    output.Parent = panel

    addPixelCorner(output, 8)

    local outputPadding = Instance.new("UIPadding")
    outputPadding.PaddingLeft = UDim.new(0, 8)
    outputPadding.PaddingRight = UDim.new(0, 8)
    outputPadding.PaddingTop = UDim.new(0, 8)
    outputPadding.PaddingBottom = UDim.new(0, 8)
    outputPadding.Parent = output

    local outLayout = Instance.new("UIListLayout")
    outLayout.FillDirection = Enum.FillDirection.Vertical
    outLayout.HorizontalAlignment = Enum.HorizontalAlignment.Left
    outLayout.SortOrder = Enum.SortOrder.LayoutOrder
    outLayout.Padding = UDim.new(0, 1)
    outLayout.Parent = output

    inputFrame = Instance.new("Frame")
    inputFrame.Name = "InputBar"
    inputFrame.BackgroundColor3 = Theme.Surface
    inputFrame.BorderSizePixel = 0
    inputFrame.Position = UDim2.new(0, Metrics.Padding, 1, -(Metrics.BottomPadding + Metrics.InputHeight))
    inputFrame.Size = UDim2.new(1, -Metrics.InputWidthCut, 0, Metrics.InputHeight)
    inputFrame.ZIndex = 3
    inputFrame.Parent = panel

    addPixelCorner(inputFrame, 8)

    local prompt = Instance.new("TextLabel")
    prompt.Name = "Prompt"
    prompt.BackgroundTransparency = 1
    prompt.Text = ">"
    prompt.Font = FontMono
    prompt.TextSize = Metrics.LineSize
    prompt.TextColor3 = Theme.TextMuted
    prompt.TextXAlignment = Enum.TextXAlignment.Center
    prompt.Position = UDim2.new(0, 9, 0, 0)
    prompt.Size = UDim2.new(0, 11, 1, 0)
    prompt.ZIndex = 4
    prompt.Parent = inputFrame

    inputBox = Instance.new("TextBox")
    inputBox.Name = "Input"
    inputBox.Text = ""
    inputBox.PlaceholderText = "Enter command..."
    inputBox.PlaceholderColor3 = Theme.TextMuted
    inputBox.ClearTextOnFocus = false
    inputBox.Font = FontMono
    inputBox.TextSize = Metrics.LineSize
    inputBox.TextColor3 = Theme.Text
    inputBox.TextXAlignment = Enum.TextXAlignment.Left
    inputBox.TextYAlignment = Enum.TextYAlignment.Center
    inputBox.BackgroundTransparency = 1
    inputBox.Position = UDim2.new(0, 23, 0, 0)
    inputBox.Size = UDim2.new(1, -32, 1, 0)
    inputBox.ZIndex = 4
    inputBox.Parent = inputFrame

    runBtn = Instance.new("TextButton")
    runBtn.Name = "RunButton"
    runBtn.Text = "Run"
    runBtn.Font = FontMedium
    runBtn.TextSize = 13
    runBtn.TextColor3 = Theme.Text
    runBtn.BackgroundColor3 = Theme.Accent
    runBtn.BorderSizePixel = 0
    runBtn.AutoButtonColor = false
    runBtn.AnchorPoint = Vector2.new(1, 0)
    runBtn.Position = UDim2.new(1, -Metrics.Padding, 1, -(Metrics.BottomPadding + Metrics.InputHeight))
    runBtn.Size = UDim2.fromOffset(Metrics.RunWidth, Metrics.InputHeight)
    runBtn.ZIndex = 3
    runBtn.Parent = panel

    addPixelCorner(runBtn, 8)

    local function tweenColor(instance, property, color, duration)
        TweenService:Create(instance, TweenInfo.new(duration or 0.12), { [property] = color }):Play()
    end

    runBtn.MouseEnter:Connect(function()
        tweenColor(runBtn, "BackgroundColor3", Theme.AccentHover)
    end)
    runBtn.MouseLeave:Connect(function()
        tweenColor(runBtn, "BackgroundColor3", Theme.Accent)
    end)
    runBtn.MouseButton1Down:Connect(function()
        tweenColor(runBtn, "BackgroundColor3", Theme.AccentPress, 0.05)
    end)
    runBtn.MouseButton1Up:Connect(function()
        tweenColor(runBtn, "BackgroundColor3", Theme.AccentHover)
    end)

    grip = Instance.new("Frame")
    grip.Name = "ResizeGrip"
    grip.BackgroundTransparency = 1
    grip.AnchorPoint = Vector2.new(1, 1)
    grip.Position = UDim2.new(1, -2, 1, -2)
    grip.Size = UDim2.fromOffset(14, 14)
    grip.Active = true
    grip.ZIndex = 10
    grip.Parent = panel

    header.InputBegan:Connect(function(input)
        if input.UserInputType ~= Enum.UserInputType.MouseButton1 and input.UserInputType ~= Enum.UserInputType.Touch then
            return
        end
        local startPosition = currentPosition()
        applyPosition(startPosition)
        trackPointer(input, function(delta)
            applyPosition(startPosition + delta)
        end)
    end)

    grip.InputBegan:Connect(function(input)
        if input.UserInputType ~= Enum.UserInputType.MouseButton1 and input.UserInputType ~= Enum.UserInputType.Touch then
            return
        end
        local startSize = panel.AbsoluteSize
        applyPosition(currentPosition())
        trackPointer(input, function(delta)
            resizeTo(startSize + delta)
        end)
    end)

    local function onViewportChanged()
        resizeTo(panel.AbsoluteSize)
    end

    local cameraViewportConn = nil
    local function watchCamera(cam)
        if cameraViewportConn then
            cameraViewportConn:Disconnect()
            cameraViewportConn = nil
        end
        if cam then
            pcall(function()
                cameraViewportConn = cam:GetPropertyChangedSignal("ViewportSize"):Connect(onViewportChanged)
            end)
        end
    end

    watchCamera(workspace.CurrentCamera)
    pcall(function()
        workspace:GetPropertyChangedSignal("CurrentCamera"):Connect(function()
            watchCamera(workspace.CurrentCamera)
        end)
    end)

    gameServerTab.Activated:Connect(function()
        activeTab = "server"
        renderTab()
    end)

    if shellTab then
        shellTab.Activated:Connect(function()
            activeTab = "host"
            renderTab()
        end)
    end

    runBtn.Activated:Connect(submit)
    inputBox.FocusLost:Connect(function(enterPressed)
        if enterPressed then
            submit()
        end
    end)

    UserInputService.InputBegan:Connect(function(input)
        if input.UserInputType ~= Enum.UserInputType.Keyboard then
            return
        end

        local focused = UserInputService:GetFocusedTextBox()

        if isOpen and input.KeyCode == Enum.KeyCode.Escape and (focused == nil or focused == inputBox) then
            hideWindow()
            return
        end

        if input.KeyCode.Name == toggleKeyName and (focused == nil or focused == inputBox) then
            if isOpen then
                hideWindow()
            else
                showWindow()
            end
            return
        end

        if focused == inputBox then
            local hist = histories[activeTab]
            if input.KeyCode == Enum.KeyCode.Up and #hist > 0 then
                historyIndex[activeTab] = math.max(1, historyIndex[activeTab] - 1)
                inputBox.Text = hist[historyIndex[activeTab]] or ""
            elseif input.KeyCode == Enum.KeyCode.Down and #hist > 0 then
                historyIndex[activeTab] = math.min(#hist + 1, historyIndex[activeTab] + 1)
                inputBox.Text = hist[historyIndex[activeTab]] or ""
            end
        end
    end)
end

function Console.Start(guiParent, remoteFunctions, options)
    parent = guiParent
    remotes = remoteFunctions
    options = options or {}
    hasHostShell = options.HasShell == true
    toggleKeyName = tostring(options.ToggleKey or "F1")

    activeTab = "server"
    tabEntries = {}
    buffers = { server = {}, host = {} }
    histories = { server = {}, host = {} }
    historyIndex = { server = 0, host = 0 }
    lineOrder = 0
    hasCentered = false
    isOpen = false

    build()

    if not hasAutomaticSize then
        local reflowToken = 0
        reflowLines = function()
            reflowToken = reflowToken + 1
            local token = reflowToken
            delayThread(0.15, function()
                if token == reflowToken then
                    renderTab()
                end
            end)
        end
    end

    pcall(function()
        local hist = remotes.GetLogHistory:InvokeServer()
        if type(hist) == "table" then
            for _, entry in ipairs(hist) do
                appendLine("server", entry.Message or "", entry.Type or "Output")
            end
        end
    end)

    remotes.LogStream.OnClientEvent:Connect(function(batch)
        if type(batch) ~= "table" then
            return
        end
        for _, entry in ipairs(batch) do
            appendLine("server", entry.Message or "", entry.Type or "Output")
        end
    end)

    renderTab()

    pcall(function()
        gui:GetPropertyChangedSignal("AbsoluteSize"):Connect(function()
            if hasCentered then
                resizeTo(panel.AbsoluteSize)
            else
                centerOnce()
            end
        end)
    end)

    deferThread(centerOnce)
end

return Console
