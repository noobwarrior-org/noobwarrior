return {
    Name = "help",
    Aliases = { "?" },
    Usage = "help",
    Description = "List available server admin commands",
    Capability = "Console",
    Run = function(context)
        local lines = {
            { Type = "Info", Message = "Server Admin Commands (targets: me, all, others, random, or partial name):" },
        }
        for _, cmd in ipairs(context:GetCommands()) do
            lines[#lines + 1] = {
                Type = "Output",
                Message = string.format("  %-26s %s", cmd.Usage or cmd.Name, cmd.Description or ""),
            }
        end
        return true, lines
    end,
}
