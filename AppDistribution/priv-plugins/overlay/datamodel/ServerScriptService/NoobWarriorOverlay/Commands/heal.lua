return {
    Name = "heal",
    Aliases = {},
    Usage = "heal [player]",
    Description = "Restore full health",
    Capability = "Console",
    Run = function(context, args)
        local targets = context:ResolveTargets(args[1])
        for _, p in ipairs(targets) do
            local hum = context:GetHumanoid(p)
            if hum then
                hum.Health = hum.MaxHealth
            end
        end
        return true, "Healed " .. tostring(#targets) .. " player(s)."
    end,
}
