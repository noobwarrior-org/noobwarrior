return {
    Name = "jumppower",
    Aliases = { "jp" },
    Usage = "jumppower [player] <num>",
    Description = "Set JumpPower",
    Capability = "Console",
    Run = function(context, args)
        local targetArg, numArg = args[1], args[2]
        if not numArg then
            targetArg, numArg = "me", args[1]
        end
        local jp = tonumber(numArg)
        if not jp then
            return false, "Usage: jumppower [player] <number>"
        end
        local targets = context:ResolveTargets(targetArg)
        for _, p in ipairs(targets) do
            local hum = context:GetHumanoid(p)
            if hum then
                pcall(function() hum.UseJumpPower = true end)
                hum.JumpPower = jp
            end
        end
        return true, "Set JumpPower to " .. tostring(jp) .. "."
    end,
}
