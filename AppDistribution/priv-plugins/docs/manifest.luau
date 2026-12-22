return {
    identifier = "docs@noobwarrior.org",
    title = "Documentation",
    version = "v1.0",
    description = "Adds documentation for noobWarrior & adds HTTP server to dynamically generate pages for it",
    authors = { "hattozo@noobwarrior.org" },
    dependencies = { "http-base@noobwarrior.org" },
    permissions = { "Registry", "NetServer", "AccessAllPluginUrl" },
    autorun = { "lua/main.lua" }
}