-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Master Server
-- File: lua/chat_federation.lua
-- Description: Chats with people on other masters. Every master keeps its own copy. A sender's master
--              signs each message and sends it to every other master with members in the chat. A
--              group's home master decides who is in it.
-- Started by: Hattozo
-- Started on: 12/12/2026
-- ////////////////////////////////////////////////////////////////////////////////
local chat = require("plugin://http-base@noobwarrior.org/lua/chat.lua")

local chatfed = {}

local function fed() return _G.MASTERSERVER_FEDERATION end
local function db() return core.GetMasterDatabase() end
local function first(rows) return type(rows) == "table" and rows[1] or nil end
local function blank(s) return s == nil or tostring(s):match("^%s*$") ~= nil end

local function domainOf(identity)
    local _, domain = fed().ParseIdentity(identity)
    return domain and domain:lower() or nil
end

local function canonical(kind, key, a, b)
    return table.concat({ "chat", kind, tostring(key), tostring(a or ""), tostring(b or "") }, "\n")
end

local function membersCanonical(list)
    local lowered = {}
    for i, identity in ipairs(list) do lowered[i] = tostring(identity):lower() end
    table.sort(lowered)
    return table.concat(lowered, ",")
end

local function remoteDomains(cid, extra)
    local set, out = {}, {}
    local function add(domain)
        if domain and not fed().IsLocalDomain(domain) and not set[domain] then
            set[domain] = true
            out[#out + 1] = domain
        end
    end
    for _, m in ipairs(chat.Members(cid)) do
        if not tonumber(m.UserId) then add(domainOf(m.Identity)) end
    end
    for _, domain in ipairs(extra or {}) do add(tostring(domain):lower()) end
    return out
end

local function queue(domain, fromIdentity, body, payload)
    if fed().PeerAllows(domain, "AllowMessaging") == false then return false end
    payload.From = fromIdentity
    return fed().QueueOutbound(domain, "/fed/v1/chat", hash.GenerateToken(), fromIdentity, body, payload)
end

-- Someone named in a federated action, or nil when it names an account here that doesn't exist.
local function personFor(identity)
    local domain = domainOf(identity)
    if not domain then return nil end
    local person = chat.Describe(identity)
    if person.Remote and fed().IsLocalDomain(domain) then return nil end
    return person
end

local function memberRow(cid, identity)
    return first(db():QueryTyped("SELECT * FROM ChatMember WHERE ConversationId = ? AND Identity = ? COLLATE NOCASE;",
        tonumber(cid), tostring(identity)))
end

-- The local copy for a key, plus what the key says: ("direct", directKey) or ("group", homeDomain, homeId).
local function findByKey(key)
    key = tostring(key or "")
    local directKey = key:match("^direct:(.+)$")
    if directKey then
        return first(db():QueryTyped("SELECT * FROM ChatConversation WHERE DirectKey = ?;", directKey)), "direct", directKey
    end
    local origin, id = key:match("^group:([^/]+)/(%d+)$")
    if not origin then return nil end
    origin, id = origin:lower(), tonumber(id)
    if fed().IsLocalDomain(origin) then
        return first(db():QueryTyped("SELECT * FROM ChatConversation WHERE Id = ? AND Kind = 'group' AND OriginDomain IS NULL;", id)),
            "group", origin, id
    end
    return first(db():QueryTyped("SELECT * FROM ChatConversation WHERE OriginDomain = ? AND RemoteId = ?;", origin, id)),
        "group", origin, id
end

local function localActor(c)
    if domainOf(c.OwnerIdentity) and fed().IsLocalDomain(domainOf(c.OwnerIdentity)) then return c.OwnerIdentity end
    for _, m in ipairs(chat.Members(c.Id)) do
        if tonumber(m.UserId) then return m.Identity end
    end
    return nil
end

-- Outgoing ------------------------------------------------------------------------

function chatfed.Message(c, message, actionId)
    local key = chat.Key(c)
    for _, domain in ipairs(remoteDomains(c.Id)) do
        queue(domain, message.Sender.Identity, canonical("message", key, actionId, message.Body),
            { Type = "message", Conversation = key, MessageId = actionId, Body = message.Body })
    end
end

function chatfed.Deleted(c, m)
    if blank(m.ActionId) then return end
    local key = chat.Key(c)
    for _, domain in ipairs(remoteDomains(c.Id)) do
        queue(domain, m.SenderIdentity, canonical("delete", key, m.ActionId),
            { Type = "delete", Conversation = key, MessageId = m.ActionId })
    end
end

-- Sent by a group's home master whenever its members or title change. extraDomains reach people who just left.
function chatfed.Members(cid, actorIdentity, extraDomains)
    local c = chat.Conversation(cid)
    if not c or c.Kind ~= "group" or c.OriginDomain ~= nil then return end
    local key, title, list = chat.Key(c), tostring(c.Title or ""), {}
    for _, m in ipairs(chat.Members(cid)) do list[#list + 1] = tostring(m.Identity) end
    for _, domain in ipairs(remoteDomains(cid, extraDomains)) do
        queue(domain, actorIdentity, canonical("members", key, title, membersCanonical(list)),
            { Type = "members", Conversation = key, Title = title, Members = list })
    end
end

-- A member here asks the group's home master to add friends, let them leave, or rename the group.
function chatfed.Request(c, actorIdentity, op, arg)
    if type(arg) == "table" then arg = table.concat(arg, ",") end
    local key = chat.Key(c)
    return queue(c.OriginDomain, actorIdentity, canonical("request", key, op, arg),
        { Type = "request", Conversation = key, Op = op, Arg = tostring(arg or "") })
end

-- Incoming ------------------------------------------------------------------------

local function insertMessage(c, from, body, messageId)
    if first(db():QueryTyped("SELECT 1 FROM ChatMessage WHERE ActionId = ?;", messageId)) then return true end
    db():QueryTyped("INSERT INTO ChatMessage (ConversationId, SenderIdentity, Body, ActionId) VALUES (?, ?, ?, ?);",
        tonumber(c.Id), from, body, messageId)
    local mid = chat.LastInsertId()
    db():QueryTyped("UPDATE ChatConversation SET LastMessageAt = unixepoch() WHERE Id = ?;", tonumber(c.Id))
    local row = first(db():QueryTyped("SELECT * FROM ChatMessage WHERE Id = ?;", mid))
    if row then chat.Push(c.Id, { Type = "message", Message = chat.MessageOut(row) }) end
    return true
end

local function receiveMessage(from, key, body, messageId)
    body = tostring(body or "")
    if body:match("^%s*$") or #body > chat.MAX_BODY then return nil, "bad message body" end
    if blank(messageId) or #tostring(messageId) > 128 then return nil, "bad message id" end
    local c, kind, directKey = findByKey(key)
    if kind == "direct" then
        local a, b = directKey:match("^([^|]+)|([^|]+)$")
        local lowered = from:lower()
        if not a or (a ~= lowered and b ~= lowered) then return nil, "sender isn't in this conversation" end
        local recipient = chat.LocalUserFor(a == lowered and b or a)
        if not recipient then return nil, "no such user on this server" end
        if fed().UserBlocked(recipient.Id, from) then return nil, "recipient has blocked that identity" end
        if not chat.IsFriend(recipient, from) then return nil, "recipient isn't friends with the sender" end
        if not c then
            db():QueryTyped("INSERT OR IGNORE INTO ChatConversation (Kind, OwnerIdentity, DirectKey, LastMessageAt) VALUES ('direct', ?, ?, unixepoch());",
                from, directKey)
            c = findByKey(key)
            if not c then return nil, "couldn't open the conversation" end
        end
        chat.AddMember(c.Id, chat.Describe(nil, recipient.Id))
        chat.AddMember(c.Id, { Identity = from })
    elseif kind == "group" then
        if not c then return nil, "no such conversation here" end
        if not memberRow(c.Id, from) then return nil, "sender isn't in this conversation" end
    else
        return nil, "malformed conversation"
    end
    return insertMessage(c, from, body, tostring(messageId))
end

local function receiveDelete(from, key, messageId)
    local c = findByKey(key)
    if not c then return true end
    local m = first(db():QueryTyped("SELECT Id FROM ChatMessage WHERE ConversationId = ? AND ActionId = ? AND SenderIdentity = ? COLLATE NOCASE AND DeletedAt IS NULL;",
        tonumber(c.Id), tostring(messageId), from))
    if m then
        db():QueryTyped("UPDATE ChatMessage SET DeletedAt = unixepoch(), DeletedBy = ? WHERE Id = ?;", from, tonumber(m.Id))
        chat.Push(c.Id, { Type = "deleted", ConversationId = tonumber(c.Id), MessageId = tonumber(m.Id) })
    end
    return true
end

local function receiveMembers(from, key, title, members)
    local c, kind, origin, homeId = findByKey(key)
    if kind ~= "group" then return nil, "malformed conversation" end
    if origin ~= domainOf(from) or fed().IsLocalDomain(origin) then
        return nil, "only a group's home server can change who is in it"
    end
    title = tostring(title or ""):sub(1, 100)

    local wanted, people = {}, {}
    for _, identity in ipairs(members) do
        if #people >= chat.MAX_GROUP_MEMBERS then break end
        local person = personFor(identity)
        local k = person and person.Identity:lower()
        if k and not wanted[k] then
            wanted[k] = true
            people[#people + 1] = person
        end
    end

    local existing = {}
    if c then
        for _, m in ipairs(chat.Members(c.Id)) do existing[tostring(m.Identity):lower()] = m end
    end

    -- Someone here is only pulled into a new group if they're friends with someone already in it.
    local function welcome(person)
        local u = { Id = person.UserId }
        if fed().UserBlocked(person.UserId, from) then return false end
        for _, other in ipairs(people) do
            if other.Identity:lower() ~= person.Identity:lower() and chat.IsFriend(u, other.Identity) then return true end
        end
        return false
    end

    local adding = {}
    for _, person in ipairs(people) do
        if not existing[person.Identity:lower()] and (person.Remote or welcome(person)) then adding[#adding + 1] = person end
    end

    if not c then
        local anyLocal = false
        for _, person in ipairs(adding) do if not person.Remote then anyLocal = true end end
        if not anyLocal then return true end
        db():QueryTyped([[INSERT OR IGNORE INTO ChatConversation (Kind, Title, OwnerIdentity, OriginDomain, RemoteId, LastMessageAt)
            VALUES ('group', NULLIF(?, ''), ?, ?, ?, unixepoch());]], title, from, origin, homeId)
        c = findByKey(key)
        if not c then return nil, "couldn't create the conversation" end
    else
        db():QueryTyped("UPDATE ChatConversation SET Title = NULLIF(?, '') WHERE Id = ?;", title, tonumber(c.Id))
    end

    for _, person in ipairs(adding) do chat.AddMember(c.Id, person) end
    local removedUsers = {}
    for k, m in pairs(existing) do
        if not wanted[k] then
            db():QueryTyped("DELETE FROM ChatMember WHERE ConversationId = ? AND Identity = ?;", tonumber(c.Id), m.Identity)
            if tonumber(m.UserId) then removedUsers[#removedUsers + 1] = tonumber(m.UserId) end
        end
    end

    chat.Push(c.Id, { Type = "members", ConversationId = tonumber(c.Id) })
    for _, userId in ipairs(removedUsers) do chat.Push(c.Id, { Type = "members", ConversationId = tonumber(c.Id) }, userId) end
    return true
end

local function receiveRequest(from, key, op, arg)
    local c, kind = findByKey(key)
    if kind ~= "group" or not c or c.OriginDomain ~= nil then return nil, "no such group is hosted here" end
    if not memberRow(c.Id, from) then return nil, "sender isn't in this conversation" end
    arg = tostring(arg or "")
    local extra
    if op == "add" then
        local count = #chat.Members(c.Id)
        for identity in arg:gmatch("[^,]+") do
            if count >= chat.MAX_GROUP_MEMBERS then break end
            local person = personFor(identity)
            if person and not memberRow(c.Id, person.Identity) then
                local u = not person.Remote and { Id = person.UserId } or nil
                if person.Remote or (chat.IsFriend(u, from) and not fed().UserBlocked(person.UserId, from)) then
                    chat.AddMember(c.Id, person)
                    count = count + 1
                end
            end
        end
    elseif op == "leave" then
        db():QueryTyped("DELETE FROM ChatMember WHERE ConversationId = ? AND Identity = ? COLLATE NOCASE;", tonumber(c.Id), from)
        extra = { domainOf(from) }
    elseif op == "rename" then
        db():QueryTyped("UPDATE ChatConversation SET Title = NULLIF(?, '') WHERE Id = ?;", arg:sub(1, 100), tonumber(c.Id))
    else
        return nil, "unknown request"
    end
    chat.Push(c.Id, { Type = "members", ConversationId = tonumber(c.Id) })
    local actor = localActor(c)
    if actor then chatfed.Members(c.Id, actor, extra) end
    return true
end

-- Returns ok, err, retry, like the other federation receivers.
function chatfed.Receive(body)
    local from = tostring(body.From or "")
    local _, fromDomain = fed().ParseIdentity(from)
    if not fromDomain then return nil, "malformed sender identity", false end
    if blank(body.ActionId) then return nil, "missing action id", false end
    if not chat.Enabled() then return nil, "chat is turned off on this server", false end
    if fed().ActionSeen(body.ActionId) then return true end
    if fed().PeerAllows(fromDomain, "AllowMessaging") == false then
        return nil, "that server may not use chat here", false
    end

    local t, key = tostring(body.Type or ""), tostring(body.Conversation or "")
    local signed
    if t == "message" then
        signed = canonical("message", key, body.MessageId, body.Body)
    elseif t == "delete" then
        signed = canonical("delete", key, body.MessageId)
    elseif t == "members" then
        if type(body.Members) ~= "table" then return nil, "missing members", false end
        signed = canonical("members", key, body.Title, membersCanonical(body.Members))
    elseif t == "request" then
        signed = canonical("request", key, body.Op, body.Arg)
    else
        return nil, "unknown chat action", false
    end

    local ok, err, retry = fed().VerifyRemoteAction(from, body.ActionId, signed, body.Signature, body.Timestamp)
    if not ok then return nil, err, retry end

    local done, why
    if t == "message" then
        done, why = receiveMessage(from, key, body.Body, body.MessageId)
    elseif t == "delete" then
        done, why = receiveDelete(from, key, body.MessageId)
    elseif t == "members" then
        done, why = receiveMembers(from, key, body.Title, body.Members)
    else
        done, why = receiveRequest(from, key, tostring(body.Op or ""), body.Arg)
    end
    if not done then return nil, why, false end
    fed().MarkActionSeen(body.ActionId, "chat")
    return true
end

return chatfed
