return {
    Name = "ungod",
    Aliases = {},
    Usage = "ungod [player]",
    Description = "Restore normal 100 health",
    Capability = "Console",
    Run = function(context, args)
        local targets = context:ResolveTargets(args[1])
        for _, p in ipairs(targets) do
            local hum = context:GetHumanoid(p)
            if hum then
                hum.MaxHealth = 100
                hum.Health = 100
            end
        end
        return true, "Disabled god mode for " .. tostring(#targets) .. " player(s)."
    end,
}
