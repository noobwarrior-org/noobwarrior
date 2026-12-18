return {
    identifier = "sandbox@noobwarrior.org",
    title = "Sandbox",
    version = "v1.0",
    description = "Adds a spawn menu and some tools to your game server.",
    authors = { "hattozo@noobwarrior.org" },
    autorun = { "luau/main.luau" },
    permissions = { "Registry", "Database", "NetServer" },
    datamodel = {
        {
            dir = "datamodel",
            side = "Server",
            predicate = function(data)
                return true
            end
        },
    }
}