reg.SetKeyValueIfNotSet("emu.permissions.overlay", 100)
reg.SetKeyComment("emu.permissions.overlay", "What rank is able to open the in-game admin overlay, spawn models, and use creation tools?")

reg.SetKeyValueIfNotSet("sandbox.toggle_key", "Q")
reg.SetKeyComment("sandbox.toggle_key", "The key that toggles the in-game admin overlay.")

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
    if not q then
        return out
    end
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

emu:AddHandler("/emu/v1/sandbox/catalog", function(req)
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