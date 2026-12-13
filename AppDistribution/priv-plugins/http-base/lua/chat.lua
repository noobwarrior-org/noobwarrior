-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: HTTP Server Base
-- File: lua/chat.lua
-- Description: Live chat for both websites: direct messages with friends, group chats and rooms.
-- Started by: Hattozo
-- Started on: 12/12/2026
-- ////////////////////////////////////////////////////////////////////////////////
local chat = {}

chat.MAX_BODY = 2000
chat.MAX_GROUP_MEMBERS = 50
chat.PAGE_SIZE = 50
chat.WARNING = "Chats aren't end-to-end encrypted. Moderators on this server can read them."

local function db() return core.GetMasterDatabase() end
local function first(rows) return type(rows) == "table" and rows[1] or nil end
local function blank(s) return s == nil or tostring(s):match("^%s*$") ~= nil end

function chat.LocalDomain()
    if _G.MASTERSERVER_DOMAIN then return _G.MASTERSERVER_DOMAIN() end
    return "local"
end

function chat.IdentityOf(name)
    return tostring(name) .. "@" .. chat.LocalDomain()
end

function chat.Enabled()
    return reg.GetKeyValue("emu.chat.enabled") ~= false and db() ~= nil and db():AllowsRuntimeWrites()
end

function chat.CanUse(user)
    return user ~= nil and user.Id ~= nil and chat.Enabled() and core.HasPermission(user, "chat.use")
end

local function userRow(id)
    return first(db():QueryTyped("SELECT Id, Name, COALESCE(NULLIF(DisplayName, ''), Name) AS DisplayName FROM User WHERE Id = ?;", tonumber(id)))
end

local function userByName(name)
    return first(db():QueryTyped("SELECT Id, Name, COALESCE(NULLIF(DisplayName, ''), Name) AS DisplayName FROM User WHERE Name = ? COLLATE NOCASE;", tostring(name)))
end

-- A local account for user@<our domain> or a bare name, else nil (the identity is someone elsewhere).
function chat.LocalUserFor(identity)
    identity = tostring(identity or "")
    local name, domain = identity:match("^([^@]+)@(.+)$")
    if name == nil then return userByName(identity) end
    if domain:lower() ~= chat.LocalDomain():lower() and not (_G.MASTERSERVER_FEDERATION and _G.MASTERSERVER_FEDERATION.IsLocalDomain(domain)) then
        return nil
    end
    return userByName(name)
end

function chat.Describe(identity, userId)
    local u = userId and userRow(userId) or chat.LocalUserFor(identity)
    if u then
        return { Identity = chat.IdentityOf(u.Name), UserId = tonumber(u.Id), Name = tostring(u.Name),
            DisplayName = tostring(u.DisplayName), Url = string.format("/users/%d/profile", tonumber(u.Id)), Remote = false }
    end
    identity = tostring(identity or "")
    local name, domain = identity:match("^([^@]+)@(.+)$")
    name = name or identity
    local avatar
    local fed = _G.MASTERSERVER_FEDERATION
    if fed and domain then
        local base = fed.ResolveBaseUrl(domain)
        if not blank(base) then avatar = base .. "/fed/v1/headshot?handle=" .. name end
    end
    return { Identity = identity, Name = name, DisplayName = identity, Remote = true, AvatarUrl = avatar,
        Url = _G.MASTERSERVER_PROFILE_URL and _G.MASTERSERVER_PROFILE_URL(identity) or nil }
end

-- Friends on this site: the master's federated friend list when there is one, plus account friends.
function chat.Friends(user)
    local out, seen = {}, {}
    local function add(person)
        local key = tostring(person.Identity):lower()
        if not seen[key] then seen[key] = true; out[#out + 1] = person end
    end
    if _G.MASTERSERVER_FRIENDS then
        for _, f in ipairs(_G.MASTERSERVER_FRIENDS.List(user.Id) or {}) do
            add(f.Remote and chat.Describe(f.Identity) or chat.Describe(nil, f.Id))
        end
    end
    local rows = db():QueryTyped([[
        SELECT FriendId AS OtherId FROM UserFriends WHERE Id = ?1 AND (UnfriendedSince IS NULL OR UnfriendedSince = 0)
        UNION SELECT Id AS OtherId FROM UserFriends WHERE FriendId = ?1 AND (UnfriendedSince IS NULL OR UnfriendedSince = 0);]], user.Id)
    for _, r in ipairs(type(rows) == "table" and rows or {}) do
        local person = chat.Describe(nil, r.OtherId)
        if not person.Remote then add(person) end
    end
    table.sort(out, function(a, b) return a.DisplayName:lower() < b.DisplayName:lower() end)
    return out
end

function chat.IsFriend(user, identity)
    identity = tostring(identity or "")
    if _G.MASTERSERVER_FRIENDS and _G.MASTERSERVER_FRIENDS.Status(user.Id, identity) == "friends" then return true end
    local other = chat.LocalUserFor(identity)
    if not other then return false end
    return first(db():QueryTyped([[SELECT 1 FROM UserFriends WHERE ((Id = ?1 AND FriendId = ?2) OR (Id = ?2 AND FriendId = ?1))
        AND (UnfriendedSince IS NULL OR UnfriendedSince = 0) LIMIT 1;]], user.Id, tonumber(other.Id))) ~= nil
end

-- Moderation ------------------------------------------------------------------

function chat.MutedUntil(userId)
    local row = first(db():QueryTyped("SELECT Until FROM ChatMute WHERE UserId = ?;", tonumber(userId)))
    local untilTs = row and tonumber(row.Until) or 0
    return untilTs > os.time() and untilTs or nil
end

function chat.Mute(moderator, userId, minutes, reason)
    minutes = math.max(1, math.floor(tonumber(minutes) or 60))
    db():QueryTyped([[INSERT INTO ChatMute (UserId, Until, Reason, ById) VALUES (?, ?, ?, ?)
        ON CONFLICT (UserId) DO UPDATE SET Until = excluded.Until, Reason = excluded.Reason, ById = excluded.ById, Created = unixepoch();]],
        tonumber(userId), os.time() + minutes * 60, tostring(reason or ""):sub(1, 500), moderator.Id)
end

function chat.Unmute(userId)
    db():QueryTyped("DELETE FROM ChatMute WHERE UserId = ?;", tonumber(userId))
end

local lastPurge = 0
function chat.Purge()
    local days = tonumber(reg.GetKeyValue("emu.chat.retention_days")) or 0
    if days <= 0 or os.time() - lastPurge < 3600 then return end
    lastPurge = os.time()
    db():QueryTyped([[DELETE FROM ChatMessage WHERE Created < ? AND Id NOT IN
        (SELECT TargetId FROM Report WHERE TargetType = 'chat');]], os.time() - days * 86400)
end

-- Conversations -----------------------------------------------------------------

local function conversation(id)
    return first(db():QueryTyped("SELECT * FROM ChatConversation WHERE Id = ?;", tonumber(id)))
end
chat.Conversation = conversation

local function membership(cid, user)
    return first(db():QueryTyped("SELECT * FROM ChatMember WHERE ConversationId = ? AND UserId = ?;", tonumber(cid), user.Id))
end
chat.Membership = membership

function chat.Members(cid)
    return db():QueryTyped("SELECT Identity, UserId, Role, LastReadMessageId FROM ChatMember WHERE ConversationId = ?;", tonumber(cid)) or {}
end

local function addMember(cid, person, role)
    db():QueryTyped("INSERT OR IGNORE INTO ChatMember (ConversationId, Identity, UserId, Role) VALUES (?, ?, ?, ?);",
        tonumber(cid), person.Identity, person.UserId, role or "member")
end
chat.AddMember = addMember

-- The same on every server that has a copy: a DM by its two identities, a group by its home server and id there.
function chat.Key(c)
    if c.Kind == "direct" then return "direct:" .. tostring(c.DirectKey) end
    if c.OriginDomain ~= nil then return "group:" .. tostring(c.OriginDomain):lower() .. "/" .. tostring(c.RemoteId) end
    return "group:" .. chat.LocalDomain():lower() .. "/" .. tostring(c.Id)
end

local function federation()
    local f = _G.NW_CHAT_FEDERATION
    return (f and _G.MASTERSERVER_DOMAIN) and f or nil
end

local function federate(fn, ...)
    local f = federation()
    if f and f[fn] then
        local ok, err = pcall(f[fn], ...)
        if not ok then print("[Chat] Federation " .. fn .. " failed: " .. tostring(err)) end
    end
end

function chat.LastInsertId()
    local row = first(db():Query("SELECT last_insert_rowid() AS Id;"))
    return row and tonumber(row.Id)
end

local robloxTypes = {
    message = "MessageCreated", conversation = "ChannelCreated", members = "ParticipantsAdded",
    closed = "ChannelUpdated", read = "ChannelMarkedRead", typing = "ParticipantTyping",
}

-- The same event as the Roblox app's realtime hub expects it, sent through the "rbx:user:<id>" keys.
local function pushRoblox(cid, event, userIds)
    local kind = robloxTypes[event.Type]
    local c = kind and first(db():QueryTyped("SELECT Kind FROM ChatConversation WHERE Id = ?;", tonumber(cid)))
    if not c then return end
    local actor = event.ActorUserId or (event.Message and event.Message.Sender and event.Message.Sender.UserId)
    for _, userId in ipairs(userIds) do
        local t = kind
        if event.Type == "members" and not first(db():QueryTyped("SELECT 1 FROM ChatMember WHERE ConversationId = ? AND UserId = ?;", tonumber(cid), userId)) then
            t = "RemovedFromChannel"
        end
        local detail = {
            Type = t, ChannelId = tostring(cid), ChannelVertical = "PlatformChat",
            ChannelType = c.Kind == "direct" and "PlatformChatOneToOne" or "PlatformChatGroup",
            Actor = { Id = tostring(actor or ""), Type = "User" },
            IsTyping = event.Type == "typing" or nil,
        }
        core.ChatPush("rbx:user:" .. tostring(userId), json.stringify({ Namespace = "CommunicationChannels", Detail = json.stringify(detail) }))
    end
end

-- Sends an event to every local member's open chat sockets and to their Roblox app.
function chat.Push(cid, event, onlyUserId)
    local text = json.stringify(event)
    local targets = {}
    if onlyUserId then
        targets[1] = tonumber(onlyUserId)
    else
        for _, m in ipairs(chat.Members(cid)) do
            if tonumber(m.UserId) then targets[#targets + 1] = tonumber(m.UserId) end
        end
    end
    for _, userId in ipairs(targets) do core.ChatPush("user:" .. tostring(userId), text) end
    pushRoblox(cid, event, targets)
end

function chat.Summary(c, user)
    local title = c.Title
    local others = {}
    for _, m in ipairs(chat.Members(c.Id)) do
        if tonumber(m.UserId) ~= tonumber(user.Id) then
            local person = chat.Describe(m.Identity, tonumber(m.UserId))
            person.Role = m.Role
            others[#others + 1] = person
        end
    end
    if c.Kind == "direct" then
        title = others[1] and others[1].DisplayName or "Direct message"
    elseif blank(title) then
        local names = {}
        for i, o in ipairs(others) do if i <= 3 then names[#names + 1] = o.DisplayName end end
        title = #names > 0 and table.concat(names, ", ") or "Group chat"
    end
    local faces = {}
    if c.Kind == "room" then
        local seen = {}
        local recentSenders = db():QueryTyped([[SELECT SenderIdentity, SenderUserId FROM ChatMessage WHERE ConversationId = ?
            AND DeletedAt IS NULL ORDER BY Id DESC LIMIT 50;]], c.Id) or {}
        for _, r in ipairs(recentSenders) do
            local key = tostring(r.SenderIdentity):lower()
            if not seen[key] and #faces < 4 then
                seen[key] = true
                faces[#faces + 1] = chat.Describe(r.SenderIdentity, tonumber(r.SenderUserId))
            end
        end
        for _, m in ipairs(chat.Members(c.Id)) do
            local key = tostring(m.Identity):lower()
            if #faces >= 4 then break end
            if not seen[key] then
                seen[key] = true
                faces[#faces + 1] = chat.Describe(m.Identity, tonumber(m.UserId))
            end
        end
    else
        for i = 1, math.min(4, #others) do faces[i] = others[i] end
    end
    local me = membership(c.Id, user)
    local unread = 0
    if me then
        local row = first(db():QueryTyped("SELECT COUNT(*) AS C FROM ChatMessage WHERE ConversationId = ? AND Id > ? AND DeletedAt IS NULL AND (SenderUserId IS NULL OR SenderUserId <> ?);",
            c.Id, tonumber(me.LastReadMessageId) or 0, user.Id))
        unread = row and tonumber(row.C) or 0
    end
    local last = first(db():QueryTyped("SELECT Id, SenderIdentity, SenderUserId, Body, Created FROM ChatMessage WHERE ConversationId = ? AND DeletedAt IS NULL ORDER BY Id DESC LIMIT 1;", c.Id))
    return {
        Id = tonumber(c.Id), Kind = c.Kind, Title = tostring(title), Description = c.Description,
        Closed = tonumber(c.Closed) == 1, Pinned = tonumber(c.Pinned) == 1, Joined = me ~= nil, Role = me and me.Role or nil,
        MyPinned = me ~= nil and tonumber(me.Pinned) == 1,
        CanEdit = chat.CanEdit(user, c), Remote = c.OriginDomain ~= nil,
        Unread = unread, LastMessageAt = tonumber(c.LastMessageAt) or 0,
        Members = c.Kind ~= "room" and others or nil,
        Faces = faces,
        LastMessage = last and { Body = tostring(last.Body):sub(1, 140), Sender = chat.Describe(last.SenderIdentity, tonumber(last.SenderUserId)).DisplayName,
            Created = tonumber(last.Created) } or nil,
    }
end

function chat.List(user)
    local rows = db():QueryTyped([[SELECT c.* FROM ChatConversation c JOIN ChatMember m ON m.ConversationId = c.Id
        WHERE m.UserId = ? ORDER BY c.LastMessageAt DESC, c.Id DESC LIMIT 200;]], user.Id) or {}
    local out = {}
    for _, c in ipairs(rows) do out[#out + 1] = chat.Summary(c, user) end
    return out
end

function chat.Rooms(user)
    local rows = db():QueryTyped("SELECT * FROM ChatConversation WHERE Kind = 'room' AND Closed = 0 AND OriginDomain IS NULL ORDER BY Pinned DESC, Title COLLATE NOCASE;") or {}
    local out = {}
    for _, c in ipairs(rows) do out[#out + 1] = chat.Summary(c, user) end
    return out
end

function chat.OpenDirect(user, identity)
    local me = chat.Describe(nil, user.Id)
    local other = chat.Describe(identity)
    if other.Identity:lower() == me.Identity:lower() then return nil, "You can't message yourself." end
    if not chat.IsFriend(user, other.Identity) then return nil, "You can only message your friends." end
    local a, b = me.Identity:lower(), other.Identity:lower()
    local key = a < b and (a .. "|" .. b) or (b .. "|" .. a)
    local existing = first(db():QueryTyped("SELECT Id FROM ChatConversation WHERE DirectKey = ?;", key))
    if existing then
        addMember(existing.Id, me)
        return tonumber(existing.Id)
    end
    db():QueryTyped("INSERT INTO ChatConversation (Kind, OwnerIdentity, DirectKey, LastMessageAt) VALUES ('direct', ?, ?, unixepoch());", me.Identity, key)
    local cid = chat.LastInsertId()
    addMember(cid, me, "owner")
    addMember(cid, other)
    return cid
end

function chat.CreateGroup(user, title, identities)
    local me = chat.Describe(nil, user.Id)
    local members = {}
    for _, identity in ipairs(type(identities) == "table" and identities or {}) do
        if #members >= chat.MAX_GROUP_MEMBERS - 1 then break end
        if chat.IsFriend(user, identity) then members[#members + 1] = chat.Describe(identity) end
    end
    if #members == 0 then return nil, "Pick at least one friend to chat with." end
    db():QueryTyped("INSERT INTO ChatConversation (Kind, Title, OwnerIdentity, LastMessageAt) VALUES ('group', NULLIF(?, ''), ?, unixepoch());",
        tostring(title or ""):sub(1, 100), me.Identity)
    local cid = chat.LastInsertId()
    addMember(cid, me, "owner")
    for _, m in ipairs(members) do addMember(cid, m) end
    for _, m in ipairs(chat.Members(cid)) do
        if tonumber(m.UserId) then
            chat.Push(cid, { Type = "conversation", Conversation = chat.Summary(conversation(cid), { Id = tonumber(m.UserId) }) }, tonumber(m.UserId))
        end
    end
    federate("Members", cid, me.Identity)
    return cid
end

function chat.AddToGroup(user, cid, identities)
    local c, me = conversation(cid), membership(cid, user)
    if not c or c.Kind ~= "group" or not me then return nil, "That isn't one of your group chats." end
    if c.OriginDomain ~= nil then
        local wanted = {}
        for _, identity in ipairs(type(identities) == "table" and identities or {}) do
            if chat.IsFriend(user, identity) then wanted[#wanted + 1] = chat.Describe(identity).Identity end
        end
        if #wanted > 0 then federate("Request", c, me.Identity, "add", wanted) end
        return true
    end
    local count = #chat.Members(cid)
    for _, identity in ipairs(type(identities) == "table" and identities or {}) do
        if count >= chat.MAX_GROUP_MEMBERS then break end
        if chat.IsFriend(user, identity) then
            addMember(cid, chat.Describe(identity))
            count = count + 1
        end
    end
    chat.Push(cid, { Type = "members", ConversationId = tonumber(cid) })
    federate("Members", cid, me.Identity)
    return true
end

function chat.Leave(user, cid)
    local c = conversation(cid)
    if not c or c.Kind == "direct" then return nil, "You can't leave a direct message." end
    local me = membership(cid, user)
    if not me then return true end
    db():QueryTyped("DELETE FROM ChatMember WHERE ConversationId = ? AND UserId = ?;", tonumber(cid), user.Id)
    chat.Push(cid, { Type = "members", ConversationId = tonumber(cid) })
    chat.Push(cid, { Type = "members", ConversationId = tonumber(cid), ActorUserId = user.Id }, user.Id)
    if c.Kind == "group" then
        if c.OriginDomain ~= nil then federate("Request", c, me.Identity, "leave") else federate("Members", cid, me.Identity) end
    end
    return true
end

-- Whoever made a group or room, or staff: chat.moderate for groups, chat.rooms or chat.moderate for rooms.
function chat.CanEdit(user, c)
    if c == nil or c.Kind == "direct" or user == nil then return false end
    local me = membership(c.Id, user)
    if me and me.Role == "owner" then return true end
    if c.Kind == "room" then
        return core.HasPermission(user, "chat.rooms") or core.HasPermission(user, "chat.moderate")
    end
    return core.HasPermission(user, "chat.moderate")
end

function chat.Edit(user, cid, title, description)
    local c = conversation(cid)
    if not chat.CanEdit(user, c) then return nil, "You can't edit this chat." end
    title = tostring(title or ""):gsub("^%s+", ""):gsub("%s+$", ""):sub(1, 100)
    if c.Kind == "room" and title == "" then return nil, "A room needs a name." end
    if c.Kind == "group" and c.OriginDomain ~= nil then
        local me = membership(cid, user)
        if me then federate("Request", c, me.Identity, "rename", title) end
        return true
    end
    if c.Kind == "room" then
        db():QueryTyped("UPDATE ChatConversation SET Title = ?, Description = ? WHERE Id = ?;",
            title, tostring(description or ""):sub(1, 500), tonumber(cid))
    else
        db():QueryTyped("UPDATE ChatConversation SET Title = NULLIF(?, '') WHERE Id = ?;", title, tonumber(cid))
    end
    chat.Push(cid, { Type = "members", ConversationId = tonumber(cid) })
    if c.Kind == "group" then federate("Members", cid, chat.Describe(nil, user.Id).Identity) end
    return true
end

function chat.RemoveMember(user, cid, identity)
    local c = conversation(cid)
    if not c or c.Kind ~= "group" then return nil, "Only group chats have members to remove." end
    if not chat.CanEdit(user, c) then return nil, "You can't remove people from this chat." end
    if c.OriginDomain ~= nil then return nil, "This group lives on another server, so members are removed there." end
    local target = first(db():QueryTyped("SELECT Identity, UserId, Role FROM ChatMember WHERE ConversationId = ? AND Identity = ? COLLATE NOCASE;",
        tonumber(cid), tostring(identity or "")))
    if not target then return nil, "They aren't in this chat." end
    if tonumber(target.UserId) == tonumber(user.Id) then return nil, "Use Leave to leave the chat yourself." end
    if target.Role == "owner" and not core.HasPermission(user, "chat.moderate") then return nil, "You can't remove the person who made the chat." end
    db():QueryTyped("DELETE FROM ChatMember WHERE ConversationId = ? AND Identity = ?;", tonumber(cid), target.Identity)
    chat.Push(cid, { Type = "members", ConversationId = tonumber(cid) })
    if tonumber(target.UserId) then
        chat.Push(cid, { Type = "members", ConversationId = tonumber(cid), ActorUserId = tonumber(target.UserId) }, tonumber(target.UserId))
    end
    federate("Members", cid, chat.Describe(nil, user.Id).Identity)
    return target
end

function chat.Rename(user, cid, title)
    local c, me = conversation(cid), membership(cid, user)
    if not c or not me or c.Kind == "direct" then return nil, "You can't rename this chat." end
    if c.Kind == "room" and not core.HasPermission(user, "chat.rooms") then return nil, "Only staff can rename rooms." end
    title = tostring(title or ""):sub(1, 100)
    if c.Kind == "group" and c.OriginDomain ~= nil then
        federate("Request", c, me.Identity, "rename", title)
        return true
    end
    db():QueryTyped("UPDATE ChatConversation SET Title = NULLIF(?, '') WHERE Id = ?;", title, tonumber(cid))
    chat.Push(cid, { Type = "members", ConversationId = tonumber(cid) })
    if c.Kind == "group" then federate("Members", cid, me.Identity) end
    return true
end

function chat.CreateRoom(user, title, description)
    if not core.HasPermission(user, "chat.rooms") then return nil, "You can't create rooms." end
    title = tostring(title or ""):gsub("^%s+", ""):gsub("%s+$", ""):sub(1, 100)
    if title == "" then return nil, "Give the room a name." end
    db():QueryTyped("INSERT INTO ChatConversation (Kind, Title, Description, OwnerIdentity, LastMessageAt) VALUES ('room', ?, ?, ?, unixepoch());",
        title, tostring(description or ""):sub(1, 500), chat.Describe(nil, user.Id).Identity)
    local cid = chat.LastInsertId()
    addMember(cid, chat.Describe(nil, user.Id), "owner")
    return cid
end

function chat.JoinRoom(user, cid)
    local c = conversation(cid)
    if not c or c.Kind ~= "room" or tonumber(c.Closed) == 1 then return nil, "That room isn't open." end
    addMember(cid, chat.Describe(nil, user.Id))
    return true
end

function chat.SetRoomClosed(user, cid, closed)
    if not (core.HasPermission(user, "chat.rooms") or core.HasPermission(user, "chat.moderate")) then return nil, "You can't close rooms." end
    local c = conversation(cid)
    if not c or c.Kind ~= "room" then return nil, "That isn't a room." end
    db():QueryTyped("UPDATE ChatConversation SET Closed = ? WHERE Id = ?;", closed and 1 or 0, tonumber(cid))
    chat.Push(cid, { Type = "closed", ConversationId = tonumber(cid), Closed = closed == true })
    return true
end

-- Pins a chat to the top of this person's own Chats list only.
function chat.SetMyPin(user, cid, pinned)
    if membership(cid, user) == nil then return nil, "Join the chat to pin it." end
    db():QueryTyped("UPDATE ChatMember SET Pinned = ? WHERE ConversationId = ? AND UserId = ?;", pinned and 1 or 0, tonumber(cid), user.Id)
    return true
end

function chat.SetRoomPinned(user, cid, pinned)
    if not core.HasPermission(user, "chat.rooms") then return nil, "You can't pin rooms." end
    local c = conversation(cid)
    if not c or c.Kind ~= "room" then return nil, "That isn't a room." end
    db():QueryTyped("UPDATE ChatConversation SET Pinned = ? WHERE Id = ?;", pinned and 1 or 0, tonumber(cid))
    chat.Push(cid, { Type = "members", ConversationId = tonumber(cid) })
    return true
end

-- Messages ----------------------------------------------------------------------

local function messageOut(m)
    local sender = chat.Describe(m.SenderIdentity, tonumber(m.SenderUserId))
    local deleted = m.DeletedAt ~= nil
    return {
        Id = tonumber(m.Id), ConversationId = tonumber(m.ConversationId), Created = tonumber(m.Created),
        Sender = { Identity = sender.Identity, UserId = sender.UserId, Name = sender.Name, DisplayName = sender.DisplayName,
            Url = sender.Url, AvatarUrl = sender.AvatarUrl },
        Body = deleted and "" or tostring(m.Body), Deleted = deleted,
    }
end
chat.MessageOut = messageOut

function chat.Messages(cid, beforeId, limit, includeDeleted)
    limit = math.max(1, math.min(tonumber(limit) or chat.PAGE_SIZE, 200))
    local rows = db():QueryTyped(string.format([[SELECT * FROM ChatMessage WHERE ConversationId = ? AND Id < ? %s
        ORDER BY Id DESC LIMIT ?;]], includeDeleted and "" or "AND DeletedAt IS NULL"),
        tonumber(cid), tonumber(beforeId) or 9007199254740991, limit) or {}
    local out = {}
    for i = #rows, 1, -1 do out[#out + 1] = messageOut(rows[i]) end
    return out
end

local recent = {}
local function rateLimited(userId)
    local now = os.time()
    local list = recent[userId] or {}
    local kept = {}
    for _, t in ipairs(list) do if now - t < 10 then kept[#kept + 1] = t end end
    recent[userId] = kept
    if #kept >= 8 then return true end
    kept[#kept + 1] = now
    return false
end

function chat.Send(user, cid, body)
    local c = conversation(cid)
    if not c then return nil, "That chat doesn't exist." end
    if tonumber(c.Closed) == 1 then return nil, "This room is closed." end
    if not membership(cid, user) then
        if c.Kind ~= "room" then return nil, "You aren't in this chat." end
        addMember(cid, chat.Describe(nil, user.Id))
    end
    body = tostring(body or ""):gsub("\r\n", "\n"):gsub("^%s+", ""):gsub("%s+$", "")
    if body == "" then return nil, "Type a message first." end
    if #body > chat.MAX_BODY then return nil, string.format("Messages can be at most %d characters.", chat.MAX_BODY) end
    local muted = chat.MutedUntil(user.Id)
    if muted then return nil, "You're muted from chat until " .. os.date("%b %d, %Y %I:%M %p", muted) .. "." end
    if rateLimited(user.Id) then return nil, "You're sending messages too quickly." end
    if c.Kind == "direct" then
        for _, m in ipairs(chat.Members(cid)) do
            local identity = tonumber(m.UserId) and chat.Describe(nil, tonumber(m.UserId)).Identity or m.Identity
            if tonumber(m.UserId) ~= tonumber(user.Id) and not chat.IsFriend(user, identity) then
                return nil, "You can only message your friends."
            end
        end
    end

    local me = chat.Describe(nil, user.Id)
    local actionId = hash.GenerateToken()
    db():QueryTyped("INSERT INTO ChatMessage (ConversationId, SenderIdentity, SenderUserId, Body, ActionId) VALUES (?, ?, ?, ?, ?);",
        tonumber(cid), me.Identity, user.Id, body, actionId)
    local mid = chat.LastInsertId()
    db():QueryTyped("UPDATE ChatConversation SET LastMessageAt = unixepoch() WHERE Id = ?;", tonumber(cid))
    db():QueryTyped("UPDATE ChatMember SET LastReadMessageId = ? WHERE ConversationId = ? AND UserId = ?;", mid, tonumber(cid), user.Id)
    local message = messageOut(first(db():QueryTyped("SELECT * FROM ChatMessage WHERE Id = ?;", mid)))
    chat.Push(cid, { Type = "message", Message = message })
    if c.Kind ~= "room" then federate("Message", c, message, actionId) end
    chat.Purge()
    return message
end

function chat.MarkRead(user, cid, messageId)
    db():QueryTyped("UPDATE ChatMember SET LastReadMessageId = MAX(LastReadMessageId, ?) WHERE ConversationId = ? AND UserId = ?;",
        tonumber(messageId) or 0, tonumber(cid), user.Id)
end

function chat.Delete(user, messageId, moderating)
    local m = first(db():QueryTyped("SELECT * FROM ChatMessage WHERE Id = ?;", tonumber(messageId)))
    if not m or m.DeletedAt ~= nil then return nil, "That message is gone." end
    local own = tonumber(m.SenderUserId) == tonumber(user.Id)
    if not own and not (moderating and core.HasPermission(user, "chat.moderate")) then
        return nil, "You can only delete your own messages."
    end
    db():QueryTyped("UPDATE ChatMessage SET DeletedAt = unixepoch(), DeletedBy = ? WHERE Id = ?;",
        chat.Describe(nil, user.Id).Identity, tonumber(messageId))
    chat.Push(m.ConversationId, { Type = "deleted", ConversationId = tonumber(m.ConversationId), MessageId = tonumber(messageId) })
    local c = conversation(m.ConversationId)
    if own and c and c.Kind ~= "room" then federate("Deleted", c, m) end
    return m
end

-- Everything the chat bar needs on load.
function chat.State(user)
    return {
        Enabled = true,
        Warning = chat.WARNING,
        Me = chat.Describe(nil, user.Id),
        MutedUntil = chat.MutedUntil(user.Id),
        CanCreateRooms = core.HasPermission(user, "chat.rooms"),
        CanPinRooms = core.HasPermission(user, "chat.rooms"),
        Conversations = chat.List(user),
        Rooms = chat.Rooms(user),
        Friends = chat.Friends(user),
        MaxBody = chat.MAX_BODY,
    }
end

return chat
