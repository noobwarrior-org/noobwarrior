return {
    Name = "gravity",
    Aliases = {},
    Usage = "gravity <num>",
    Description = "Set workspace.Gravity (default 196.2)",
    Capability = "Console",
    Run = function(context, args)
        local g = tonumber(args[1])
        if not g then
            return false, "Usage: gravity <number>"
        end
        workspace.Gravity = g
        return true, "Set Gravity to " .. tostring(g) .. "."
    end,
}
