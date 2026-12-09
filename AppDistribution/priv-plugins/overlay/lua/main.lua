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

emu:AddHandler("/emu/v1/overlay/catalog", function(req)
    if not require_loopback(req) then return end
    if req.Method ~= "GET" then
        req:SendError(405, "Method Not Allowed")
        return
    end

    local q = parse_query(req.Uri)
    local type_filter = tonumber(q.type) or 0
    local search = q.q or ""
    local db_filter = q.db or ""
    local page = math.max(0, math.floor(tonumber(q.page) or 0))
    local limit = math.floor(tonumber(q.limit) or 36)
    if limit <= 0 then limit = 36 end
    if limit > 100 then limit = 100 end

    local items = {}
    local seen = {}
    local databases = {}
    local pattern = search ~= "" and ("%" .. escape_like(search) .. "%") or nil

    local mgr = core.GetEmuDbManager()
    local mounted = mgr and mgr:GetMountedDatabases() or {}
    for _, db in ipairs(mounted) do
        local title = db:GetTitle()
        if not title or title == "" then
            title = "Database"
        end
        databases[#databases + 1] = title

        if db_filter == "" or db_filter == title then
            local sql = "SELECT Id, Name, Type FROM Asset WHERE "
            if type_filter > 0 then
                sql = sql .. "Type = ?"
            else
                sql = sql .. "Type IN (3, 4, 8, 10, 13, 19, 41, 42, 43, 44, 45, 46, 47)"
            end
            if pattern then
                sql = sql .. " AND (Name LIKE ? ESCAPE '\\' OR CAST(Id AS TEXT) LIKE ? ESCAPE '\\')"
            end
            sql = sql .. ";"

            local rows
            if type_filter > 0 and pattern then
                rows = db:QueryTyped(sql, type_filter, pattern, pattern)
            elseif type_filter > 0 then
                rows = db:QueryTyped(sql, type_filter)
            elseif pattern then
                rows = db:QueryTyped(sql, pattern, pattern)
            else
                rows = db:QueryTyped(sql)
            end

            if type(rows) == "table" then
                for _, row in ipairs(rows) do
                    local asset_id = tonumber(row.Id)
                    if asset_id and not seen[asset_id] then
                        seen[asset_id] = true
                        items[#items + 1] = {
                            Id = asset_id,
                            Name = tostring(row.Name or ("Asset " .. tostring(asset_id))),
                            AssetTypeId = tonumber(row.Type) or 0,
                            Db = title,
                        }
                    end
                end
            end
        end
    end

    table.sort(items, function(a, b)
        return string.lower(a.Name) < string.lower(b.Name)
    end)

    local total = #items
    local page_count = math.max(1, math.ceil(total / limit))
    if page >= page_count then
        page = page_count - 1
    end
    local start_idx = page * limit + 1
    local end_idx = math.min(total, start_idx + limit - 1)

    local page_items = {}
    for i = start_idx, end_idx do
        page_items[#page_items + 1] = items[i]
    end

    send_json(req, 200, {
        Page = page,
        PageCount = page_count,
        Total = total,
        Databases = databases,
        Items = page_items,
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
