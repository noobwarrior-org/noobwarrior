return {
    Name = "speed",
    Aliases = { "ws" },
    Usage = "speed [player] <num>",
    Description = "Set WalkSpeed",
    Capability = "Console",
    Run = function(context, args)
        local targetArg, numArg = args[1], args[2]
        if not numArg then
            targetArg, numArg = "me", args[1]
        end
        local speed = tonumber(numArg)
        if not speed then
            return false, "Usage: speed [player] <number>"
        end
        local targets = context:ResolveTargets(targetArg)
        for _, p in ipairs(targets) do
            local hum = context:GetHumanoid(p)
            if hum then
                hum.WalkSpeed = speed
            end
        end
        return true, "Set WalkSpeed to " .. tostring(speed) .. " for " .. tostring(#targets) .. " player(s)."
    end,
}
