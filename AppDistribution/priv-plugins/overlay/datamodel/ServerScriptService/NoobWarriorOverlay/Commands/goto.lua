return {
    Name = "goto",
    Aliases = { "to" },
    Usage = "goto <player>",
    Description = "Teleport yourself to a player",
    Capability = "Console",
    Run = function(context, args)
        if not args[1] then
            return false, "Usage: goto <player>"
        end
        local targets = context:ResolveTargets(args[1])
        if #targets == 0 then
            return false, "No matching player."
        end
        local myRoot = context:GetCharacterRoot(context.Executor)
        local destRoot = context:GetCharacterRoot(targets[1])
        if not myRoot or not destRoot then
            return false, "Missing character."
        end
        myRoot.CFrame = destRoot.CFrame * CFrame.new(0, 2, -5)
        return true, "Teleported to " .. targets[1].Name .. "."
    end,
}
