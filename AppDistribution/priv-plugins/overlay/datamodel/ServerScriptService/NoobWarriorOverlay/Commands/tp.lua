return {
    Name = "tp",
    Aliases = { "teleport" },
    Usage = "tp <player> <dest>",
    Description = "Teleport player(s) to another player",
    Capability = "Console",
    Run = function(context, args)
        if not args[1] or not args[2] then
            return false, "Usage: tp <player> <dest>"
        end
        local fromList = context:ResolveTargets(args[1])
        local toList = context:ResolveTargets(args[2])
        if #fromList == 0 or #toList == 0 then
            return false, "Could not resolve players."
        end
        local destRoot = context:GetCharacterRoot(toList[1])
        if not destRoot then
            return false, toList[1].Name .. " has no character."
        end
        for i, p in ipairs(fromList) do
            local r = context:GetCharacterRoot(p)
            if r then
                r.CFrame = destRoot.CFrame * CFrame.new((i - 1) * 3, 2, -4)
            end
        end
        return true, "Teleported " .. tostring(#fromList) .. " player(s) to " .. toList[1].Name .. "."
    end,
}
