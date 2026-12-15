return {
    Name = "bring",
    Aliases = {},
    Usage = "bring <player>",
    Description = "Bring player(s) to you",
    Capability = "Console",
    Run = function(context, args)
        if not args[1] then
            return false, "Usage: bring <player>"
        end
        local destRoot = context:GetCharacterRoot(context.Executor)
        if not destRoot then
            return false, "You have no character."
        end
        local targets = context:ResolveTargets(args[1])
        if #targets == 0 then
            return false, "No matching player."
        end
        for i, p in ipairs(targets) do
            local r = context:GetCharacterRoot(p)
            if r then
                r.CFrame = destRoot.CFrame * CFrame.new((i - 1) * 3, 2, -5)
            end
        end
        return true, "Brought " .. tostring(#targets) .. " player(s)."
    end,
}
