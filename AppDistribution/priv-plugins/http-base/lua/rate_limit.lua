-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: HTTP Server Base
-- File: rate_limit.lua
-- Description: Bounded fixed-window rate limiter shared by account pages and public APIs
-- Started by: Hattozo
-- Started on: 12/31/2026
-- ////////////////////////////////////////////////////////////////////////////////
local limiter = {}

local MAX_BUCKETS = 8192
local SWEEP_INTERVAL_SECS = 5

local buckets = {}
local bucketCount = 0
local nextSweepAt = 0

function limiter.Sweep()
    local now = os.time()
    if now < nextSweepAt then
        return
    end
    nextSweepAt = now + SWEEP_INTERVAL_SECS
    for key, entry in pairs(buckets) do
        if now >= entry.expires then
            buckets[key] = nil
            bucketCount = bucketCount - 1
        end
    end
end

function limiter.Check(kind, client, limit, windowSecs)
    limiter.Sweep()
    local now = os.time()
    local key = tostring(kind) .. "|" .. tostring(client or "")
    local entry = buckets[key]

    if entry == nil or now >= entry.expires then
        if entry == nil then
            if bucketCount >= MAX_BUCKETS then
                return false, SWEEP_INTERVAL_SECS
            end
            bucketCount = bucketCount + 1
        end
        entry = {
            count = 0,
            expires = now + windowSecs,
        }
        buckets[key] = entry
    end

    if entry.count >= limit then
        return false, math.max(1, entry.expires - now)
    end

    entry.count = entry.count + 1
    return true, 0
end

return limiter
