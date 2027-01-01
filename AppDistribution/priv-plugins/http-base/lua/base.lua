-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: HTTP Server Base
-- File: base.lua
-- Description: Main file for HTTP Server Base
-- Started by: Hattozo
-- Started on: 1/3/2026
-- ////////////////////////////////////////////////////////////////////////////////
print("hello from base.lua")
_G.HTTP_BASE_VER = "0.1"

for _, target in ipairs({ "emu", "master" }) do
    reg.SetKeyValueIfNotSet(target .. ".banner.message", "")
    reg.SetKeyComment(target .. ".banner.message", "Announcement shown under the navigation bar on every page. Set it from the control panel's Banners page. Leave \"\" for no banner.")
    reg.SetKeyValueIfNotSet(target .. ".banner.kind", "info")
    reg.SetKeyComment(target .. ".banner.kind", "The banner's color: \"info\", \"warning\" or \"danger\".")
    reg.SetKeyValueIfNotSet(target .. ".banner.link", "")
    reg.SetKeyComment(target .. ".banner.link", "Optional address the banner links to.")
    reg.SetKeyValueIfNotSet(target .. ".banner.ends", 0)
    reg.SetKeyComment(target .. ".banner.ends", "When the banner stops showing, in Unix seconds. 0 keeps it up until it's removed.")
    reg.SetKeyValueIfNotSet(target .. ".web_custom_css_version", 0)
    reg.SetKeyComment(target .. ".web_custom_css_version", "Changes whenever the custom CSS or its images are saved from the Styles page, so browsers fetch the new version.")
    reg.SetKeyValueIfNotSet(target .. ".banner.id", "")
    reg.SetKeyComment(target .. ".banner.id", "Changes whenever the banner is edited, so visitors who dismissed the old one see the new one.")
end

-- Shared by the report form, the report endpoint and the control panel's Reports queue.
_G.REPORT_REASONS = {
    { Key = "spam", Label = "Spam or advertising" },
    { Key = "harassment", Label = "Harassment or hate" },
    { Key = "inappropriate", Label = "Inappropriate content" },
    { Key = "cheating", Label = "Cheating or exploiting" },
    { Key = "impersonation", Label = "Impersonation" },
    { Key = "other", Label = "Something else" },
}

-- What a report points at: { Type, Id, UserId (nil for remote authors), Name, Excerpt, Url }, or nil.
-- Workshop items and feed statuses only exist on a master server. A chat message is only described
-- to a member of its conversation (viewer), or to staff, who pass false.
function _G.REPORT_TARGET(targetType, targetId, viewer)
    local db = core.GetMasterDatabase()
    local mdb = _G.MASTERSERVER_DB
    targetId = tonumber(targetId)
    if targetId == nil then return nil end
    local function first(rows) return type(rows) == "table" and rows[1] or nil end

    if targetType == "post" and db then
        local r = first(db:QueryTyped("SELECT p.ThreadId, p.Content, u.Id AS UserId, u.Name FROM ForumPost p JOIN User u ON u.Id = p.Poster WHERE p.Id = ?;", targetId))
        return r and { Type = "post", Id = targetId, UserId = r.UserId, Name = r.Name, Excerpt = r.Content,
            Url = string.format("/forums?thread=%d#post-%d", r.ThreadId, targetId) }
    elseif targetType == "user" and db then
        local r = first(db:QueryTyped("SELECT Id, Name FROM User WHERE Id = ?;", targetId))
        return r and { Type = "user", Id = targetId, UserId = r.Id, Name = r.Name, Excerpt = "" }
    elseif targetType == "workshop" and mdb then
        local r = first(mdb:QueryTyped("SELECT Name, Description, UploaderId FROM WorkshopSubmission WHERE Id = ?;", targetId))
        return r and { Type = "workshop", Id = targetId, UserId = r.UploaderId, Name = _G.MASTERSERVER_RESOLVE_UPLOADER_NAME(r.UploaderId),
            Excerpt = tostring(r.Name) .. ((r.Description or "") ~= "" and ("\n\n" .. r.Description) or ""),
            Url = "/workshop?type=details&id=" .. targetId }
    elseif targetType == "status" and mdb then
        local r = first(mdb:QueryTyped("SELECT AuthorIdentity, Body, ParentId FROM Status WHERE Id = ?;", targetId))
        if r == nil then return nil end
        local userId
        local name, domain = _G.MASTERSERVER_FEDERATION.ParseIdentity(r.AuthorIdentity)
        if name and _G.MASTERSERVER_FEDERATION.IsLocalDomain(domain) and db then
            local u = first(db:QueryTyped("SELECT Id FROM User WHERE Name = ? COLLATE NOCASE;", name))
            userId = u and u.Id
        end
        return { Type = "status", Id = targetId, UserId = userId, Name = userId and name or r.AuthorIdentity, Excerpt = r.Body, Url = "/feed?status=" .. (r.ParentId or targetId) }
    elseif targetType == "chat" and db then
        local m = first(db:QueryTyped("SELECT ConversationId, SenderIdentity, SenderUserId, Body FROM ChatMessage WHERE Id = ?;", targetId))
        if m == nil then return nil end
        if viewer ~= false then
            if type(viewer) ~= "table" or viewer.Id == nil then return nil end
            local member = first(db:QueryTyped("SELECT 1 AS Ok FROM ChatMember WHERE ConversationId = ? AND UserId = ?;", m.ConversationId, viewer.Id))
            if member == nil then return nil end
        end
        local sender = first(db:QueryTyped("SELECT Name FROM User WHERE Id = ?;", tonumber(m.SenderUserId) or 0))
        return { Type = "chat", Id = targetId, UserId = tonumber(m.SenderUserId), Name = sender and sender.Name or tostring(m.SenderIdentity),
            Excerpt = m.Body, Url = string.format("/control-panel?category=chat&conversation=%d&message=%d", m.ConversationId, targetId) }
    end
    return nil
end
local site_pages = require("plugin://http-base@noobwarrior.org/lua/site_pages.lua")
require("plugin://http-base@noobwarrior.org/lua/item_schema.lua")
require("plugin://http-base@noobwarrior.org/lua/markdown.lua")
local http_base = {}
http_base.RateLimit = require("plugin://http-base@noobwarrior.org/lua/rate_limit.lua")

local SESSION_COOKIE = "NWSESSID"
local SESSION_STORE = {} -- { [id] = { data = {}, last_used = number } }
local _SESSION_ID_COUNTER = 0
math.randomseed(os.time())

local function generate_session_id()
    _SESSION_ID_COUNTER = _SESSION_ID_COUNTER + 1
    local chars = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
    local id = ""
    for i = 1, 40 do
        local r = math.random(1, #chars)
        id = id .. string.sub(chars, r, r)
    end
    return id .. tostring(_SESSION_ID_COUNTER)
end

local file_extension_map = {
    ["txt"] = "text/plain; charset=utf-8",
    ["css"] = "text/css; charset=utf-8",
    ["js"] = "text/javascript; charset=utf-8",
    ["csv"] = "text/csv; charset=utf-8",
    ["html"] = "text/html; charset=utf-8",
    ["xml"] = "text/xml; charset=utf-8",
    ["png"] = "image/png",
    ["jpg"] = "image/jpeg",
    ["jpeg"] = "image/jpeg",
    ["tiff"] = "image/tiff",
    ["ico"] = "image/vnd.microsoft.icon",
    ["svg"] = "image/svg+xml",
    ["mp4"] = "video/mp4",
    ["webm"] = "video/webm",
    ["woff"] = "font/woff",
    ["woff2"] = "font/woff2",
    ["ttf"] = "font/ttf",
    ["otf"] = "font/otf"
}

function http_base.GetFileExtension(filePath)
    local pos = string.reverse(filePath):find("%.")
    return string.sub(filePath, 1 - pos)
end

-- Same as AuthUtil::EffectiveRank: a missing rank is the default member rank, and
-- emu.ranks.owner_user_id is always 255.
local function effective_rank(user_id, rank)
    local owner = tonumber(reg.GetKeyValue("emu.ranks.owner_user_id"))
    if owner ~= nil and owner ~= 0 and user_id == owner then return 255 end
    rank = tonumber(rank)
    if rank == nil or rank < 0 then return 1 end
    return math.min(rank, 255)
end

local function can_manage_user(actor, target_id, target_rank)
    if actor == nil or actor.Id == nil or actor.Id == target_id then return false end
    local mine = effective_rank(actor.Id, actor.Rank)
    return mine >= 255 or effective_rank(target_id, target_rank) < mine
end

local function audit(actor, action, target, summary)
    local db = core.GetMasterDatabase()
    if db == nil then return end
    if actor ~= nil and actor.Id ~= nil then
        db:QueryTyped("INSERT INTO AuditLog (ActorId, ActorName, Action, TargetName, Summary) VALUES (?, ?, ?, ?, ?);",
            actor.Id, actor.Name or "", action, target or "", summary or "")
    else
        db:QueryTyped("INSERT INTO AuditLog (Action, TargetName, Summary) VALUES (?, ?, ?);",
            action, target or "", summary or "")
    end
    db:MarkDirty()
end

-- Pages that stay reachable during a lockdown, so staff can still sign in.
local LOCKDOWN_EXEMPT = { ["/login"] = true, ["/v1/login"] = true, ["/logout"] = true, ["/v1/logout"] = true }

-- Pages that stay reachable when a signed-in user must re-accept updated Terms / Privacy Policy.
local LEGAL_EXEMPT = {
    ["/accept-legal"] = true,
    ["/v1/account/accept-legal"] = true,
    ["/terms"] = true,
    ["/privacy"] = true,
    ["/login"] = true,
    ["/register"] = true,
    ["/logout"] = true,
    ["/v1/logout"] = true,
    ["/emu/v1/logout"] = true,
    ["/verify-email"] = true,
    ["/favicon.ico"] = true,
    ["/css/custom.css"] = true,
    ["/css/custom-image"] = true,
    ["/css/theme.css"] = true,
}

local function is_legal_exempt(uri, current_user)
    if LEGAL_EXEMPT[uri] then return true end
    if uri:sub(1, 5) == "/css/" or uri:sub(1, 4) == "/js/" or uri:sub(1, 5) == "/img/" then
        return true
    end
    -- Don't lock staff out of the control panel while they edit registration/legal settings.
    if (uri == "/control-panel" or uri == "/v1/registration/save")
        and core.HasPermission(current_user, "items.write") then
        return true
    end
    return false
end

local function url_decode(str)
    if str == nil then return nil end
    str = string.gsub(str, "+", " ")
    str = string.gsub(str, "%%(%x%x)", function(h) return string.char(tonumber(h, 16)) end)
    return str
end

-- Route parameters come out of a path segment, and unlike a query string a "+" in a path is a
-- literal plus, not a space. So they get percent-decoding only -- never url_decode, which would
-- eat plus signs out of names like "c++fan".
local function path_decode(str)
    if str == nil then return nil end
    return (string.gsub(str, "%%(%x%x)", function(h) return string.char(tonumber(h, 16)) end))
end

-- Parses a multipart/form-data body (binary-safe). Returns two tables:
--   fields = { [name] = value }                       (plain form fields)
--   files  = { [name] = { name=filename, type=mime, data=bytes, size=n } }
-- The body always begins with "--<boundary>" and each part is separated by
-- "\r\n--<boundary>", terminated by "--<boundary>--".
local function parse_multipart(body, boundary)
    local fields, files = {}, {}
    if body == nil or boundary == nil or boundary == "" then
        return fields, files
    end

    local delim = "--" .. boundary
    local dlen = #delim

    local first = body:find(delim, 1, true)
    if not first then return fields, files end
    local cursor = first + dlen

    while true do
        -- "--" immediately after a boundary marks the terminating delimiter.
        if body:sub(cursor, cursor + 1) == "--" then break end
        -- Skip the CRLF that follows the boundary line.
        if body:sub(cursor, cursor + 1) == "\r\n" then cursor = cursor + 2 end

        local headerEnd = body:find("\r\n\r\n", cursor, true)
        if not headerEnd then break end
        local headerBlock = body:sub(cursor, headerEnd - 1)
        local contentStart = headerEnd + 4

        -- The part's content runs up to the CRLF preceding the next boundary.
        local nextDelim = body:find("\r\n" .. delim, contentStart, true)
        if not nextDelim then break end
        local content = body:sub(contentStart, nextDelim - 1)

        local name = headerBlock:match('[Nn]ame="([^"]*)"')
        local filename = headerBlock:match('[Ff]ilename="([^"]*)"')
        local ctype = headerBlock:match('[Cc]ontent%-[Tt]ype:%s*([^\r\n]+)')

        if name then
            if filename then
                files[name] = { name = filename, type = ctype, data = content, size = #content }
            else
                fields[name] = content
            end
        end

        -- Advance past the "\r\n" + boundary we just found.
        cursor = nextDelim + 2 + dlen
    end

    return fields, files
end

local compiled_sitemaps = setmetatable({}, { __mode = "k" })

local function compile_sitemap(sitemap)
    local routes = {}
    for pattern, entry in pairs(sitemap) do
        if pattern:find("[:%*][%a_]") then
            local names = {}
            local literal_length = #pattern
            local lua_pattern = "^"
                .. pattern
                    :gsub("([%.%+%-%*%?%[%]%^%$%(%)%%])", "%%%1")
                    :gsub("(%%?[:%*])([%a_][%w_]*)", function(kind, name)
                        names[#names + 1] = name
                        literal_length -= #name + 1
                        return kind == "%*" and "(.+)" or "([^/]+)"
                    end)
                .. "$"
            routes[#routes + 1] = {
                LuaPattern = lua_pattern,
                Names = names,
                Entry = entry,
                IsCatchAll = pattern:find("%*[%a_]") ~= nil,
                LiteralLength = literal_length,
            }
        end
    end
    table.sort(routes, function(a, b)
        if a.IsCatchAll ~= b.IsCatchAll then
            return not a.IsCatchAll
        end
        return a.LiteralLength > b.LiteralLength
    end)
    compiled_sitemaps[sitemap] = routes
    return routes
end

local function match_sitemap(sitemap, uri)
    if sitemap[uri] then
        return sitemap[uri], {}
    end
    for _, route in ipairs(compiled_sitemaps[sitemap] or compile_sitemap(sitemap)) do
        local captures = { uri:match(route.LuaPattern) }
        if #captures > 0 then
            local params = {}
            for i, val in ipairs(captures) do
                params[route.Names[i]] = path_decode(val)
            end
            return route.Entry, params
        end
    end
    return nil, {}
end

local function normalize_sitemap(sitemap)
    for uri, entry in pairs(sitemap) do
        if type(entry) == "table" then
            assert(entry.Page ~= nil, string.format("Sitemap entry %q has no Page", uri))
            entry.Page = url.ResolveFromCaller(entry.Page)
            sitemap[uri] = entry
        else
            sitemap[uri] = { Page = url.ResolveFromCaller(entry) }
        end
    end
end

local function warn_about_unguarded_endpoints(sitemap)
    local unguarded = {}
    for uri, entry in pairs(sitemap) do
        if entry.Permission == nil and (uri:find("^/v%d+/") or uri:find("^/emu/v%d+/")) then
            unguarded[#unguarded + 1] = uri
        end
    end
    if #unguarded == 0 then return end
    table.sort(unguarded)
    print(string.format("%d API route(s) declare no Permission and are open to anyone who is logged in:", #unguarded))
    for _, uri in ipairs(unguarded) do
        print("  " .. uri)
    end
end

function http_base.AttachToServer(srv, params)
    if params.Sitemap then
        normalize_sitemap(params.Sitemap)
        -- warn_about_unguarded_endpoints(params.Sitemap) annoying
    end
    if params.OfflinePage then
        params.OfflinePage = url.ResolveFromCaller(params.OfflinePage)
    end
    srv.OnRequest:Connect(function(req)
        local get_tbl = {}
        local post_tbl = {}
        local files_tbl = {}
        local cookies_tbl = {}

        local uri_query_pos = string.find(req.Uri, "?")
        local uri_without_params = uri_query_pos and string.sub(req.Uri, 1, uri_query_pos - 1) or req.Uri
        if params.RatePolicy then
            local kind, limit, window = params.RatePolicy(uri_without_params)
            if kind then
                local client = params.ClientIp({
                    REMOTE_ADDR = req.PeerIp or "",
                    HTTP_X_FORWARDED_FOR = req.Headers["X-Forwarded-For"] or "",
                    HTTP_X_REAL_IP = req.Headers["X-Real-IP"] or "",
                })
                local allowed, retry = http_base.RateLimit.Check(kind, client, limit, window)
                if not allowed then
                    req:AddHeader("Retry-After", tostring(retry))
                    req:SendReplyString(429, "Too Many Requests", "Too many requests. Try again later.")
                    return
                end
            end
        end
        local uri_with_params_only = uri_query_pos and string.sub(req.Uri, uri_query_pos + 1) or ""
        for param in string.gmatch(uri_with_params_only, '([^&]+)') do
            local equals_index = string.find(param, "=")
            if equals_index then
                local key = url_decode(string.sub(param, 1, equals_index - 1))
                local val = url_decode(string.sub(param, equals_index + 1, -1))
                get_tbl[key] = val
            end
        end

        local content_type = req.Headers and req.Headers["Content-Type"] or ""
        if req.PostBody ~= nil and content_type:find("multipart/form%-data") then
            local boundary = content_type:match('boundary="([^"]+)"') or content_type:match("boundary=([^;]+)")
            local fields, files = parse_multipart(req.PostBody, boundary)
            for k, v in pairs(fields) do post_tbl[k] = v end
            files_tbl = files
        elseif req.PostBody ~= nil and (content_type == "" or content_type:lower():find("application/x-www-form-urlencoded", 1, true)) then
            for param in string.gmatch(req.PostBody, '([^&]+)') do
                local equals_index = string.find(param, "=")
                if equals_index then
                    local key = url_decode(string.sub(param, 1, equals_index - 1))
                    local val = url_decode(string.sub(param, equals_index + 1, -1))
                    post_tbl[key] = val
                end
            end
        end

        if req.Headers and req.Headers["Cookie"] then
            for key, value in req.Headers["Cookie"]:gmatch("([^%s=]+)=([^;]+)") do
                cookies_tbl[key] = value
            end
        end

        local sitemap_entry, url_params = match_sitemap(params.Sitemap, uri_without_params)
        if sitemap_entry then
            local current_user = core.ResolveSession(cookies_tbl[".ROBLOSECURITY"] or "")

            if sitemap_entry.Permission ~= nil
                and not core.HasPermission(current_user, sitemap_entry.Permission) then
                req:AddHeader("Content-Type", "text/html")
                req:SendError(403, current_user == nil
                    and "You must be logged in to do this."
                    or "Your rank is not high enough to do this.")
                return
            end

            local lockdown = reg.GetKeyValue("lockdown.mode")
            if (lockdown == "offline" or (lockdown == "readonly" and (req.Method or "GET") ~= "GET"))
                and not LOCKDOWN_EXEMPT[uri_without_params]
                and not core.HasPermission(current_user, "emergency") then
                if params.OfflinePage == nil then
                    req:AddHeader("Content-Type", "text/html")
                    req:SendError(503, "This site is temporarily unavailable.")
                    return
                end
                sitemap_entry = { Page = params.OfflinePage }
            end
            if params.Target and sitemap_entry.Page ~= params.OfflinePage then
                local page = site_pages.Find(params.Target, uri_without_params)
                local rank = current_user and not current_user.IsGuest and effective_rank(current_user.Id, current_user.Rank) or 0
                local allowed, why = true, nil
                if page then allowed, why = site_pages.CanView(params.Target, page, rank) end
                if not allowed then
                    req:AddHeader("Content-Type", "text/html")
                    if why == "off" then
                        req:SendError(404, "This page is turned off.")
                    else
                        req:SendError(403, current_user == nil
                            and "You must be logged in to see this page."
                            or "Your rank is not high enough to see this page.")
                    end
                    return
                end
            end

            if current_user ~= nil and not current_user.IsGuest and current_user.Id and current_user.Id > 0
                and sitemap_entry.Page ~= params.OfflinePage
                and not is_legal_exempt(uri_without_params, current_user)
                and core.NeedsLegalReacceptance(current_user.Id) then
                if (req.Method or "GET") == "GET" and not uri_without_params:find("^/v%d+/") and not uri_without_params:find("^/emu/v%d+/") then
                    local nextPath = req.Uri or "/"
                    local encoded = (tostring(nextPath):gsub("[^%w%-_%.~]", function(c)
                        return string.format("%%%02X", string.byte(c))
                    end))
                    req:AddHeader("Location", "/accept-legal?next=" .. encoded)
                    req:SendReplyString(302, "Found", "")
                else
                    req:AddHeader("Content-Type", "text/html")
                    req:SendError(403, "You must accept the updated Terms of Service or Privacy Policy before continuing.")
                end
                return
            end

            local session_tbl = {}
            local session_id = nil
            local session_started = false

            local function do_session_start()
                if session_started then return end
                session_started = true
                local sid = cookies_tbl[SESSION_COOKIE]
                if sid and SESSION_STORE[sid] then
                    session_id = sid
                    SESSION_STORE[sid].last_used = os.time()
                    for k, v in pairs(SESSION_STORE[sid].data) do
                        rawset(session_tbl, k, v)
                    end
                else
                    session_id = generate_session_id()
                    SESSION_STORE[session_id] = { data = {}, last_used = os.time() }
                    req:AddHeader("Set-Cookie", string.format("%s=%s; Path=/; HttpOnly", SESSION_COOKIE, session_id))
                end
            end

            local function session_destroy()
                if session_id then
                    SESSION_STORE[session_id] = nil
                    req:AddHeader("Set-Cookie", string.format("%s=deleted; Max-Age=0; Path=/; HttpOnly", SESSION_COOKIE))
                    session_id = nil
                    for k in pairs(session_tbl) do session_tbl[k] = nil end
                end
            end

            local session_proxy = setmetatable({}, {
                __index    = function(_, k) do_session_start(); return session_tbl[k] end,
                __newindex = function(_, k, v) do_session_start(); session_tbl[k] = v end,
                __pairs    = function(_) do_session_start(); return pairs(session_tbl) end,
            })

            req:AddHeader("Content-Type", "text/html")
            local response_code = 200

            local success, result = pcall(function()
                return lhp.RenderFile(sitemap_entry.Page, {
                    ["_SERVER"] = {
                        LHP_SELF = uri_without_params,
                        SCRIPT_FILENAME = sitemap_entry.Page,
                        SERVER_NAME = req.Headers["Host"] or "",
                        HTTP_HOST = req.Headers["Host"] or "",
                        HTTP_USER_AGENT = req.Headers["User-Agent"] or "",
                        HTTP_ORIGIN = req.Headers["Origin"] or "",
                        HTTP_REFERER = req.Headers["Referer"] or "",
                        REQUEST_METHOD = req.Method or "GET",
                        REMOTE_ADDR = req.PeerIp or "",
                        HTTP_X_FORWARDED_FOR = req.Headers["X-Forwarded-For"] or "",
                        HTTP_X_REAL_IP = req.Headers["X-Real-IP"] or "",
                        QUERY_STRING = uri_with_params_only,
                    },
                    ["rate_limit"] = http_base.RateLimit.Check,
                    ["_GET"] = get_tbl,
                    ["_POST"] = post_tbl,
                    ["_RAW_POST"] = req.PostBody or "",
                    ["_FILES"] = files_tbl,
                    ["_COOKIE"] = cookies_tbl,
                    ["_PARAMS"] = url_params,
                    ["_SESSION"] = session_proxy,
                    ["_USER"] = current_user,
                    ["has_permission"] = function(permission)
                        return core.HasPermission(current_user, permission)
                    end,
                    ["effective_rank"] = effective_rank,
                    ["audit"] = function(action, target, summary)
                        audit(current_user, action, target, summary)
                    end,
                    ["can_manage_user"] = function(target_id, target_rank)
                        return can_manage_user(current_user, target_id, target_rank)
                    end,
                    -- Turns this request into a shell for whoever the ticket was made for. Nothing
                    -- can be sent on the request once it has worked.
                    ["open_shell"] = function(ticket)
                        return req:OpenShell(tostring(ticket or ""))
                    end,
                    -- Turns this request into a live chat socket filed under key.
                    ["open_chat_socket"] = function(key)
                        return req:OpenChatSocket(tostring(key or ""))
                    end,
                    -- Turns this request into a binary WebSocket tunnel relay paired by token and role.
                    ["open_tunnel_relay"] = function(token, role, maxPairs)
                        return req:OpenTunnelRelay(tostring(token or ""), tostring(role or ""), maxPairs)
                    end,
                    -- Sends a file from the file browser's "data" or "install" folder straight from disk.
                    -- Nothing can be sent on the request after it.
                    ["send_file"] = function(root, path, inline, name)
                        return req:SendFile(tostring(root), tostring(path), inline == true, name)
                    end,
                    ["send_rendered_avatar"] = function(desc, opts)
                        return req:SendRenderedAvatar(desc, opts)
                    end,
                    ["send_rendered_avatar_scene"] = function(desc, opts)
                        return req:SendRenderedAvatarScene(desc, opts)
                    end,
                    ["_REQUEST"] = {},
                    ["_ENV"] = {},
                    ["session_destroy"] = session_destroy,
                    ["header"] = function(h, replace, rc)
                        if replace == nil then
                            replace = true
                        end
                        local status = string.match(h, "^HTTP/%S+ (%d+)")
                        if status then
                            response_code = tonumber(status)
                        else
                            local key, value = string.match(h, "([^:]+):%s*(.*)")
                            if key and value then
                                if replace then req:RemoveHeader(key) end
                                req:AddHeader(key, value)
                            end
                        end
                        if rc ~= nil then response_code = rc end
                    end,
                    ["http_response_code"] = function(code)
                        if code ~= nil then response_code = code end
                        return response_code
                    end,
                    ["setcookie"] = function(name, value, expires, path, domain, secure, httponly)
                        assert(name ~= nil, "Parameter #1 \"name\" cannot be nil")

                        expires = expires or 0
                        path = path or ""
                        domain = domain or ""
                        if secure == nil then
                            secure = false
                        end
                        if httponly == nil then
                            httponly = false
                        end

                        -- deletes the cookie if value is empty
                        if value == nil or string.match(value, "^%s*$") then
                            value = "deleted"
                            expires = 1
                        end

                        local cookieHeader = string.format("%s=%s; Max-Age=%d; Path=%s; Domain=%s", name, tostring(value), expires - os.time(), path, domain)
                        if secure then
                            cookieHeader = cookieHeader .. "; Secure"
                        end
                        if httponly then
                            cookieHeader = cookieHeader .. "; HttpOnly"
                        end
                        req:AddHeader("Set-Cookie", cookieHeader)
                    end
                })
            end)

            -- persist any _SESSION mutations back to the store
            if session_id and SESSION_STORE[session_id] then
                SESSION_STORE[session_id].data = {}
                for k, v in pairs(session_tbl) do
                    SESSION_STORE[session_id].data[k] = v
                end
            end

            if success then
                req:SendReplyString(response_code, nil, result)
            else
                req:SendError(500, "LHP Error: Failed to render page \""..sitemap_entry.Page.."\"<br>"..result)
            end
        else
            local vfs = srv:GetVfs()
            if vfs:EntryExists(uri_without_params) then
                local data = vfs:ReadFile(uri_without_params)
                if buffer.len(data) == 0 then
                    error("Failed to read binary data from "..uri_without_params)
                end
                local extension = http_base.GetFileExtension(uri_without_params)
                local mimeType = file_extension_map[extension]
                req:AddHeader("Content-Type", mimeType == nil and "application/octet-stream" or mimeType)
                -- Stylesheets and scripts change with every update, and browsers otherwise keep a stale copy.
                if extension == "css" or extension == "js" then
                    req:AddHeader("Cache-Control", "no-cache")
                end
                req:SendReply(200, nil, data)
            else
                print("File", uri_without_params, "doesn't exist!")
                req:AddHeader("Content-Type", "text/html")
                req:SendError(404, "This page was not found!")
            end
        end
    end)
    srv:MountVolume("/", "/static")
end

function http_base.CreateServer(params)
    local srv = HttpServer.new(params.Name)
    http_base.AttachToServer(srv, params)
    return srv
end

return http_base