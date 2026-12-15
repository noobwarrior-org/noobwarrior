local Lighting = game:GetService("Lighting")

return {
    Name = "time",
    Aliases = {},
    Usage = "time <hours>",
    Description = "Set Lighting.ClockTime (0-24)",
    Capability = "Console",
    Run = function(context, args)
        local t = tonumber(args[1])
        if not t then
            return false, "Usage: time <0-24>"
        end
        Lighting.ClockTime = t
        return true, "Set ClockTime to " .. tostring(t) .. "."
    end,
}
