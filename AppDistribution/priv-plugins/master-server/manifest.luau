return {
    identifier = "master-server@noobwarrior.org",
    title = "Master Server",
    version = "v1.0",
    description = "Adds a server list & federated community system to noobWarrior",
    authors = { "hattozo@noobwarrior.org" },
    dependencies = { "http-base@noobwarrior.org" },
    autorun = { "lua/main.lua" },
    permissions = { "Database", "Registry", "Accounts", "FileBrowser", "AccessAllPluginDataUrl", "AccessAllPluginUrl", "NetServer", "NetClient", "NoobShell" }
}