return {
    Name = "respawn",
    Aliases = { "re" },
    Usage = "respawn [player]",
    Description = "Respawn player(s)",
    Capability = "Console",
    Run = function(context, args)
        local targets = context:ResolveTargets(args[1])
        if #targets == 0 then
            return false, "No matching player."
        end
        for _, p in ipairs(targets) do
            p:LoadCharacter()
        end
        return true, "Respawned " .. tostring(#targets) .. " player(s)."
    end,
}
