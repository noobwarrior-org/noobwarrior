return {
    Name = "ff",
    Aliases = {},
    Usage = "ff [player]",
    Description = "Add ForceField",
    Capability = "Console",
    Run = function(context, args)
        local targets = context:ResolveTargets(args[1])
        for _, p in ipairs(targets) do
            if p.Character and not p.Character:FindFirstChildOfClass("ForceField") then
                Instance.new("ForceField").Parent = p.Character
            end
        end
        return true, "Added ForceField."
    end,
}
