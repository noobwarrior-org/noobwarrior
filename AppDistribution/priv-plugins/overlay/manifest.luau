return {
    identifier = "overlay@noobwarrior.org",
    title = "Overlay",
    version = "v1.0",
    description = "Provides an in-game overlay and console for noobWarrior.",
    authors = { "hattozo@noobwarrior.org" },
    autorun = { "lua/main.lua" },
    permissions = { "Registry", "Accounts", "NoobShell", "NetServer", "Mcp" },
    datamodel = {
        {
            dir = "datamodel",
            side = "Server",
            predicate = function(data)
                return true
            end
        },
        {
            dir = "server-console",
            side = "Server",
            -- Only servers started headless, whose status window in noobWarrior talks to this script.
            predicate = function(data)
                return data.Headless == true
            end
        }
    },
}