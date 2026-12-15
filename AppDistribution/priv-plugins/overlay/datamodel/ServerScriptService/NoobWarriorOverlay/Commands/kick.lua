return {
    Name = "kick",
    Aliases = {},
    Usage = "kick <player> [reason]",
    Description = "Kick player(s) from the server",
    Capability = "Kick",
    Run = function(context, args)
        if not args[1] then
            return false, "Usage: kick <player> [reason]"
        end
        local targets = context:ResolveTargets(args[1])
        if #targets == 0 then
            return false, "No matching player: " .. args[1]
        end
        local reason = table.concat(args, " ", 2)
        if reason == "" then
            reason = "Kicked by " .. context.Executor.Name
        end
        local names = {}
        for _, p in ipairs(targets) do
            names[#names + 1] = p.Name
            p:Kick(reason)
        end
        return true, "Kicked: " .. table.concat(names, ", ")
    end,
}
