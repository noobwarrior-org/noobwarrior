return {
    Name = "clean",
    Aliases = {},
    Usage = "clean [all]",
    Description = "Remove spawned props (yours, or all)",
    Capability = "Spawn",
    Run = function(context, args)
        local cleanAll = args[1] and string.lower(args[1]) == "all"
        local removed = context:CleanupSpawned(cleanAll)
        return true, "Cleaned up " .. tostring(removed) .. " spawned object(s)."
    end,
}
