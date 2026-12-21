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

-- =============================================================================
-- Live in-game MCP bridge (Studio & headless servers running NoobWarriorOverlay)
-- =============================================================================
local live_mcp_servers = {}
local pending_mcp_replies = {}
local next_mcp_job_id = 1
local LIVE_SERVER_TTL = 15
local PENDING_JOB_TTL = 15

local function sweep_live_mcp(now)
    for sid, entry in pairs(live_mcp_servers) do
        if (now - entry.last_seen) > LIVE_SERVER_TTL then
            for _, job in ipairs(entry.jobs) do
                local pending = pending_mcp_replies[job.Id]
                if pending then
                    pending_mcp_replies[job.Id] = nil
                    pcall(pending.reply, {
                        IsError = true,
                        Text = "Game server '" .. sid .. "' stopped polling before running the job.",
                    })
                end
            end
            live_mcp_servers[sid] = nil
        end
    end
    for jid, pending in pairs(pending_mcp_replies) do
        if (now - pending.created_at) > PENDING_JOB_TTL then
            pending_mcp_replies[jid] = nil
            pcall(pending.reply, {
                IsError = true,
                Text = "Timed out waiting for game server '" .. tostring(pending.server_id) .. "' to respond.",
            })
        end
    end
end

local function fail_all_pending_mcp(reason)
    for jid, pending in pairs(pending_mcp_replies) do
        pending_mcp_replies[jid] = nil
        pcall(pending.reply, { IsError = true, Text = reason })
    end
    live_mcp_servers = {}
end

emu.PreStop:Connect(function()
    fail_all_pending_mcp("Server emulator stopped while waiting for the game server.")
end)

local function pick_live_server(args)
    local now = os.time()
    sweep_live_mcp(now)
    if type(args.server_id) == "string" and #args.server_id > 0 then
        return live_mcp_servers[args.server_id]
    end
    local want_place = type(args.place_id) == "number" and math.floor(args.place_id) or nil
    local best = nil
    for _, entry in pairs(live_mcp_servers) do
        if want_place == nil or entry.place_id == want_place then
            if best == nil or entry.last_seen > best.last_seen then
                best = entry
            end
        end
    end
    return best
end

local function dispatch_live_job(action, args, reply)
    local srv = pick_live_server(args)
    if not srv then
        reply({
            IsError = true,
            Text = "No live Roblox game server is currently connected to the overlay MCP bridge.",
        })
        return
    end
    local job_id = "mcp-" .. tostring(next_mcp_job_id)
    next_mcp_job_id = next_mcp_job_id + 1
    pending_mcp_replies[job_id] = {
        reply = reply,
        server_id = srv.server_id,
        created_at = os.time(),
    }
    table.insert(srv.jobs, {
        Id = job_id,
        Action = action,
        Args = args,
    })
end

emu:AddHandler("/emu/v1/overlay/mcp/poll", function(req)
    if not require_loopback(req) then return end
    if req.Method ~= "POST" then
        req:SendError(405, "Method Not Allowed")
        return
    end
    local body = parse_json_body(req)
    if not body or type(body.ServerId) ~= "string" or #body.ServerId == 0 then
        req:SendError(400, "Missing ServerId")
        return
    end

    local now = os.time()
    sweep_live_mcp(now)

    local sid = body.ServerId
    local entry = live_mcp_servers[sid]
    if not entry then
        entry = { server_id = sid, jobs = {} }
        live_mcp_servers[sid] = entry
    end
    entry.place_id = tonumber(body.PlaceId) or 0
    entry.job_id = tostring(body.JobId or "")
    entry.players = type(body.Players) == "table" and body.Players or {}
    entry.last_seen = now

    local jobs = entry.jobs
    entry.jobs = {}
    send_json(req, 200, { Jobs = jobs })
end)

emu:AddHandler("/emu/v1/overlay/mcp/result", function(req)
    if not require_loopback(req) then return end
    if req.Method ~= "POST" then
        req:SendError(405, "Method Not Allowed")
        return
    end
    local body = parse_json_body(req)
    if not body or type(body.Id) ~= "string" then
        req:SendError(400, "Missing Id")
        return
    end

    local pending = pending_mcp_replies[body.Id]
    if pending then
        pending_mcp_replies[body.Id] = nil
        if body.Ok == false then
            pending.reply({
                IsError = true,
                Text = tostring(body.Error or "Game server job failed."),
            })
        else
            pending.reply({
                IsError = false,
                Text = json.stringify(body.Data or {}),
                StructuredContent = body.Data or {},
            })
        end
    end
    send_json(req, 200, { Ok = true })
end)

if mcp ~= nil then
    mcp.RegisterTool({
        Name = "game_list_live_servers",
        Description = "Lists running Roblox game servers currently connected to the live overlay MCP bridge.",
        InputSchema = { type = "object", properties = {} },
        Annotations = { ReadOnlyHint = true, IdempotentHint = true },
        Handler = function()
            sweep_live_mcp(os.time())
            local list = {}
            for _, entry in pairs(live_mcp_servers) do
                table.insert(list, {
                    server_id = entry.server_id,
                    place_id = entry.place_id,
                    job_id = entry.job_id,
                    players = entry.players,
                    last_seen = entry.last_seen,
                })
            end
            return { servers = list }
        end,
    })

    mcp.RegisterTool({
        Name = "game_eval_luau",
        Description = "Evaluates a Luau snippet inside a running Roblox game server via the live overlay bridge.",
        InputSchema = {
            type = "object",
            properties = {
                code = { type = "string", description = "Luau source code to execute on the game server." },
                server_id = { type = "string", description = "Optional server_id from game_list_live_servers." },
                place_id = { type = "integer", description = "Optional place_id filter when multiple servers are running." },
            },
            required = { "code" },
        },
        Annotations = { DestructiveHint = true },
        Async = true,
        Handler = function(args, reply)
            if type(args.code) ~= "string" or #args.code == 0 then
                reply({ IsError = true, Text = "Missing required string parameter 'code'." })
                return
            end
            dispatch_live_job("eval", args, reply)
        end,
    })

    mcp.RegisterTool({
        Name = "game_get_players",
        Description = "Returns live player info (positions, health, team, user IDs) from a running Roblox game server.",
        InputSchema = {
            type = "object",
            properties = {
                server_id = { type = "string", description = "Optional server_id from game_list_live_servers." },
                place_id = { type = "integer", description = "Optional place_id filter." },
            },
        },
        Annotations = { ReadOnlyHint = true, IdempotentHint = true },
        Async = true,
        Handler = function(args, reply)
            dispatch_live_job("players", args, reply)
        end,
    })

    mcp.RegisterTool({
        Name = "game_inspect_instance",
        Description = "Inspects a live Instance and its children inside a running Roblox game server's DataModel.",
        InputSchema = {
            type = "object",
            properties = {
                path = { type = "string", description = "Instance path like 'Workspace' or 'Workspace/Baseplate' (empty = DataModel)." },
                max_depth = { type = "integer", default = 2, description = "Traversal depth (0-6)." },
                server_id = { type = "string", description = "Optional server_id from game_list_live_servers." },
                place_id = { type = "integer", description = "Optional place_id filter." },
            },
        },
        Annotations = { ReadOnlyHint = true, IdempotentHint = true },
        Async = true,
        Handler = function(args, reply)
            dispatch_live_job("inspect", args, reply)
        end,
    })
end
