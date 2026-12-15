return {
    Name = "kill",
    Aliases = {},
    Usage = "kill <player>",
    Description = "Kill player(s)",
    Capability = "Console",
    Run = function(context, args)
        if not args[1] then
            return false, "Usage: kill <player>"
        end
        local targets = context:ResolveTargets(args[1])
        for _, p in ipairs(targets) do
            local hum = context:GetHumanoid(p)
            if hum then
                hum.Health = 0
            end
        end
        return true, "Killed " .. tostring(#targets) .. " player(s)."
    end,
}
