-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Overlay
-- File: lua/main.lua
-- Description: Host-side HTTP endpoints for the in-game admin overlay plugin
--              (permissions, noobWarrior CLI shell, database catalog, preferences).
-- Started by: Hattozo
-- Started on: 12/9/2026
-- ////////////////////////////////////////////////////////////////////////////////
reg.SetKeyValueIfNotSet("emu.permissions.overlay", 100)
reg.SetKeyComment("emu.permissions.overlay", "What rank is able to open the in-game admin overlay, spawn models, and use creation tools?")

reg.SetKeyValueIfNotSet("overlay.toggle_key", "F1")
reg.SetKeyComment("overlay.toggle_key", "The key that toggles the in-game admin overlay.")

if emu == nil then
    return
end

local function send_json(req, code, payload)
    req:AddHeader("Content-Type", "application/json")
    req:AddHeader("Cache-Control", "no-store")
    req:SendReplyString(code, nil, json.stringify(payload))
end

local function require_loopback(req)
    if not core.IsLoopback(req.PeerIp or "") then
        req:SendError(404, "Not Found")
        return false
    end
    return true
end

local function url_decode(s)
    s = string.gsub(s, "+", " ")
    s = string.gsub(s, "%%(%x%x)", function(h)
        return string.char(tonumber(h, 16))
    end)
    return s
end

local function parse_query(uri)
    local out = {}
    local q = string.find(uri or "", "?", 1, true)
    if not q then return out end
    for pair in string.gmatch(string.sub(uri, q + 1), "([^&]+)") do
        local eq = string.find(pair, "=", 1, true)
        if eq then
            local k = url_decode(string.sub(pair, 1, eq - 1))
            local v = url_decode(string.sub(pair, eq + 1))
            out[k] = v
        end
    end
    return out
end

local function escape_like(s)
    return (string.gsub(s, "([%%_\\])", "\\%1"))
end

local function parse_json_body(req)
    local ok, data = pcall(json.parse, req.PostBody or "")
    if not ok or type(data) ~= "table" then
        return nil
    end
    return data
end

local function resolve_identity(user_id)
    local auth_enabled = reg.GetKeyValue("emu.auth.enabled") == true
    local overlay_min = tonumber(reg.GetKeyValue("emu.permissions.overlay")) or 100
    local shell_min = tonumber(reg.GetKeyValue("emu.permissions.shell")) or 200
    local lua_min = tonumber(reg.GetKeyValue("emu.permissions.control_panel.execute")) or 255
    local ban_min = tonumber(reg.GetKeyValue("emu.permissions.ban")) or 100

    local rank = 0
    if not auth_enabled then
        rank = 255
    else
        local acct = core.GetAccount(user_id)
        if acct and not acct.IsBanned then
            rank = tonumber(acct.Rank) or 0
        end
    end

    local authorized = rank >= overlay_min
    return {
        Authorized = authorized,
        Rank = rank,
        Capabilities = {
            Console = authorized,
            HostShell = rank >= shell_min,
            Lua = rank >= lua_min,
            Kick = rank >= ban_min,
            Spawn = authorized,
            Tools = authorized,
        },
    }
end

local function read_prefs()
    return {
        ToggleKey = tostring(reg.GetKeyValue("overlay.toggle_key") or "F1")
    }
end

local shell_sessions = {}
local SESSION_IDLE_TTL = 1800

local function close_shell_session(user_id)
    local entry = shell_sessions[user_id]
    if not entry then
        return
    end
    shell_sessions[user_id] = nil
    pcall(function()
        entry.session:Close()
    end)
end

local function close_all_shell_sessions()
    for user_id in pairs(shell_sessions) do
        close_shell_session(user_id)
    end
end

local function sweep_idle_shell_sessions(now)
    for user_id, entry in pairs(shell_sessions) do
        if not entry.session:IsRunning() or (now - entry.last_used) > SESSION_IDLE_TTL then
            close_shell_session(user_id)
        end
    end
end

local function get_shell_session(user_id)
    local now = os.time()
    sweep_idle_shell_sessions(now)
    local entry = shell_sessions[user_id]
    if entry and entry.session:IsRunning() then
        entry.last_used = now
        return entry.session
    end
    local opened, err = core.OpenShellSession(user_id)
    if not opened then
        shell_sessions[user_id] = nil
        return nil, err
    end
    shell_sessions[user_id] = { session = opened, last_used = now }
    return opened
end

emu.PreStop:Connect(function()
    close_all_shell_sessions()
end)

emu:AddHandler("/emu/v1/overlay/auth", function(req)
    if not require_loopback(req) then return end
    if req.Method ~= "POST" then
        req:SendError(405, "Method Not Allowed")
        return
    end
    local body = parse_json_body(req)
    if not body or type(body.UserId) ~= "number" then
        req:SendError(400, "Missing UserId")
        return
    end

    local id = resolve_identity(math.floor(body.UserId))
    id.Prefs = read_prefs()
    send_json(req, 200, id)
end)

emu:AddHandler("/emu/v1/overlay/command", function(req)
    if not require_loopback(req) then return end
    if req.Method ~= "POST" then
        req:SendError(405, "Method Not Allowed")
        return
    end
    local body = parse_json_body(req)
    if not body or type(body.UserId) ~= "number" or type(body.Command) ~= "string" then
        req:SendError(400, "Missing UserId or Command")
        return
    end

    local user_id = math.floor(body.UserId)
    local id = resolve_identity(user_id)
    if not id.Capabilities.HostShell then
        close_shell_session(user_id)
        send_json(req, 200, {
            Ok = false,
            Output = "Permission denied (needs emu.permissions.shell).",
        })
        return
    end

    local session, session_err = get_shell_session(user_id)
    if not session then
        send_json(req, 200, {
            Ok = false,
            Output = "Couldn't open a shell session: " .. tostring(session_err),
        })
        return
    end

    local ok, output = session:Run(body.Command)
    if not session:IsRunning() then
        shell_sessions[user_id] = nil
    elseif shell_sessions[user_id] then
        shell_sessions[user_id].last_used = os.time()
    end
    local clean = tostring(output or "")
    clean = string.gsub(clean, "\27%[[%d;]*[A-Za-z]", "")
    clean = string.gsub(clean, "[%z\1-\8\11\12\14-\31]", "")
    send_json(req, 200, {
        Ok = ok == true,
        Output = clean,
    })
end)

emu:AddHandler("/emu/v1/overlay/prefs", function(req)
    if not require_loopback(req) then return end
    if req.Method == "GET" then
        send_json(req, 200, read_prefs())
        return
    end
    if req.Method ~= "POST" then
        req:SendError(405, "Method Not Allowed")
        return
    end

    local body = parse_json_body(req)
    if not body or type(body.UserId) ~= "number" then
        req:SendError(400, "Missing UserId")
        return
    end

    local id = resolve_identity(math.floor(body.UserId))
    if not id.Authorized then
        send_json(req, 403, { Error = "Unauthorized" })
        return
    end

    local changed = false
    if type(body.ToggleKey) == "string" and #body.ToggleKey > 0 and #body.ToggleKey <= 32 then
        reg.SetKeyValue("overlay.toggle_key", body.ToggleKey)
        changed = true
    end
    if changed then
        reg.Save()
    end

    send_json(req, 200, read_prefs())
end)
