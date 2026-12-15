return {
    Name = "unff",
    Aliases = {},
    Usage = "unff [player]",
    Description = "Remove ForceField",
    Capability = "Console",
    Run = function(context, args)
        local targets = context:ResolveTargets(args[1])
        for _, p in ipairs(targets) do
            if p.Character then
                for _, c in ipairs(p.Character:GetChildren()) do
                    if c:IsA("ForceField") then
                        c:Destroy()
                    end
                end
            end
        end
        return true, "Removed ForceField."
    end,
}
