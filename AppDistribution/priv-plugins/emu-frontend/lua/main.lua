-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Server Emulator Frontend
-- File: main.lua
-- Description: Main entrypoint for the server emulator frontend
-- Started by: Hattozo
-- Started on: 1/3/2026
-- ////////////////////////////////////////////////////////////////////////////////
if emu == nil then
    error("Server emulator global \"emu\" is nil! This should not happen!")
end
_G.EMU_FRONTEND_VER = "0.1"
emu:MountVolume("/", "/static")

emu.PreStart:Connect(function(secure)
    print("Starting "..(secure and "HTTPS" or "HTTP").." server emulator frontend!")
end)

emu.PreStop:Connect(function(secure)
    print("Stopping "..(secure and "HTTPS" or "HTTP").." server emulator frontend!")
end)

local http_base = require("plugin://http-base@noobwarrior.org/lua/base.lua")

local sitemap = {
    ["/"] = "/src/index.lhp",
    ["/css/theme.css"] = "/src/theme_css.lhp",
    ["/login"] = "/src/login.lhp",
    ["/favicon.ico"] = "/src/favicon.lhp",
    ["/v1/follow"] = "plugin://http-base@noobwarrior.org/src/api/follow.lhp",
    ["/register"] = "/src/register.lhp",
    ["/servers"] = "/src/servers.lhp",
    ["/develop"] = "/src/develop.lhp",
    ["/develop/:category"] = "/src/develop.lhp",
    ["/forums"] = "/src/forums.lhp",
    ["/forums/new-thread"] = "/src/forums_newthread.lhp",
    ["/forums/edit-post"] = "/src/forums_editpost.lhp",
    ["/forums/search"] = "/src/forums_search.lhp",
    
    ["/control-panel"] = "/src/controlpanel.lhp",
    ["/users"] = "/src/users.lhp",
    ["/users/:userId/profile"] = "/src/profile.lhp",
    ["/messages"] = "/src/messages.lhp",
    ["/v1/messages/action"] = "/src/api/messages/action.lhp",
    ["/library/:id"] = "/src/asset_preview.lhp",
    ["/library/:id/"] = "/src/asset_preview.lhp",
    ["/library/:id/:name"] = "/src/asset_preview.lhp",
    ["/games"] = "/src/games.lhp",
    ["/catalog"] = "/src/catalog.lhp",
    ["/avatar"] = "/src/avatar.lhp",
    ["/groups"] = "/src/groups.lhp",
    ["/groups/:id"] = "/src/group_detail.lhp",
    ["/play"] = "/src/play.lhp",
    ["/play/wasm"] = "/src/wasm_play.lhp",
    ["/games/:id"] = "/src/game_preview.lhp",
    ["/games/:id/"] = "/src/game_preview.lhp",
    ["/games/:id/:name"] = "/src/game_preview.lhp",
    ["/item/:type/:id"] = "/src/item_preview.lhp",
    
    ["/v1/settings/general"] = { Page = "/src/api/settings/general.lhp", Permission = "access.control_panel" },

    ["/report"] = "/src/report.lhp",
    ["/v1/reports/create"] = { Page = "plugin://http-base@noobwarrior.org/src/api/reports/create.lhp", Permission = "report" },
    ["/v1/chat/state"] = "plugin://http-base@noobwarrior.org/src/api/chat/state.lhp",
    ["/v1/chat/messages"] = { Page = "plugin://http-base@noobwarrior.org/src/api/chat/messages.lhp", Permission = "chat.use" },
    ["/v1/chat/action"] = { Page = "plugin://http-base@noobwarrior.org/src/api/chat/action.lhp", Permission = "chat.use" },
    ["/v1/chat/socket"] = { Page = "plugin://http-base@noobwarrior.org/src/api/chat/socket.lhp", Permission = "chat.use" },
    ["/v1/chat/moderate"] = { Page = "plugin://http-base@noobwarrior.org/src/api/chat/moderate.lhp", Permission = "chat.moderate" },
    ["/platform-chat-api/:version/:action"] = "plugin://http-base@noobwarrior.org/src/api/chat/roblox.lhp",
    ["/v1/emergency/lockdown"] = { Page = "plugin://http-base@noobwarrior.org/src/api/emergency/lockdown.lhp", Permission = "emergency" },
    ["/v1/emergency/takedown"] = { Page = "plugin://http-base@noobwarrior.org/src/api/emergency/takedown.lhp", Permission = "emergency" },
    ["/v1/emergency/purge"] = { Page = "plugin://http-base@noobwarrior.org/src/api/emergency/purge.lhp", Permission = "emergency" },
    ["/v1/emergency/signout-all"] = { Page = "plugin://http-base@noobwarrior.org/src/api/emergency/signout_all.lhp", Permission = "emergency" },
    ["/v1/logs/read"] = { Page = "plugin://http-base@noobwarrior.org/src/api/logs/read.lhp", Permission = "control_panel.execute" },
    ["/v1/logs/download"] = { Page = "plugin://http-base@noobwarrior.org/src/api/logs/download.lhp", Permission = "control_panel.execute" },
    ["/v1/logs/delete"] = { Page = "plugin://http-base@noobwarrior.org/src/api/logs/delete.lhp", Permission = "control_panel.execute" },
    ["/v1/shell/ticket"] = { Page = "plugin://http-base@noobwarrior.org/src/api/shell/ticket.lhp", Permission = "shell" },
    ["/v1/shell/socket"] = { Page = "plugin://http-base@noobwarrior.org/src/api/shell/socket.lhp", Permission = "shell" },
    ["/v1/files/list"] = { Page = "plugin://http-base@noobwarrior.org/src/api/files/list.lhp", Permission = "control_panel.execute" },
    ["/v1/files/search"] = { Page = "plugin://http-base@noobwarrior.org/src/api/files/search.lhp", Permission = "control_panel.execute" },
    ["/v1/files/properties"] = { Page = "plugin://http-base@noobwarrior.org/src/api/files/properties.lhp", Permission = "control_panel.execute" },
    ["/v1/files/action"] = { Page = "plugin://http-base@noobwarrior.org/src/api/files/action.lhp", Permission = "control_panel.execute" },
    ["/v1/files/upload"] = { Page = "plugin://http-base@noobwarrior.org/src/api/files/upload.lhp", Permission = "control_panel.execute" },
    ["/v1/files/download"] = { Page = "plugin://http-base@noobwarrior.org/src/api/files/download.lhp", Permission = "control_panel.execute" },
    ["/v1/tasks/list"] = { Page = "plugin://http-base@noobwarrior.org/src/api/tasks/list.lhp", Permission = "control_panel.execute" },
    ["/v1/tasks/get"] = { Page = "plugin://http-base@noobwarrior.org/src/api/tasks/get.lhp", Permission = "control_panel.execute" },
    ["/v1/tasks/save"] = { Page = "plugin://http-base@noobwarrior.org/src/api/tasks/save.lhp", Permission = "control_panel.execute" },
    ["/v1/tasks/delete"] = { Page = "plugin://http-base@noobwarrior.org/src/api/tasks/delete.lhp", Permission = "control_panel.execute" },
    ["/v1/tasks/run"] = { Page = "plugin://http-base@noobwarrior.org/src/api/tasks/run.lhp", Permission = "control_panel.execute" },
    ["/settings"] = "/src/account_page.lhp",
    ["/verify-email"] = "/src/account_page.lhp",
    ["/forgot-password"] = "/src/account_page.lhp",
    ["/reset-password"] = "/src/account_page.lhp",
    ["/confirm-password"] = "/src/account_page.lhp",
    ["/v1/account/email"] = "plugin://http-base@noobwarrior.org/src/api/account/email.lhp",
    ["/v1/account/password"] = "plugin://http-base@noobwarrior.org/src/api/account/password.lhp",
    ["/v1/account/picture"] = "plugin://http-base@noobwarrior.org/src/api/account/picture.lhp",
    ["/v1/account/forgot"] = "plugin://http-base@noobwarrior.org/src/api/account/forgot.lhp",
    ["/v1/account/reset"] = "plugin://http-base@noobwarrior.org/src/api/account/reset.lhp",
    ["/v1/profile/css"] = "plugin://http-base@noobwarrior.org/src/api/profile/css.lhp",
    ["/v1/profile/panels"] = "plugin://http-base@noobwarrior.org/src/api/profile/panels.lhp",
    ["/v1/profile/bio"] = "plugin://http-base@noobwarrior.org/src/api/profile/bio.lhp",
    ["/v1/profile/status"] = "plugin://http-base@noobwarrior.org/src/api/profile/status.lhp",
    ["/v1/home/panels"] = "plugin://http-base@noobwarrior.org/src/api/home/panels.lhp",
    ["/v1/avatar/settings"] = { Page = "plugin://http-base@noobwarrior.org/src/api/avatar/settings.lhp", Permission = "items.write" },
    ["/v1/avatar/save"] = "plugin://http-base@noobwarrior.org/src/api/avatar/save.lhp",
    ["/v1/avatar/render"] = "plugin://http-base@noobwarrior.org/src/api/avatar/render.lhp",
    ["/v1/avatar/scene"] = "plugin://http-base@noobwarrior.org/src/api/avatar/scene.lhp",
    ["/v1/email/settings"] = { Page = "plugin://http-base@noobwarrior.org/src/api/email/settings.lhp", Permission = "control_panel.execute" },
    ["/v1/email/test"] = { Page = "plugin://http-base@noobwarrior.org/src/api/email/test.lhp", Permission = "control_panel.execute" },
    ["/v1/registration/save"] = { Page = "plugin://http-base@noobwarrior.org/src/api/registration/save.lhp", Permission = "items.write" },
    ["/v1/invites/create"] = { Page = "plugin://http-base@noobwarrior.org/src/api/invites/create.lhp", Permission = "invites.create" },
    ["/v1/invites/revoke"] = { Page = "plugin://http-base@noobwarrior.org/src/api/invites/revoke.lhp", Permission = "invites.create" },
    ["/v1/invites/set-inviting"] = { Page = "plugin://http-base@noobwarrior.org/src/api/invites/set_inviting.lhp", Permission = "invites.manage" },
    ["/v1/invites/ban-branch"] = { Page = "plugin://http-base@noobwarrior.org/src/api/invites/ban_branch.lhp", Permission = "invites.manage" },
    ["/v1/styles/save"] = { Page = "plugin://http-base@noobwarrior.org/src/api/styles/save.lhp", Permission = "items.write" },
    ["/v1/styles/background"] = "plugin://http-base@noobwarrior.org/src/api/styles/background.lhp",
    ["/v1/banners/save"] = { Page = "plugin://http-base@noobwarrior.org/src/api/banners/save.lhp", Permission = "items.write" },
    ["/css/custom.css"] = "plugin://http-base@noobwarrior.org/src/custom_css.lhp",
    ["/css/custom-image"] = "plugin://http-base@noobwarrior.org/src/custom_image.lhp",
    ["/v1/styles/custom-css"] = { Page = "plugin://http-base@noobwarrior.org/src/api/styles/custom_css.lhp", Permission = "items.write" },
    ["/v1/styles/custom-image"] = { Page = "plugin://http-base@noobwarrior.org/src/api/styles/custom_image.lhp", Permission = "items.write" },
    ["/v1/reports/close"] = { Page = "plugin://http-base@noobwarrior.org/src/api/reports/close.lhp", Permission = "ban" },
    ["/v1/moderation/ban"] = { Page = "plugin://http-base@noobwarrior.org/src/api/moderation/ban.lhp", Permission = "ban" },
    ["/v1/moderation/unban"] = { Page = "plugin://http-base@noobwarrior.org/src/api/moderation/unban.lhp", Permission = "ban" },
    ["/v1/moderation/password"] = { Page = "plugin://http-base@noobwarrior.org/src/api/moderation/password.lhp", Permission = "users.password" },
    ["/v1/moderation/signout"] = { Page = "plugin://http-base@noobwarrior.org/src/api/moderation/signout.lhp", Permission = "users.signout" },
    ["/v1/registry/save"] = { Page = "plugin://http-base@noobwarrior.org/src/api/registry/save.lhp", Permission = "control_panel.execute" },
    ["/v1/site/pages"] = { Page = "plugin://http-base@noobwarrior.org/src/api/site/pages.lhp", Permission = "site.pages" },
    ["/v1/site/header"] = { Page = "plugin://http-base@noobwarrior.org/src/api/site/header.lhp", Permission = "site.pages" },
    ["/v1/moderation/set-rank"] = { Page = "plugin://http-base@noobwarrior.org/src/api/moderation/set_rank.lhp", Permission = "users.rank" },
    ["/v1/ranks/save"] = { Page = "plugin://http-base@noobwarrior.org/src/api/ranks/save.lhp", Permission = "control_panel.ranks" },
    ["/v1/ranks/delete"] = { Page = "plugin://http-base@noobwarrior.org/src/api/ranks/delete.lhp", Permission = "control_panel.ranks" },
    ["/v1/ranks/set-permission"] = { Page = "plugin://http-base@noobwarrior.org/src/api/ranks/set_permission.lhp", Permission = "control_panel.ranks" },

    ["/v1/items/upload"] = { Page = "plugin://http-base@noobwarrior.org/src/api/items/upload.lhp", Permission = "items.write" },
    ["/v1/items/icon"] = { Page = "plugin://http-base@noobwarrior.org/src/api/items/icon.lhp", Permission = "items.write" },
    ["/v1/items/save"] = { Page = "plugin://http-base@noobwarrior.org/src/api/items/save.lhp", Permission = "items.edit" },
    ["/v1/items/delete"] = { Page = "plugin://http-base@noobwarrior.org/src/api/items/delete.lhp", Permission = "items.edit" },
    ["/v1/items/data"] = { Page = "plugin://http-base@noobwarrior.org/src/api/items/data.lhp", Permission = "items.download" },
    ["/v1/items/inventory"] = "plugin://http-base@noobwarrior.org/src/api/items/inventory.lhp",
    ["/v1/items/favorite"] = "plugin://http-base@noobwarrior.org/src/api/items/favorite.lhp",
    ["/v1/games/vote"] = "plugin://http-base@noobwarrior.org/src/api/games/vote.lhp",
    ["/v1/games/comment"] = "plugin://http-base@noobwarrior.org/src/api/games/comment.lhp",
    ["/v1/groups/create"] = "plugin://http-base@noobwarrior.org/src/api/groups/create.lhp",
    ["/v1/groups/membership"] = "plugin://http-base@noobwarrior.org/src/api/groups/membership.lhp",
    ["/v1/groups/shout"] = "plugin://http-base@noobwarrior.org/src/api/groups/shout.lhp",
    ["/v1/groups/wall"] = "plugin://http-base@noobwarrior.org/src/api/groups/wall.lhp",
    ["/v1/groups/manage"] = "plugin://http-base@noobwarrior.org/src/api/groups/manage.lhp",
    ["/v1/friends/request"] = "/src/api/friends/request.lhp",
    ["/v1/friends/accept"] = "/src/api/friends/accept.lhp",
    ["/v1/friends/remove"] = "/src/api/friends/remove.lhp",
    ["/v1/messages/send"] = "/src/api/messages/send.lhp",
    ["/v1/databases/action"] = { Page = "plugin://http-base@noobwarrior.org/src/api/databases/action.lhp", Permission = "items.write" },
    ["/v1/databases/icon"] = { Page = "plugin://http-base@noobwarrior.org/src/api/databases/icon.lhp", Permission = "items.write" },
    ["/v1/databases/download"] = { Page = "plugin://http-base@noobwarrior.org/src/api/databases/download.lhp", Permission = "databases.download" },
    ["/v1/plugins/set"] = { Page = "plugin://http-base@noobwarrior.org/src/api/plugins/set.lhp", Permission = "control_panel.execute" },
    ["/v1/plugins/icon"] = { Page = "plugin://http-base@noobwarrior.org/src/api/plugins/icon.lhp", Permission = "items.write" },

    ["/v1/forums/create-category"] = { Page = "plugin://http-base@noobwarrior.org/src/api/forums/create_category.lhp", Permission = "forums.structure" },
    ["/v1/forums/update-category"] = { Page = "plugin://http-base@noobwarrior.org/src/api/forums/update_category.lhp", Permission = "forums.structure" },
    ["/v1/forums/delete-category"] = { Page = "plugin://http-base@noobwarrior.org/src/api/forums/delete_category.lhp", Permission = "forums.structure" },
    ["/v1/forums/create-forum"] = { Page = "plugin://http-base@noobwarrior.org/src/api/forums/create_forum.lhp", Permission = "forums.structure" },
    ["/v1/forums/update-forum"] = { Page = "plugin://http-base@noobwarrior.org/src/api/forums/update_forum.lhp", Permission = "forums.structure" },
    ["/v1/forums/delete-forum"] = { Page = "plugin://http-base@noobwarrior.org/src/api/forums/delete_forum.lhp", Permission = "forums.structure" },
    ["/v1/forums/create-thread"] = { Page = "/src/api/forums/create_thread.lhp", Permission = "forums.post" },
    ["/v1/forums/reply"] = { Page = "/src/api/forums/reply.lhp", Permission = "forums.post" },
    ["/v1/forums/edit-post"] = { Page = "/src/api/forums/edit_post.lhp", Permission = "forums.post" },
    ["/v1/forums/delete-post"] = { Page = "plugin://http-base@noobwarrior.org/src/api/forums/delete_post.lhp", Permission = "forums.post" }
}

http_base.AttachToServer(emu, {
    Sitemap = sitemap,
    OfflinePage = "/src/offline.lhp",
    Target = "emu",
})
