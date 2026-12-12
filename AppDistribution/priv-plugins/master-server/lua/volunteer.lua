-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Master Server
-- File: volunteer.lua
-- Description: Volunteer workshop hosting pool and job leases
-- Started by: Hattozo
-- Started on: 12/9/2026
-- ////////////////////////////////////////////////////////////////////////////////
local volunteer = {}

local function db() return _G.MASTERSERVER_DB end

local function firstRow(result)
    return type(result) == "table" and result[1] or nil
end

local function configNumber(key, fallback)
    local value = tonumber(reg.GetKeyValue(key))
    return value == nil and fallback or value
end

local function enabled()
    return reg.GetKeyValue("master.volunteer.enabled") ~= false
end

local function fullIdentity(user)
    return _G.MASTERSERVER_FULL_IDENTITY(user.Name)
end

_G.VOLUNTEER_POOL = _G.VOLUNTEER_POOL or {}
_G.VOLUNTEER_JOBS = _G.VOLUNTEER_JOBS or {}

local function countTable(tbl)
    local n = 0
    if type(tbl) == "table" then
        for _ in pairs(tbl) do n = n + 1 end
    end
    return n
end

local function releaseSlot(host, jobId)
    if host and host.Reserved and host.Reserved[jobId] then
        host.Reserved[jobId] = nil
        local maxSlots = tonumber(host.MaxSlots) or 0
        host.FreeSlots = math.min(maxSlots, (tonumber(host.FreeSlots) or 0) + 1)
    end
end

local function probeHost(identity)
    local host = _G.VOLUNTEER_POOL[identity]
    if host == nil or host.Probing then return end
    local now = os.time()
    if now - (tonumber(host.LastProbe) or 0) < 60 then return end
    local hostPart = tostring(host.Ip or "")
    if hostPart:find(":", 1, true) and hostPart:sub(1, 1) ~= "[" then
        hostPart = "[" .. hostPart .. "]"
    end
    local probeBase = string.format("http://%s:%d", hostPart, host.Port)
    if not _G.MASTERSERVER_FEDERATION.IsUrlAllowed(probeBase, nil) then
        host.Reachable = false
        host.LastProbe = now
        return
    end
    host.Probing = true
    host.LastProbe = now
    local client = NetClient.new()
    client:SetTimeout(4)
    client:SetConnectTimeout(2)
    client:GetAsync(probeBase .. "/emu/v1/auth-info", function(res)
        local latest = _G.VOLUNTEER_POOL[identity]
        if latest == nil then return end
        latest.Probing = false
        latest.Reachable = false
        if res and res.Ok and (not res.Status or res.Status < 400) then
            local ok, info = pcall(json.parse, res.Body)
            if ok and type(info) == "table" then
                latest.Reachable = true
                latest.InstanceId = tostring(info.instanceId or "")
                local probedHttps = tonumber(info.httpsPort)
                if probedHttps and probedHttps > 0 and probedHttps <= 65535 then
                    latest.HttpsPort = probedHttps
                end
            end
        end
    end)
end

local function hostEligible(host, job)
    if host == nil or host.Reachable == false then return false end
    if job.RequireVerified and not host.Verified then return false end
    if (tonumber(host.FreeSlots) or 0) <= 0 then return false end
    if (tonumber(host.MaxDbSizeMb) or 0) * 1024 * 1024 < (tonumber(job.SizeBytes) or 0) then return false end
    if job.EngineDate and not host.SupportsEngineDate then return false end
    if type(host.SupportedEras) == "table" and next(host.SupportedEras) == nil then return false end
    local placeId = tonumber(job.PlaceId)
    if placeId and host.RunningPlaceIds and host.RunningPlaceIds[placeId] then return false end
    for _, other in pairs(_G.VOLUNTEER_JOBS) do
        if other ~= job and other.HostIdentity == host.Identity and tonumber(other.PlaceId) == placeId
            and other.State ~= "stopped" and other.State ~= "failed" then
            return false
        end
    end
    return true
end

local function pickHost(job, preferredRegion, preferVerified)
    local best, bestScore
    for identity, host in pairs(_G.VOLUNTEER_POOL) do
        if not (job.FailedHosts and job.FailedHosts[identity]) and hostEligible(host, job) then
            local score = (tonumber(host.FreeSlots) or 0)
            if preferredRegion and preferredRegion ~= "" and host.Region == preferredRegion then score = score + 1000 end
            if preferVerified and host.Verified then score = score + 500 end
            if host.CachedHashes and host.CachedHashes[tostring(job.Hash or "")] then score = score + 700 end
            if not bestScore or score > bestScore then
                best, bestScore = host, score
            end
        end
    end
    return best
end

function volunteer.AssignNext(job, failedIdentity)
    if failedIdentity then
        job.FailedHosts = job.FailedHosts or {}
        job.FailedHosts[failedIdentity] = true
        releaseSlot(_G.VOLUNTEER_POOL[failedIdentity], job.JobId)
    end
    local host = pickHost(job, job.PreferredRegion, job.PreferVerified)
    if host == nil then
        job.State = "failed"
        job.Error = "no_volunteers_available"
        job.FinishedAt = os.time()
        return nil
    end
    job.HostIdentity = host.Identity
    job.State = "pending"
    job.Error = nil
    job.AssignedAt = os.time()
    job.ExpiresAt = os.time() + configNumber("master.volunteer.job_ttl_secs", 45)
    host.Reserved = host.Reserved or {}
    if not host.Reserved[job.JobId] then
        host.Reserved[job.JobId] = true
        host.FreeSlots = math.max(0, (tonumber(host.FreeSlots) or 0) - 1)
    end
    return host
end

function volunteer.Tick()
    local now = os.time()
    local stale = configNumber("master.volunteer.stale_secs", 20)
    for identity, host in pairs(_G.VOLUNTEER_POOL) do
        if now - (tonumber(host.LastSeen) or 0) > stale then
            _G.VOLUNTEER_POOL[identity] = nil
        elseif host.Reachable == false or host.Reachable == nil then
            probeHost(identity)
        end
    end

    local retries = configNumber("master.volunteer.max_retries", 2)
    for jobId, job in pairs(_G.VOLUNTEER_JOBS) do
        if (job.State == "pending" or job.State == "assigned") and now > (tonumber(job.ExpiresAt) or 0) then
            job.Attempts = (tonumber(job.Attempts) or 0) + 1
            if job.Attempts > retries then
                releaseSlot(_G.VOLUNTEER_POOL[job.HostIdentity], jobId)
                job.State = "failed"
                job.Error = "timed out waiting for a volunteer"
                job.FinishedAt = now
            else
                volunteer.AssignNext(job, job.HostIdentity)
            end
        elseif (job.State == "assigned" or job.State == "ready" or job.State == "starting" or job.State == "downloading")
            and _G.VOLUNTEER_POOL[job.HostIdentity] == nil then
            job.State = "failed"
            job.Error = "the volunteer host stopped responding"
            job.FinishedAt = now
        end
        if (job.State == "stopped" or job.State == "failed")
            and now - (tonumber(job.FinishedAt) or now) > 300 then
            _G.VOLUNTEER_JOBS[jobId] = nil
        end
    end
end

function volunteer.Register(user, body, remoteIp)
    if not enabled() then return nil, "volunteer hosting is turned off on this master" end
    local identity = fullIdentity(user)
    local port = tonumber(body.Port)
    if not port or port <= 0 or port > 65535 then return nil, "missing or invalid Port" end

    local publicHost = tostring(body.PublicHost or "")
    if publicHost ~= "" then
        local bare = publicHost:gsub("^%[", ""):gsub("%]$", "")
        local validHost = #publicHost <= 253 and (
            publicHost:match("^%[[%x:]+%]$") or
            bare:match("^[%w%.%-]+$")
        )
        if not validHost then
            publicHost = ""
        end
    end
    local ip = publicHost ~= "" and publicHost or remoteIp
    local httpsPort = tonumber(body.HttpsPort)
    if not httpsPort or httpsPort <= 0 or httpsPort > 65535 then
        httpsPort = nil
    end

    local supported = {}
    if type(body.SupportedEras) == "table" then
        for _, era in ipairs(body.SupportedEras) do
            local n = tonumber(era)
            if n then supported[n] = true end
        end
    end

    local cachedHashes, runningPlaceIds = {}, {}
    for i, h in ipairs(type(body.CachedHashes) == "table" and body.CachedHashes or {}) do
        h = tostring(h):lower()
        if i <= 64 and #h == 64 and h:match("^%x+$") then cachedHashes[h] = true end
    end
    for i, id in ipairs(type(body.RunningPlaceIds) == "table" and body.RunningPlaceIds or {}) do
        if i <= 256 and tonumber(id) then runningPlaceIds[tonumber(id)] = true end
    end

    local verified = false
    pcall(function()
        verified = core.HasPermission(user, "volunteer.verified") == true
    end)

    local existing = _G.VOLUNTEER_POOL[identity]
    local reserved = existing and existing.Reserved or {}
    local pendingReserved = 0
    for rJobId in pairs(reserved) do
        local rJob = _G.VOLUNTEER_JOBS[rJobId]
        if rJob == nil or rJob.State == "stopped" or rJob.State == "failed" then
            reserved[rJobId] = nil
        elseif rJob.State == "pending" or rJob.State == "assigned" then
            pendingReserved = pendingReserved + 1
        end
    end
    local maxSlots = math.max(0, tonumber(body.MaxSlots) or 2)
    local reportedFree = math.max(0, math.min(maxSlots, tonumber(body.FreeSlots) or maxSlots))
    local freeSlots = math.max(0, reportedFree - pendingReserved)
    local host = {
        Identity = identity,
        UserId = tonumber(user.Id) or 0,
        Ip = ip,
        Port = port,
        HttpsPort = httpsPort or (existing and existing.HttpsPort) or nil,
        MaxSlots = maxSlots,
        FreeSlots = freeSlots,
        SupportedEras = supported,
        SupportsEngineDate = body.SupportsEngineDate == true,
        MaxDbSizeMb = math.max(0, tonumber(body.MaxDbSizeMb) or 512),
        Region = tostring(body.Region or ""),
        Verified = verified,
        LastSeen = os.time(),
        Reachable = existing and existing.Reachable or nil,
        LastProbe = existing and existing.LastProbe or 0,
        Reserved = reserved,
        CachedHashes = cachedHashes,
        RunningPlaceIds = runningPlaceIds,
    }
    _G.VOLUNTEER_POOL[identity] = host
    probeHost(identity)
    return host
end

function volunteer.Poll(user)
    volunteer.Tick()
    local identity = fullIdentity(user)
    local host = _G.VOLUNTEER_POOL[identity]
    if host == nil then
        return nil, "this host is not registered; register first"
    end
    host.LastSeen = os.time()
    for _, job in pairs(_G.VOLUNTEER_JOBS) do
        if job.HostIdentity == identity and job.State == "pending" then
            job.State = "assigned"
            job.ExpiresAt = os.time() + configNumber("master.volunteer.job_ttl_secs", 45)
            return job
        end
    end
    return nil
end

function volunteer.PublicJob(job)
    if job == nil then return nil end
    return {
        JobId = job.JobId,
        SubmissionId = job.SubmissionId,
        OriginDomain = job.OriginDomain,
        Hash = job.Hash,
        SizeBytes = job.SizeBytes,
        EngineDate = job.EngineDate,
        PlaceId = job.PlaceId,
        MaxPlayers = job.MaxPlayers,
        DownloadUrl = job.DownloadUrl,
        ManifestSignature = job.ManifestSignature,
        ManifestCanonical = job.ManifestCanonical,
        MasterPublicKey = job.MasterPublicKey,
        Verified = job.Verified == true,
        UploaderIdentity = job.UploaderIdentity,
        Dependencies = job.Dependencies,
        Name = job.Name,
        Version = job.Version,
    }
end

function volunteer.Update(user, body)
    volunteer.Tick()
    local identity = fullIdentity(user)
    local jobId = tostring(body.JobId or "")
    local job = _G.VOLUNTEER_JOBS[jobId]
    if job == nil then return nil, "unknown job" end
    if job.HostIdentity ~= identity then return nil, "that job is not assigned to this host" end

    if job.State == "failed" or job.State == "stopped" then
        return nil, "job is already finished"
    end

    local state = tostring(body.State or ""):lower()
    local host = _G.VOLUNTEER_POOL[identity]
    if state == "downloading" or state == "starting" then
        job.State = state
        job.ExpiresAt = os.time() + 120
    elseif state == "ready" then
        local gamePort = tonumber(body.GamePort)
        if not gamePort or gamePort <= 0 or gamePort > 65535 then
            return nil, "missing or invalid GamePort"
        end
        job.State = "ready"
        job.GamePort = gamePort
        job.EngineVersion = type(body.EngineVersion) == "string" and body.EngineVersion or nil
        job.Players = tonumber(body.Players) or 0
        job.ExpiresAt = os.time() + 3600
    elseif state == "failed" then
        job.Attempts = (tonumber(job.Attempts) or 0) + 1
        job.Error = tostring(body.Error or "the volunteer could not start the game")
        if job.Attempts > configNumber("master.volunteer.max_retries", 2) then
            job.State = "failed"
            job.FinishedAt = os.time()
            releaseSlot(host, jobId)
        else
            volunteer.AssignNext(job, identity)
        end
    elseif state == "stopped" then
        job.State = "stopped"
        job.FinishedAt = os.time()
        releaseSlot(host, jobId)
    else
        return nil, "unknown state"
    end
    return true
end

local function localManifest(submissionId)
    local row = firstRow(db():QueryTyped(
        "SELECT Id, Name, Description, Type, Filename, SizeBytes, Hash, UploaderId, " ..
        "Version, EngineDate, PlaceId, MaxPlayers, DependenciesJson, ManifestSignature, UpdatedTimestamp " ..
        "FROM WorkshopSubmission WHERE Id = ? AND ServerOnly = 0;", submissionId))
    if row == nil then return nil, "submission not found" end

    local version = tonumber(row.Version) or 1
    local engineDate = tonumber(row.EngineDate)
    local placeId = tonumber(row.PlaceId)
    local signature = tostring(row.ManifestSignature or "")
    if signature == "" then
        signature = _G.MASTERSERVER_SIGN_WORKSHOP(row.Id, version, row.Hash, row.SizeBytes, engineDate, placeId)
        db():QueryTyped("UPDATE WorkshopSubmission SET ManifestSignature = ? WHERE Id = ?;", signature, row.Id)
    end
    local dependencies = nil
    if not _G.MASTERSERVER_BLANK(row.DependenciesJson) then
        local ok, parsed = pcall(json.parse, row.DependenciesJson)
        if ok and type(parsed) == "table" then dependencies = parsed end
    end
    return {
        Id = tonumber(row.Id) or 0,
        Domain = _G.MASTERSERVER_DOMAIN(),
        OriginDomain = _G.MASTERSERVER_DOMAIN(),
        Name = tostring(row.Name or "Untitled"),
        Description = tostring(row.Description or ""),
        Type = tostring(row.Type or "database"),
        Filename = tostring(row.Filename or ""),
        Version = version,
        Hash = tostring(row.Hash or ""),
        SizeBytes = tonumber(row.SizeBytes) or 0,
        EngineDate = engineDate,
        PlaceId = placeId,
        MaxPlayers = tonumber(row.MaxPlayers) or 16,
        Dependencies = dependencies,
        UploaderId = tonumber(row.UploaderId) or 0,
        UploaderIdentity = _G.MASTERSERVER_FULL_IDENTITY(_G.MASTERSERVER_RESOLVE_UPLOADER_NAME(row.UploaderId)),
        ManifestSignature = signature,
        UpdatedTimestamp = tonumber(row.UpdatedTimestamp) or 0,
    }
end

function volunteer.ResolveManifest(originDomain, submissionId)
    originDomain = tostring(originDomain or "")
    if originDomain == "" or _G.MASTERSERVER_FEDERATION.IsLocalDomain(originDomain) then
        return localManifest(submissionId)
    end
    local manifest = _G.MASTERSERVER_FEDERATION.FetchPeerWorkshopManifest(originDomain, submissionId)
    if manifest == nil then return nil, "that master did not return a manifest" end
    if tostring(manifest.Domain or ""):lower() ~= originDomain:lower() then
        return nil, "the manifest names a different origin"
    end
    local ok, err = _G.MASTERSERVER_FEDERATION.VerifyWorkshopManifest(manifest)
    if not ok then return nil, err end
    return manifest
end

-- The browser proxy accepts the announced HTTP port, not the native HTTPS port.
local function browserPort(host)
    if not core.HasWasmClient() then return nil end
    for _, node in pairs(_G.EMU_SERVERS or {}) do
        if node.Ip == host.Ip and tonumber(node.Port) == tonumber(host.Port) then
            return node.Port
        end
    end
end

function volunteer.RequestPlay(user, body)
    volunteer.Tick()
    if not enabled() then return nil, "volunteer hosting is turned off on this master" end
    if user == nil and reg.GetKeyValue("master.auth.require_for_joining") ~= false then
        return nil, "you must be signed in to play on a volunteer server", 401
    end
    if user == nil and body.PrivateServer == true then
        return nil, "sign in to request a private volunteer server", 401
    end
    local submissionId = tonumber(body.SubmissionId)
    if not submissionId then return nil, "missing SubmissionId" end

    local originDomain = _G.MASTERSERVER_BLANK(body.OriginDomain)
        and _G.MASTERSERVER_DOMAIN() or tostring(body.OriginDomain)
    local manifest, err = volunteer.ResolveManifest(originDomain, submissionId)
    if manifest == nil then return nil, err or "submission not found" end
    if _G.MASTERSERVER_FEDERATION.IsLocalDomain(originDomain) then
        local verified, verifyErr = _G.MASTERSERVER_FEDERATION.VerifyWorkshopManifest(manifest)
        if not verified then return nil, "manifest verification failed: " .. tostring(verifyErr) end
    end

    local base
    if _G.MASTERSERVER_FEDERATION.IsLocalDomain(originDomain) then
        base = _G.MASTERSERVER_FEDERATION.SelfBaseUrl()
    else
        base = _G.MASTERSERVER_FEDERATION.ResolveBaseUrl(originDomain)
    end
    if _G.MASTERSERVER_BLANK(base) then return nil, "origin master is not reachable" end
    local downloadUrl = base .. "/v1/workshop/download?id=" .. tostring(manifest.Id)
    local masterPublicKey = _G.MASTERSERVER_FEDERATION.IsLocalDomain(originDomain)
        and _G.MASTERSERVER_PUBKEY
        or _G.MASTERSERVER_FEDERATION.PeerPublicKey(originDomain)

    local manifestHash = tostring(manifest.Hash or ""):lower()
    if body.ExpectedHash ~= nil and body.ExpectedHash ~= manifestHash then
        return nil, "The game has changed. Reopen it from the Workshop.", 409
    end
    local maxPlayers = tonumber(manifest.MaxPlayers) or 16
    local requireVerified = body.RequireVerified == true
    local now = os.time()

    local verifiedGame = false
    local verifiedHashes = reg.GetKeyValue("master.volunteer.verified_hashes")
    if type(verifiedHashes) == "table" then
        for _, h in ipairs(verifiedHashes) do
            if tostring(h):lower() == manifestHash then
                verifiedGame = true
                break
            end
        end
    end

    if body.PrivateServer ~= true then
        local best, bestScore
        for _, job in pairs(_G.VOLUNTEER_JOBS) do
            local host = _G.VOLUNTEER_POOL[job.HostIdentity]
            if job.State == "ready" and job.Hash == manifestHash and job.PlaceId == tonumber(manifest.PlaceId)
                and (tonumber(job.Players) or 0) < (tonumber(job.MaxPlayers) or maxPlayers)
                and (tonumber(job.EngineDate) or 0) == (tonumber(manifest.EngineDate) or 0)
                and host ~= nil and host.Reachable ~= false and (not requireVerified or host.Verified)
                and (tonumber(job.ExpiresAt) or 0) > now then
                local score = -(tonumber(job.Players) or 0)
                if body.PreferredRegion and body.PreferredRegion ~= "" and host.Region == body.PreferredRegion then
                    score = score + 1000
                end
                if host.Verified then score = score + 500 end
                if not bestScore or score > bestScore then best, bestScore = job, score end
            end
        end
        if best then
            local host = _G.VOLUNTEER_POOL[best.HostIdentity]
            return {
                Status = "ready", JobId = best.JobId, EmulatorIp = host.Ip,
                EmulatorPort = host.HttpsPort or host.Port, WebPort = browserPort(host),
                EngineVersion = best.EngineVersion, GamePort = best.GamePort, PlaceId = best.PlaceId, HostIdentity = best.HostIdentity,
                HostVerified = host.Verified == true, Hash = best.Hash,
                Players = best.Players or 0, MaxPlayers = best.MaxPlayers or maxPlayers,
            }
        end
    end

    local job = {
        JobId = hash.GenerateToken(),
        SubmissionId = manifest.Id,
        OriginDomain = originDomain,
        Name = manifest.Name,
        Version = manifest.Version,
        Hash = manifestHash,
        SizeBytes = tonumber(manifest.SizeBytes) or 0,
        EngineDate = tonumber(manifest.EngineDate),
        PlaceId = tonumber(manifest.PlaceId),
        MaxPlayers = maxPlayers,
        DownloadUrl = downloadUrl,
        ManifestSignature = manifest.ManifestSignature,
        ManifestCanonical = _G.MASTERSERVER_WORKSHOP_MANIFEST_CANONICAL(
            manifest.Id, manifest.Version, manifest.Hash, manifest.SizeBytes, manifest.EngineDate, manifest.PlaceId),
        MasterPublicKey = masterPublicKey,
        UploaderIdentity = manifest.UploaderIdentity,
        Dependencies = manifest.Dependencies,
        Verified = verifiedGame,
        PreferredRegion = tostring(body.PreferredRegion or ""),
        PreferVerified = body.PreferVerified == true,
        RequireVerified = requireVerified,
        Attempts = 0,
        FailedHosts = {},
        State = "pending",
        CreatedAt = now,
    }
    if job.PlaceId == nil or job.PlaceId <= 0 then
        return nil, "this workshop item does not name a place to start"
    end

    if volunteer.AssignNext(job, nil) == nil then
        return nil, "no_volunteers_available"
    end
    _G.VOLUNTEER_JOBS[job.JobId] = job
    local host = _G.VOLUNTEER_POOL[job.HostIdentity]
    return {
        Status = "starting", JobId = job.JobId, HostIdentity = job.HostIdentity,
        HostVerified = host and host.Verified == true or false,
    }
end

function volunteer.Status(jobId)
    volunteer.Tick()
    local job = _G.VOLUNTEER_JOBS[tostring(jobId or "")]
    if job == nil then return nil, "unknown job" end
    local response = {
        Status = job.State,
        JobId = job.JobId,
        PlaceId = job.PlaceId,
        Hash = job.Hash,
        Players = job.Players or 0,
        MaxPlayers = job.MaxPlayers,
        Error = job.Error,
    }
    local host = _G.VOLUNTEER_POOL[job.HostIdentity]
    if host ~= nil then
        response.EmulatorIp = host.Ip
        response.EmulatorPort = host.HttpsPort or host.Port
        if job.State == "ready" then response.WebPort = browserPort(host) end
        response.HostIdentity = job.HostIdentity
        response.HostVerified = host.Verified == true
    end
    response.EngineVersion = job.EngineVersion
    response.GamePort = job.GamePort
    return response
end

return volunteer
