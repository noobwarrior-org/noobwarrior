-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: HTTP Server Base
-- File: lua/chat_roblox.lua
-- Description: The Roblox app's platform-chat-api on top of chat.lua. Field names follow what the
--              app's AppChat scripts read.
-- Started by: Hattozo
-- Started on: 12/12/2026
-- ////////////////////////////////////////////////////////////////////////////////
local chat = require("plugin://http-base@noobwarrior.org/lua/chat.lua")

local api = {}

local function db() return core.GetMasterDatabase() end
local function first(rows) return type(rows) == "table" and rows[1] or nil end
local function blank(s) return s == nil or tostring(s):match("^%s*$") ~= nil end

local function iso(t)
    return os.date("!%Y-%m-%dT%H:%M:%SZ", tonumber(t) or 0)
end

local function messageOut(m, status)
    local senderId = tonumber(m.SenderUserId)
    local out = {
        id = tostring(m.Id), created_at = iso(m.Created), moderation_type = "trusted_comms",
        visibility = "visible", is_previewable = true, status = status,
    }
    if senderId then
        out.type, out.sender_user_id, out.content = "user", senderId, tostring(m.Body)
    else
        -- The app only knows numeric user ids, so people from other servers show as a system line.
        out.type, out.content = "system", tostring(m.SenderIdentity) .. ": " .. tostring(m.Body)
    end
    return out
end

local function canSee(user, c)
    return c ~= nil and chat.Membership(c.Id, user) ~= nil
end

local function conversationOut(c, user, includeMessages)
    local summary = chat.Summary(c, user)
    local ids, userData = {}, {}
    for _, m in ipairs(chat.Members(c.Id)) do
        local uid = tonumber(m.UserId)
        if uid and #ids < 200 then
            ids[#ids + 1] = uid
            local person = chat.Describe(nil, uid)
            userData[tostring(uid)] = { id = uid, name = person.Name, display_name = person.DisplayName }
        end
    end
    local owner = chat.LocalUserFor(c.OwnerIdentity)
    local last = first(db():QueryTyped("SELECT * FROM ChatMessage WHERE ConversationId = ? AND DeletedAt IS NULL ORDER BY Id DESC LIMIT 1;", tonumber(c.Id)))
    return {
        source = "channels", status = "success",
        type = c.Kind == "direct" and "one_to_one" or "group",
        id = tostring(c.Id),
        -- The app shows name as the title as-is, so DMs and unnamed groups get the title this viewer sees.
        name = summary.Title,
        created_at = iso(c.Created), updated_at = iso(math.max(tonumber(c.LastMessageAt) or 0, tonumber(c.Created) or 0)),
        created_by = owner and tonumber(owner.Id) or ids[1] or 0,
        participant_user_ids = ids, user_data = userData,
        unread_message_count = summary.Unread,
        messages = (includeMessages and last) and { messageOut(last) } or {},
        preview_message = last and messageOut(last) or nil,
        moderation_type = "trusted_comms", user_pending_status = "not_pending", participant_pending_status = "not_pending",
        osa_acknowledgement_status = "not_applicable", user_opted_into_chat_messages = "not_applicable",
    }
end

local function totalUnread(user)
    local n = 0
    for _, s in ipairs(chat.List(user)) do n = n + (tonumber(s.Unread) or 0) end
    return n
end

local function identityFor(userId)
    local u = first(db():QueryTyped("SELECT Name FROM User WHERE Id = ?;", tonumber(userId)))
    return u and chat.IdentityOf(u.Name) or nil
end

local handlers = {}

handlers["v1/metadata"] = function(user)
    local on = chat.CanUse(user)
    local state = on and "enabled" or "disabled"
    return 200, {
        isChatEnabled = on, isChatUserMessagesEnabled = on,
        isGroupChatEnabledByPrivacySetting = state, isChatEnabledByPrivacySetting = state, isChatEnabledByGlobalRules = state,
    }
end

handlers["v1/get-conversation-metadata"] = function(user)
    return 200, { global_unread_message_count = totalUnread(user) }
end

handlers["v1/clear-global-unread-count"] = function() return 200, {} end
handlers["v1/record-modal-sequence-response"] = function() return 200, {} end
-- The app's own "no modal" value; an empty object would leave modal_layout nil and crash the chat screen.
handlers["v2/get-modal-sequence"] = function()
    return 200, { modal_variant = "none", modal_layout = { id = "", seen_record_action = "none", dismissed_record_action = "none" } }
end
handlers["v1/get-conversations-participants-metadata"] = function() return 200, { conversation_participants_metadata = {} } end

handlers["v1/get-chat-moderation-statuses"] = function(user)
    local muted = chat.MutedUntil(user.Id)
    if not muted then return 200, {} end
    return 200, { user_timeout_range = { start_time = iso(os.time()), end_time = iso(muted) } }
end

handlers["v1/get-user-conversations"] = function(user)
    local out = {}
    local rows = db():QueryTyped([[SELECT c.* FROM ChatConversation c JOIN ChatMember m ON m.ConversationId = c.Id
        WHERE m.UserId = ? ORDER BY c.LastMessageAt DESC, c.Id DESC LIMIT 200;]], user.Id) or {}
    for _, c in ipairs(rows) do out[#out + 1] = conversationOut(c, user, true) end
    return 200, { conversations = out, next_cursor = "", previous_cursor = "" }
end

handlers["v1/get-conversations"] = function(user, body)
    local out = {}
    for _, id in ipairs(type(body.ids) == "table" and body.ids or {}) do
        local c = chat.Conversation(tonumber(id))
        if canSee(user, c) then out[#out + 1] = conversationOut(c, user, body.include_messages) end
    end
    return 200, { conversations = out }
end

handlers["v1/get-conversation-messages"] = function(user, _, query)
    local c = chat.Conversation(tonumber(query.conversation_id))
    if not canSee(user, c) then return 403, { errors = { { message = "Not a participant." } } } end
    local limit = math.max(1, math.min(tonumber(query.page_size) or 30, 100))
    local before = tonumber(query.cursor) or 9007199254740991
    local rows = db():QueryTyped([[SELECT * FROM ChatMessage WHERE ConversationId = ? AND Id < ? AND DeletedAt IS NULL
        ORDER BY Id DESC LIMIT ?;]], tonumber(c.Id), before, limit + 1) or {}
    local out = {}
    for i = 1, math.min(#rows, limit) do out[i] = messageOut(rows[i]) end
    local nextCursor = #rows > limit and tostring(rows[limit].Id) or ""
    return 200, { messages = out, next_cursor = nextCursor, previous_cursor = "" }
end

handlers["v1/send-messages"] = function(user, body)
    local cid = tonumber(body.conversation_id)
    if not canSee(user, chat.Conversation(cid)) then return 403, { errors = { { message = "Not a participant." } } } end
    local out = {}
    for _, m in ipairs(type(body.messages) == "table" and body.messages or {}) do
        local sent, err = chat.Send(user, cid, m.content)
        if not sent then return 400, { errors = { { message = err } } } end
        local row = first(db():QueryTyped("SELECT * FROM ChatMessage WHERE Id = ?;", sent.Id))
        out[#out + 1] = messageOut(row, "success")
    end
    return 200, { messages = out }
end

handlers["v1/mark-conversations"] = function(user, body)
    for _, id in ipairs(type(body.conversation_ids) == "table" and body.conversation_ids or {}) do
        local cid = tonumber(id)
        local last = cid and first(db():QueryTyped("SELECT MAX(Id) AS Id FROM ChatMessage WHERE ConversationId = ?;", cid))
        if last and tonumber(last.Id) then
            chat.MarkRead(user, cid, tonumber(last.Id))
            chat.Push(cid, { Type = "read", ConversationId = cid, ActorUserId = user.Id }, user.Id)
        end
    end
    return 200, {}
end

handlers["v1/create-conversations"] = function(user, body)
    local out = {}
    for _, spec in ipairs(type(body.conversations) == "table" and body.conversations or {}) do
        local identities = {}
        for _, uid in ipairs(type(spec.participant_user_ids) == "table" and spec.participant_user_ids or {}) do
            if tonumber(uid) ~= tonumber(user.Id) then identities[#identities + 1] = identityFor(uid) end
        end
        local cid, err
        if spec.type == "one_to_one" then
            if #identities ~= 1 then return 400, { errors = { { message = "Pick one friend." } } } end
            cid, err = chat.OpenDirect(user, identities[1])
        else
            cid, err = chat.CreateGroup(user, spec.name, identities)
        end
        if not cid then return 400, { errors = { { message = err } } } end
        out[#out + 1] = conversationOut(chat.Conversation(cid), user, false)
    end
    return 200, { conversations = out }
end

handlers["v1/update-conversations"] = function(user, body)
    local out = {}
    for _, spec in ipairs(type(body.conversations) == "table" and body.conversations or {}) do
        local ok, err = chat.Rename(user, tonumber(spec.id), spec.name)
        if not ok then return 400, { errors = { { message = err } } } end
        out[#out + 1] = conversationOut(chat.Conversation(tonumber(spec.id)), user, false)
    end
    return 200, { conversations = out }
end

handlers["v1/add-users"] = function(user, body)
    local identities = {}
    for _, uid in ipairs(type(body.user_ids) == "table" and body.user_ids or {}) do identities[#identities + 1] = identityFor(uid) end
    local ok, err = chat.AddToGroup(user, tonumber(body.conversation_id), identities)
    if not ok then return 400, { errors = { { message = err } } } end
    return 200, { conversation_id = tostring(body.conversation_id), status = "success" }
end

handlers["v1/remove-users"] = function(user, body)
    local ids = type(body.user_ids) == "table" and body.user_ids or {}
    if #ids ~= 1 or tonumber(ids[1]) ~= tonumber(user.Id) then
        return 403, { errors = { { message = "You can only remove yourself." } } }
    end
    local ok, err = chat.Leave(user, tonumber(body.conversation_id))
    if not ok then return 400, { errors = { { message = err } } } end
    return 200, { conversation_id = tostring(body.conversation_id), status = "success" }
end

handlers["v1/update-typing-status"] = function(user, body)
    local cid = tonumber(body.conversation_id)
    if not canSee(user, chat.Conversation(cid)) then return 403, {} end
    for _, m in ipairs(chat.Members(cid)) do
        local uid = tonumber(m.UserId)
        if uid and uid ~= tonumber(user.Id) then chat.Push(cid, { Type = "typing", ConversationId = cid, ActorUserId = user.Id }, uid) end
    end
    return 200, {}
end

-- Returns status, body.
function api.Handle(version, action, user, method, body, query)
    local handler = handlers[tostring(version) .. "/" .. tostring(action)]
    if not handler then return 404, { errors = { { message = "Not supported." } } } end
    if action ~= "metadata" and not chat.CanUse(user) then
        return 403, { errors = { { message = "Chat isn't available." } } }
    end
    return handler(user, type(body) == "table" and body or {}, query or {})
end

return api
