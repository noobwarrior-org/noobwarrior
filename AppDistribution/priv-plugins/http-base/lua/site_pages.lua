-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: HTTP Server Base
-- File: site_pages.lua
-- Description: The pages each site has, who may open them, and what the header links to.
-- Started by: Hattozo
-- Started on: 12/12/2026
-- ////////////////////////////////////////////////////////////////////////////////
local pages = {}

-- Paths ending in "*" match anything under that prefix. Nav is the header side a page's link goes on.
-- MinRank is the default lowest rank that can open the page.
pages.Catalog = {
    emu = {
        { Id = "home", Name = "Home", Paths = { "/" }, Nav = "left" },
        { Id = "games", Name = "Games", Paths = { "/games", "/games/*", "/play", "/play/*" }, Nav = "left" },
        { Id = "servers", Name = "Servers", Paths = { "/servers" }, Nav = "left" },
        { Id = "catalog", Name = "Catalog", Paths = { "/catalog", "/item/*", "/library/*" }, Nav = "left" },
        { Id = "users", Name = "Users", Paths = { "/users" }, Nav = "left" },
        { Id = "profiles", Name = "Profiles", Paths = { "/users/*" } },
        { Id = "develop", Name = "Develop", Paths = { "/develop", "/develop/*" }, Nav = "left" },
        { Id = "forums", Name = "Forums", Paths = { "/forums", "/forums/*" }, Nav = "left" },
        { Id = "groups", Name = "Groups", Paths = { "/groups", "/groups/*" }, Nav = "left" },
        { Id = "avatar", Name = "Avatar", Paths = { "/avatar" }, Nav = "left", MinRank = 1 },
        { Id = "messages", Name = "Messages", Paths = { "/messages" }, Nav = "right", SignedIn = true },
    },
    master = {
        { Id = "home", Name = "Home", Paths = { "/", "/home" }, Nav = "left" },
        { Id = "games", Name = "Games", Paths = { "/games", "/games/*", "/play/*" }, Nav = "left" },
        { Id = "servers", Name = "Servers", Paths = { "/servers", "/join" }, Nav = "left" },
        { Id = "workshop", Name = "Workshop", Paths = { "/workshop", "/workshop/*" }, Nav = "left" },
        { Id = "catalog", Name = "Catalog", Paths = { "/catalog", "/item/*", "/library/*" }, Nav = "left" },
        { Id = "users", Name = "Users", Paths = { "/users" }, Nav = "left", InHeader = false },
        { Id = "profiles", Name = "Profiles", Paths = { "/@*", "/users/*", "/profile" } },
        { Id = "feed", Name = "Feed", Paths = { "/feed" }, Nav = "left", InHeader = false },
        { Id = "forums", Name = "Forums", Paths = { "/forums", "/forums/*" }, Nav = "left" },
        { Id = "groups", Name = "Groups", Paths = { "/groups", "/groups/*" }, Nav = "left" },
        { Id = "avatar", Name = "Avatar", Paths = { "/avatar" }, Nav = "left", MinRank = 1 },
        { Id = "messages", Name = "Messages", Paths = { "/messages" }, Nav = "right", SignedIn = true },
    },
}

local function key(target, id, field)
    return string.format("%s.pages.%s.%s", target, id, field)
end

function pages.Seed(target)
    for _, page in ipairs(pages.Catalog[target] or {}) do
        reg.SetKeyValueIfNotSet(key(target, page.Id, "enabled"), true)
        reg.SetKeyComment(key(target, page.Id, "enabled"), string.format("If false, the %s page is turned off for everyone and its link leaves the header.", page.Name))
        reg.SetKeyValueIfNotSet(key(target, page.Id, "min_rank"), page.MinRank or 0)
        reg.SetKeyComment(key(target, page.Id, "min_rank"), string.format("The lowest rank that can open the %s page. 0 lets in everyone, guests included.", page.Name))
        if page.Nav then
            reg.SetKeyValueIfNotSet(key(target, page.Id, "in_header"), page.InHeader ~= false)
            reg.SetKeyComment(key(target, page.Id, "in_header"), string.format("If true, the header links to the %s page for everyone who can open it.", page.Name))
        end
    end
    reg.SetKeyValueIfNotSet(target .. ".feed.default_filter", "everyone")
    reg.SetKeyComment(target .. ".feed.default_filter", "Whose posts the home feed shows until someone picks for themselves: \"everyone\", \"friends\", \"following\", \"groups\"" .. (target == "master" and ", or \"server\" (this server only, without federated ones)" or "") .. ".")
    reg.SetKeyValueIfNotSet(target .. ".feed.filters", target == "master" and { "everyone", "friends", "following", "groups", "server" } or { "everyone", "friends", "following", "groups" })
    reg.SetKeyComment(target .. ".feed.filters", "The choices shown above the home feed. Remove one to hide it; with only one left, there are no choices.")
    reg.SetKeyValueIfNotSet(target .. ".header.links", {})
    reg.SetKeyComment(target .. ".header.links", "Extra links in the header, as a list of { name = \"...\", url = \"...\", min_rank = 0 } entries. Set them from the control panel's Header page.")
    reg.SetKeyValueIfNotSet(target .. ".header.show_subtitle", true)
    reg.SetKeyComment(target .. ".header.show_subtitle", "If true, the logo shows the small line under the server's name, like \"Server Emulator\".")
    reg.SetKeyValueIfNotSet(target .. ".header.show_settings", true)
    reg.SetKeyComment(target .. ".header.show_settings", "If true, the header links to the Settings page.")
    reg.SetKeyValueIfNotSet(target .. ".header.show_register", true)
    reg.SetKeyComment(target .. ".header.show_register", "If true, the header shows a Register link to people who aren't logged in. It's hidden anyway while registration is closed.")
end

function pages.Get(target, id)
    for _, page in ipairs(pages.Catalog[target] or {}) do
        if page.Id == id then return page end
    end
    return nil
end

function pages.Find(target, path)
    for _, page in ipairs(pages.Catalog[target] or {}) do
        for _, pattern in ipairs(page.Paths) do
            if pattern:sub(-1) == "*" then
                local prefix = pattern:sub(1, -2)
                if #path > #prefix and path:sub(1, #prefix) == prefix then return page end
            elseif path == pattern then
                return page
            end
        end
    end
    return nil
end

function pages.Settings(target, page)
    return {
        Enabled = reg.GetKeyValue(key(target, page.Id, "enabled")) ~= false,
        MinRank = tonumber(reg.GetKeyValue(key(target, page.Id, "min_rank"))) or page.MinRank or 0,
        InHeader = page.Nav ~= nil and reg.GetKeyValue(key(target, page.Id, "in_header")) ~= false,
    }
end

-- rank is the viewer's effective rank, 0 for guests. Returns true, or false and "off" or "rank".
function pages.CanView(target, page, rank)
    local settings = pages.Settings(target, page)
    if not settings.Enabled then return false, "off" end
    if (rank or 0) < settings.MinRank then return false, "rank" end
    return true
end

-- The header's links for a viewer: the left list, then the page links that belong on the right.
function pages.NavLinks(target, rank, signedIn)
    local left, right = {}, {}
    for _, page in ipairs(pages.Catalog[target] or {}) do
        if page.Nav and (signedIn or not page.SignedIn) and pages.Settings(target, page).InHeader and pages.CanView(target, page, rank) then
            local list = page.Nav == "right" and right or left
            list[#list + 1] = { page.Paths[1], page.Name }
        end
    end
    for _, link in ipairs(reg.GetKeyValue(target .. ".header.links") or {}) do
        if type(link) == "table" and (link.name or "") ~= "" and (link.url or "") ~= "" and (rank or 0) >= (tonumber(link.min_rank) or 0) then
            left[#left + 1] = { tostring(link.url), tostring(link.name) }
        end
    end
    return left, right
end

for target in pairs(pages.Catalog) do
    pages.Seed(target)
end

_G.NW_SITE_PAGES = pages
return pages
