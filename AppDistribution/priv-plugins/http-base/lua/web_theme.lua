-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: HTTP Server Base
-- File: web_theme.lua
-- Description: Builds /css/theme.css from the style a host chose for a website
-- Started by: Hattozo
-- Started on: 10/10/2026
-- ////////////////////////////////////////////////////////////////////////////////
local web_theme = {}

local BUILT_IN_STYLES = { fluent = true, darcula = true }

local WEB_VARIABLES = {
    fluent = {
        shell = { "--nw-backdrop-outer", "--nw-backdrop-inner", "--nw-backdrop-center" },
        pane = { "--nw-content" },
        toolBar = { "--nw-navbar" },
        control = { "--nw-surface", "--nw-surface-raised", "--nw-surface-strong" },
        controlHover = { "--nw-hover" },
        controlBorder = { "--nw-border" },
        border = { "--nw-divider-strong" },
        subtleBorder = { "--nw-divider" },
        text = { "--nw-text" },
        textSecondary = { "--nw-text-soft", "--nw-text-muted" },
        textPlaceholder = { "--nw-text-faint" },
        textDisabled = { "--nw-text-footer" },
        accent = { "--nw-accent" },
        accentHover = { "--nw-link-hover" },
        accentPressed = { "--nw-accent-pressed" },
        onAccent = { "--nw-on-accent" },
    },
    darcula = {
        window = { "--nw-backdrop-outer", "--nw-backdrop-inner", "--nw-backdrop-center" },
        base = { "--nw-content" },
        button = { "--nw-surface", "--nw-surface-raised", "--nw-surface-strong" },
        dark = { "--nw-border" },
        mid = { "--nw-divider-strong" },
        text = { "--nw-text", "--nw-text-soft" },
        placeholderText = { "--nw-text-muted", "--nw-text-faint", "--nw-text-footer" },
        highlight = { "--nw-accent" },
        link = { "--nw-link" },
    },
}

local DERIVATIONS = {
    fluent = {
        { target = "controlHover", source = "control", dark = 8, light = -7 },
        { target = "accentHover", source = "accent", dark = 14, light = 14 },
        { target = "accentPressed", source = "accent", dark = -22, light = -22 },
    },
    darcula = {},
}

local function shift(color, amount)
    local function channel(value)
        return math.clamp(value + amount, 0, 255)
    end
    return { R = channel(color.R), G = channel(color.G), B = channel(color.B), A = color.A }
end

local function css_color(color)
    if color.A == 255 then
        return string.format("rgb(%d, %d, %d)", color.R, color.G, color.B)
    end
    return string.format("rgba(%d, %d, %d, %.3f)", color.R, color.G, color.B, color.A / 255)
end

local function colors_for_scheme(style, scheme)
    local colors = {}
    for name, color in pairs(style.Colors) do
        colors[name] = color
    end
    local variant = style.DarkColors
    if scheme == "light" then
        variant = style.LightColors
    end
    if variant then
        for name, color in pairs(variant) do
            colors[name] = color
        end
    end
    for _, derivation in ipairs(DERIVATIONS[style.Base] or {}) do
        local source = colors[derivation.source]
        if source and not colors[derivation.target] then
            colors[derivation.target] = shift(source, derivation[scheme])
        end
    end
    return colors
end

local function variable_lines(style, scheme, indent)
    local mapping = WEB_VARIABLES[style.Base] or {}
    local lines = {}
    for name, color in pairs(colors_for_scheme(style, scheme)) do
        for _, variable in ipairs(mapping[name] or {}) do
            table.insert(lines, string.format("%s%s: %s;", indent, variable, css_color(color)))
        end
    end
    table.sort(lines)
    return lines
end

local function scheme_block(style, scheme)
    local lines = variable_lines(style, scheme, "        ")
    if #lines == 0 then
        return ""
    end
    return string.format("@media (prefers-color-scheme: %s) {\n    :root {\n%s\n    }\n}\n", scheme, table.concat(lines, "\n"))
end

local function forced_scheme_block(style, scheme)
    local lines = variable_lines(style, scheme, "    ")
    table.insert(lines, 1, string.format("    color-scheme: %s;", scheme))
    return string.format(":root {\n%s\n}\n", table.concat(lines, "\n"))
end

local function only_scheme(style)
    if style.DarkColors and not style.LightColors then
        return "dark"
    elseif style.LightColors and not style.DarkColors then
        return "light"
    end
    return nil
end

local function read_stylesheet(stylesheet_url)
    local vfs = url.GetVfs(stylesheet_url)
    if vfs == nil then
        return nil
    end
    local data = vfs:ReadFile(url.ResolveAsVfsPath(stylesheet_url))
    return data and buffer.tostring(data)
end

web_theme.VISITOR_COOKIE = "nw_style"
web_theme.PLAIN = "none"

function web_theme.GetDefaultStyleId(target)
    local style_id = reg.GetKeyValue(target .. ".web_style")
    if style_id == "app" then
        style_id = reg.GetKeyValue("gui.theme")
    end
    if type(style_id) ~= "string" or style_id == "" or BUILT_IN_STYLES[style_id] then
        return nil
    end
    return style_id
end

local function percent_decode(value)
    return (value:gsub("%%(%x%x)", function(hex)
        return string.char(tonumber(hex, 16))
    end))
end

function web_theme.GetVisitorChoice(cookies)
    local value = cookies and cookies[web_theme.VISITOR_COOKIE]
    if type(value) ~= "string" then
        return ""
    end
    return percent_decode(value)
end

function web_theme.ResolveStyle(target, visitor_choice)
    if visitor_choice == web_theme.PLAIN then
        return nil
    end
    if type(visitor_choice) == "string" and visitor_choice ~= "" then
        local chosen = core.GetDeclaredStyle(visitor_choice)
        if chosen then
            return chosen
        end
    end
    local default_id = web_theme.GetDefaultStyleId(target)
    if default_id == nil then
        return nil
    end
    local style = core.GetDeclaredStyle(default_id)
    if style == nil then
        print(string.format("[web_theme] No mounted plugin offers style \"%s\" for the %s website", default_id, target))
    end
    return style
end

local BACKGROUND_MODES = {
    cover = { size = "cover", repeat_ = "no-repeat", attachment = "fixed" },
    contain = { size = "contain", repeat_ = "no-repeat", attachment = "fixed" },
    tile = { size = "auto", repeat_ = "repeat", attachment = "scroll" },
}

-- Refuse anything that could break out of url("...").
local function safe_css_url(value)
    if type(value) ~= "string" or value == "" or #value > 2048 then
        return nil
    end
    if value:find("[\"'\\<>%c%s]") or value:lower():find("^%s*javascript:") then
        return nil
    end
    return value
end

function web_theme.BuildBackgroundBlock(target)
    local raw = reg.GetKeyValue(target .. ".web_background")
    local image = safe_css_url(raw)
    if image == nil then
        if type(raw) == "string" and raw ~= "" then
            print(string.format("[web_theme] Ignoring %s.web_background: not a usable URL", target))
        end
        return nil
    end
    local mode = BACKGROUND_MODES[reg.GetKeyValue(target .. ".web_background_mode")] or BACKGROUND_MODES.cover
    return string.format(
        ":root {\n    --nw-page-image: url(\"%s\");\n    --nw-page-size: %s;\n    --nw-page-repeat: %s;\n    --nw-page-attachment: %s;\n    --nw-shell-width: 1264px;\n    --nw-shell-shadow: 0 0 24px var(--nw-shadow);\n}\n",
        image, mode.size, mode.repeat_, mode.attachment)
end

-- Custom CSS a host writes on the Styles page, stored in plugin data next to the images it uses.
local CUSTOM_DIR = "http-base/custom"
web_theme.CUSTOM_CSS_LIMIT = 100 * 1024
web_theme.CUSTOM_IMAGE_TYPES = {
    { ext = "png", mime = "image/png", magic = "\137PNG" },
    { ext = "jpg", mime = "image/jpeg", magic = "\255\216\255" },
    { ext = "gif", mime = "image/gif", magic = "GIF8" },
    { ext = "webp", mime = "image/webp", magic = "RIFF", at8 = "WEBP" },
}

function web_theme.CustomCssPath(target)
    return CUSTOM_DIR .. "/" .. target .. ".css"
end

function web_theme.CustomImageDir(target)
    return CUSTOM_DIR .. "/" .. target .. "-images"
end

function web_theme.ReadCustomCss(target)
    local vfs = core.GetPluginDataDir()
    local path = web_theme.CustomCssPath(target)
    if vfs == nil or not vfs:EntryExists(path) then
        return ""
    end
    local data = vfs:ReadFile(path)
    return data and buffer.tostring(data) or ""
end

-- { Name, Ext, Size } for each uploaded image, sorted by name.
function web_theme.CustomImages(target)
    local vfs = core.GetPluginDataDir()
    local images = {}
    if vfs == nil or not vfs:EntryExists(web_theme.CustomImageDir(target)) then
        return images
    end
    for _, entry in ipairs(vfs:GetEntriesInDirectory(web_theme.CustomImageDir(target))) do
        local name, ext = tostring(entry.Name):match("^([%w%-]+)%.(%w+)$")
        if entry.Type == "File" and name then
            images[#images + 1] = { Name = name, Ext = ext, Size = entry.Size }
        end
    end
    table.sort(images, function(a, b) return a.Name < b.Name end)
    return images
end

function web_theme.CustomImageUrl(target, name)
    return string.format("/css/custom-image?site=%s&name=%s&v=%s", target, name, tostring(reg.GetKeyValue(target .. ".web_custom_css_version") or 0))
end

-- Custom CSS may only load things from this site, so a stylesheet can't track visitors through
-- another server. Returns nil when the CSS is fine, or a message saying what to change.
function web_theme.CheckCustomCss(target, css)
    if #css > web_theme.CUSTOM_CSS_LIMIT then
        return "Keep custom CSS under 100 KB."
    end
    -- Checked after undoing CSS escapes, so "htt\70s:" can't slip past as "https:".
    local decoded = css:gsub("\\(%x%x?%x?%x?%x?%x?)%s?", function(hex)
        local code = tonumber(hex, 16)
        return (code and code > 0 and code < 128) and string.char(code) or "?"
    end):gsub("\\(.)", "%1")
    local lower = decoded:lower()
    if lower:find("@import", 1, true) then
        return "@import isn't allowed. Paste the CSS in directly."
    end
    if lower:find("expression%s*%(") or lower:find("javascript:", 1, true) or lower:find("%-moz%-binding") or lower:find("behavior%s*:") then
        return "That CSS uses something browsers can run as code, which isn't allowed."
    end
    local images = {}
    for _, image in ipairs(web_theme.CustomImages(target)) do images[image.Name] = true end
    for value in lower:gmatch("url%s*%(%s*([^%)]*)%)") do
        value = value:gsub("^[\"']", ""):gsub("[\"']%s*$", ""):gsub("%s+$", "")
        local name = value:match("^%%%%([%w%-]+)%%%%$")
        if name then
            if not images[name] then
                return string.format("There's no uploaded image called %s.", name)
            end
        elseif not (value:match("^/[^/]") or value:match("^data:image/") or value:match("^#")) then
            return string.format("Images and fonts have to be uploaded here or come from this site, so url(%s) isn't allowed.", value)
        end
    end
    if lower:find("https?:") or lower:find("[\"'%(%s]//") then
        return "Custom CSS can't point at other websites, even in comments."
    end
    return nil
end

function web_theme.ExpandCustomCss(target, css)
    return (css:gsub("%%%%([%w%-]+)%%%%", function(name)
        return web_theme.CustomImageUrl(target, name:lower())
    end))
end

web_theme.PROFILE_CSS_LIMIT = 64 * 1024

function web_theme.CheckProfileCss(css)
    if type(css) ~= "string" then
        return "CSS must be text."
    end
    if #css > web_theme.PROFILE_CSS_LIMIT then
        return "Keep profile CSS under 64 KB."
    end
    if css:find("</", 1, true) then
        return "Profile CSS cannot contain </."
    end
    local decoded = css:gsub("\\(%x%x?%x?%x?%x?%x?)%s?", function(hex)
        local code = tonumber(hex, 16)
        return (code and code > 0 and code < 128) and string.char(code) or "?"
    end):gsub("\\(.)", "%1")
    local lower = decoded:lower()
    if lower:find("</", 1, true) then
        return "Profile CSS cannot contain </."
    end
    if lower:find("@import", 1, true) then
        return "@import isn't allowed. Paste the CSS in directly."
    end
    if lower:find("expression%s*%(") or lower:find("javascript:", 1, true) or lower:find("%-moz%-binding") or lower:find("behavior%s*:") then
        return "That CSS uses something browsers can run as code, which isn't allowed."
    end
    for value in lower:gmatch("url%s*%(%s*([^%)]*)%)") do
        value = value:gsub("^[\"']", ""):gsub("[\"']%s*$", ""):gsub("%s+$", "")
        if not (value:match("^/[^/]") or value:match("^data:image/") or value:match("^#")) then
            return string.format("External URLs aren't allowed in profile CSS, so url(%s) can't be used.", value)
        end
    end
    if lower:find("https?:") or lower:find("[\"'%(%s]//") then
        return "Profile CSS can't point at other websites, even in comments."
    end
    return nil
end

function web_theme.SafeInlineStyle(css)
    return (tostring(css or ""):gsub("</", "<\\2f "))
end

-- A few of a style's colours for previews: backdrop, page, controls, text and accent.
function web_theme.Swatches(style)
    local colors = colors_for_scheme(style, only_scheme(style) or "dark")
    local wanted = { "--nw-backdrop-outer", "--nw-content", "--nw-surface", "--nw-text", "--nw-accent" }
    local found = {}
    for name, color in pairs(colors) do
        for _, variable in ipairs((WEB_VARIABLES[style.Base] or {})[name] or {}) do
            found[variable] = css_color(color)
        end
    end
    local result = {}
    for _, variable in ipairs(wanted) do
        if found[variable] then result[#result + 1] = found[variable] end
    end
    return result
end

function web_theme.BuildStylesheet(target, visitor_choice)
    local parts = {}
    local background = web_theme.BuildBackgroundBlock(target)
    if background then
        table.insert(parts, background)
    end

    local style = web_theme.ResolveStyle(target, visitor_choice)
    if style == nil then
        return table.concat(parts, "\n")
    end

    local scheme = only_scheme(style)
    if scheme then
        table.insert(parts, forced_scheme_block(style, scheme))
    else
        table.insert(parts, scheme_block(style, "dark"))
        table.insert(parts, scheme_block(style, "light"))
    end
    local stylesheet_url = style.Web[target]
    if stylesheet_url then
        local source = read_stylesheet(stylesheet_url)
        if source then
            table.insert(parts, source)
        else
            print(string.format("[web_theme] Style \"%s\" could not read its stylesheet %s", style.QualifiedId, stylesheet_url))
        end
    end
    return table.concat(parts, "\n")
end

return web_theme
