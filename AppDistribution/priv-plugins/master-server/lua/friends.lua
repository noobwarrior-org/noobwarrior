-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Master Server
-- File: friends.lua
-- Description: Friends between accounts, on this master (Friendship, by user id) or on federated
--              ones (RemoteFriendship, by name@domain). A remote request, acceptance or removal is a
--              signed action delivered to the other master's /fed/v1/friends.
-- Started by: Hattozo
-- Started on: 12/4/2026
-- ////////////////////////////////////////////////////////////////////////////////
local friends = {}

local PRESENCE_TIMEOUT = 90
local WEB_PRESENCE_TIMEOUT = 300

local function db() return _G.MASTERSERVER_DB end
local function fed() return _G.MASTERSERVER_FEDERATION end

local function userById(id)
    local m = core.GetMasterDatabase()
    if m == nil then return nil end
    return _G.MASTERSERVER_FIRST_ROW(m:QueryTyped("SELECT Id, Name, DisplayName FROM User WHERE Id = ?;", id))
end

local function localUserByName(name)
    local m = core.GetMasterDatabase()
    if m == nil or _G.MASTERSERVER_BLANK(name) then return nil end
    return _G.MASTERSERVER_FIRST_ROW(m:QueryTyped(
        "SELECT Id, Name, DisplayName FROM User WHERE Name = ? COLLATE NOCASE;", tostring(name)))
end

-- "local" and the account's row, or "remote" and the handle as name@domain.
local function resolveHandle(handle)
    handle = tostring(handle or ""):match("^%s*@?(.-)%s*$")
    if handle == "" then return nil end
    local uname, domain = fed().ParseIdentity(handle)
    if uname and domain and not fed().IsLocalDomain(domain) then
        return "remote", uname .. "@" .. domain
    end
    local row = localUserByName(uname or handle)
    if row then return "local", row end
    return nil
end

-- Where an account is playing, from the directories emulators publish here, or from what its own
-- emulator last said. Type is 0 offline, 1 online, 2 in a game.
function friends.PresenceOf(userId, identity)
    if userId and _G.TUNNEL then
        _G.TUNNEL.Sweep()
        local beat = _G.MASTERSERVER_PRESENCE[tonumber(userId)]
        local candidate
        for _, r in pairs(_G.TUNNEL_ROOMS) do
            if r.HostUserId == userId and r.Visibility ~= "private" then
                candidate = r
                if beat and beat.RoomId == r.RoomId then break end
            end
        end
        if candidate then
            return {
                Type = 2,
                Game = {
                    Name = candidate.PlaceName,
                    RoomId = candidate.RoomId,
                    MasterUrl = fed().SelfBaseUrl(),
                    RootPlaceId = candidate.PlaceId,
                }
            }
        end
    end
    local onlineId = _G.MASTERSERVER_ONLINE_USER_ID(identity)
    _G.MASTERSERVER_SWEEP_EMU_GAMES()
    for _, node in pairs(_G.EMU_GAMES) do
        for _, g in ipairs(node.Games) do
            for _, id in ipairs(g.PlayerIds or {}) do
                if id == onlineId then
                    return {
                        Type = 2,
                        Game = {
                            Name         = g.Name,
                            EmulatorName = node.Name,
                            EmulatorIp   = node.Ip,
                            EmulatorPort = node.Port,
                            PeerDomain   = "",
                            UniverseId   = g.UniverseId,
                            RootPlaceId  = g.RootPlaceId,
                        },
                    }
                end
            end
        end
    end
    local beat = userId and _G.MASTERSERVER_PRESENCE[tonumber(userId)]
    if beat and os.time() - beat.Seen <= PRESENCE_TIMEOUT then
        if beat.Game and beat.Game ~= "" then return { Type = 2, Game = { Name = beat.Game } } end
        return { Type = 1 }
    end
    -- Using the website counts too, not only the app's heartbeat.
    local m = userId and core.GetMasterDatabase()
    local seen = m and m:QueryTyped("SELECT MAX(LastUsedTimestamp) AS T FROM LoginSession WHERE UserId = ?;", tonumber(userId))
    local last = type(seen) == "table" and seen[1] and tonumber(seen[1].T)
    if last and os.time() - last <= WEB_PRESENCE_TIMEOUT then
        return { Type = 1 }
    end
    return { Type = 0 }
end

local function describeLocal(id)
    local u = userById(id)
    if u == nil then return nil end
    local identity = _G.MASTERSERVER_FULL_IDENTITY(u.Name)
    return {
        Id           = tonumber(u.Id) or 0,
        Name         = tostring(u.Name),
        DisplayName  = tostring(u.DisplayName or u.Name),
        Identity     = identity,
        Handle       = tostring(u.Name),
        OnlineUserId = _G.MASTERSERVER_ONLINE_USER_ID(identity),
        Presence     = friends.PresenceOf(u.Id, identity),
    }
end

local function describeRemote(row, remoteNow)
    local identity = tostring(row.Identity)
    local uname = fed().ParseIdentity(identity) or identity
    -- Their heartbeats go to their home master. A game listed here still says more, since we can join it.
    local presence = friends.PresenceOf(nil, identity)
    if presence.Type == 0 and type(remoteNow) == "table" and tonumber(remoteNow.Type) then
        presence = remoteNow
    end
    return {
        Name         = uname,
        DisplayName  = (not _G.MASTERSERVER_BLANK(row.DisplayName)) and tostring(row.DisplayName) or uname,
        Identity     = identity,
        Handle       = identity,
        OnlineUserId = _G.MASTERSERVER_ONLINE_USER_ID(identity),
        Remote       = true,
        Presence     = presence,
    }
end

local function collect(localSql, state, userId)
    local out = {}
    for _, row in ipairs(db():QueryTyped(localSql, userId) or {}) do
        local person = describeLocal(row.Other)
        if person then out[#out + 1] = person end
    end
    local remoteRows = db():QueryTyped(
        "SELECT Identity, DisplayName FROM RemoteFriendship WHERE UserId = ? AND State = ?;", userId, state) or {}
    local remoteNow = {}
    if state == "friends" and #remoteRows > 0 then
        local identities = {}
        for i, row in ipairs(remoteRows) do identities[i] = tostring(row.Identity) end
        remoteNow = fed().RemotePresence(userId, identities)
    end
    for _, row in ipairs(remoteRows) do
        out[#out + 1] = describeRemote(row, remoteNow[tostring(row.Identity):lower()])
    end
    table.sort(out, function(a, b) return a.Handle:lower() < b.Handle:lower() end)
    return out
end

function friends.List(userId)
    return collect(
        "SELECT FriendId AS Other FROM Friendship WHERE UserId = ?1 AND Accepted = 1 UNION " ..
        "SELECT UserId AS Other FROM Friendship WHERE FriendId = ?1 AND Accepted = 1;", "friends", userId)
end

function friends.Incoming(userId)
    return collect("SELECT UserId AS Other FROM Friendship WHERE FriendId = ? AND Accepted = 0;", "incoming", userId)
end

function friends.Outgoing(userId)
    return collect("SELECT FriendId AS Other FROM Friendship WHERE UserId = ? AND Accepted = 0;", "outgoing", userId)
end

local function remoteState(userId, identity)
    local row = _G.MASTERSERVER_FIRST_ROW(db():QueryTyped(
        "SELECT State FROM RemoteFriendship WHERE UserId = ? AND Identity = ? COLLATE NOCASE;", userId, identity))
    return row and tostring(row.State) or "none"
end

local function setRemoteState(userId, identity, state, displayName)
    db():QueryTyped(
        "INSERT INTO RemoteFriendship (UserId, Identity, State, DisplayName) VALUES (?, ?, ?, ?) " ..
        "ON CONFLICT (UserId, Identity) DO UPDATE SET State = excluded.State, " ..
        "DisplayName = COALESCE(excluded.DisplayName, RemoteFriendship.DisplayName);",
        userId, identity, state, displayName)
end

local function dropRemote(userId, identity)
    db():QueryTyped("DELETE FROM RemoteFriendship WHERE UserId = ? AND Identity = ? COLLATE NOCASE;", userId, identity)
end

-- "friends", "incoming" (they asked us), "outgoing" (we asked them) or "none". other is a handle.
function friends.Status(userId, other)
    local kind, target = resolveHandle(other)
    if kind == "remote" then return remoteState(userId, target) end
    if kind ~= "local" then return "none" end
    local row = _G.MASTERSERVER_FIRST_ROW(db():QueryTyped(
        "SELECT UserId, Accepted FROM Friendship WHERE (UserId = ?1 AND FriendId = ?2) OR (UserId = ?2 AND FriendId = ?1);",
        userId, target.Id))
    if row == nil then return "none" end
    if tonumber(row.Accepted) == 1 then return "friends" end
    return tonumber(row.UserId) == tonumber(userId) and "outgoing" or "incoming"
end

-- Sends a request, or accepts theirs if they already sent one.
function friends.Request(userId, handle)
    local kind, target = resolveHandle(handle)
    if kind == nil then return false, "There's no account called " .. tostring(handle) .. "." end
    if kind == "remote" then
        local state = remoteState(userId, target)
        if state == "friends" or state == "outgoing" then return true end
        local profile = fed().ResolveUser(target)
        if not profile then return false, "Couldn't find " .. target .. " on their server." end
        local identity = tostring(profile.Identity or target)
        local theirs, err = fed().SendFriendAction(userId, identity, state == "incoming" and "accept" or "request")
        if not theirs then return false, "Couldn't reach " .. identity .. "'s server: " .. tostring(err) end
        setRemoteState(userId, identity, theirs == "friends" and "friends" or "outgoing", profile.DisplayName)
        return true
    end
    local targetId = tonumber(target.Id)
    if targetId == tonumber(userId) then return false, "You can't add yourself as a friend." end
    local sender = userById(userId)
    if sender and fed().UserBlocked(targetId, _G.MASTERSERVER_FULL_IDENTITY(sender.Name)) then
        return false, "That user isn't accepting friend requests from you."
    end
    local status = friends.Status(userId, target.Name)
    if status == "friends" or status == "outgoing" then return true end
    if status == "incoming" then
        db():QueryTyped("UPDATE Friendship SET Accepted = 1 WHERE UserId = ? AND FriendId = ?;", targetId, userId)
        return true
    end
    db():QueryTyped("INSERT INTO Friendship (UserId, FriendId) VALUES (?, ?);", userId, targetId)
    return true
end

function friends.Accept(userId, handle)
    if friends.Status(userId, handle) ~= "incoming" then
        return false, "There's no friend request from " .. tostring(handle) .. "."
    end
    return friends.Request(userId, handle)
end

-- Unfriends, declines a request or cancels one we sent.
function friends.Remove(userId, handle)
    local kind, target = resolveHandle(handle)
    if kind == nil then return false, "There's no account called " .. tostring(handle) .. "." end
    if kind == "remote" then
        if remoteState(userId, target) ~= "none" then
            dropRemote(userId, target)
            fed().SendFriendAction(userId, target, "remove") -- best effort
        end
        return true
    end
    db():QueryTyped(
        "DELETE FROM Friendship WHERE (UserId = ?1 AND FriendId = ?2) OR (UserId = ?2 AND FriendId = ?1);",
        userId, target.Id)
    return true
end

-- A verified action from another master's account (from) about one of ours (toUsername). Returns what
-- the friendship is now from the sender's side, so they never have to wait on a call back to them.
function friends.ApplyRemote(from, toUsername, kind, displayName)
    local recipient = localUserByName(toUsername)
    if recipient == nil then return nil, "no such user on this server" end
    local state = remoteState(recipient.Id, from)
    if kind == "remove" then
        dropRemote(recipient.Id, from)
        return "none"
    end
    if kind == "request" then
        if state == "friends" then return "friends" end
        -- Both asked, so it's a friendship.
        if state == "outgoing" then
            setRemoteState(recipient.Id, from, "friends", displayName)
            return "friends"
        end
        setRemoteState(recipient.Id, from, "incoming", displayName)
        return "outgoing"
    end
    if kind == "accept" then
        if state == "outgoing" or state == "friends" then
            setRemoteState(recipient.Id, from, "friends", displayName)
            return "friends"
        end
        return nil, "there was no request to accept"
    end
    return nil, "unknown friend action"
end

return friends
