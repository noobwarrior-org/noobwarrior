return {
    identifier = "emu-frontend@noobwarrior.org",
    title = "Server Emulator Frontend",
    version = "v1.0",
    description = "The frontend for noobWarrior's server emulator",
    icon = "icon.png",
    authors = { "hattozo@noobwarrior.org" },
    dependencies = { "http-base@noobwarrior.org" },
    autorun = { "lua/main.lua" },
    permissions = { "Database", "Registry", "AccessAllPluginDataUrl", "AccessAllPluginUrl" }
}