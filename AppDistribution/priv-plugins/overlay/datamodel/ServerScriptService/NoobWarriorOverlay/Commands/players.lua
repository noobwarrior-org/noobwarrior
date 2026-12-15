local Players = game:GetService("Players")

return {
    Name = "players",
    Aliases = { "who" },
    Usage = "players",
    Description = "List connected players",
    Capability = "Console",
    Run = function()
        local list = Players:GetPlayers()
        local lines = {
            { Type = "Info", Message = "Players online (" .. tostring(#list) .. "):" },
        }
        for _, p in ipairs(list) do
            lines[#lines + 1] = {
                Type = "Output",
                Message = string.format("  %s (UserId: %d)", p.Name, p.UserId),
            }
        end
        return true, lines
    end,
}
