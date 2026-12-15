return {
    Name = "god",
    Aliases = {},
    Usage = "god [player]",
    Description = "Grant infinite health",
    Capability = "Console",
    Run = function(context, args)
        local targets = context:ResolveTargets(args[1])
        for _, p in ipairs(targets) do
            local hum = context:GetHumanoid(p)
            if hum then
                hum.MaxHealth = math.huge
                hum.Health = math.huge
            end
        end
        return true, "Enabled god mode for " .. tostring(#targets) .. " player(s)."
    end,
}
