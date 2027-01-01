/*
 * Copyright (C) 2026 Hattozo
 *
 * This file is part of noobWarrior.
 *
 * noobWarrior is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 3 of the License, or (at your option) any later version.
 *
 * noobWarrior is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with noobWarrior; if not, see
 * <https://www.gnu.org/licenses/>.
 */
// === noobWarrior ===
// File: Registry.cpp
// Started by: Hattozo
// Started on: 3/8/2025
// Description: Tweaks various parameters of noobWarrior functionality
#include <NoobWarrior/Registry.h>
#include <NoobWarrior/EmuDb/UserRank.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/Macros.h>

#include <cstdint>
#include <format>
#include <tuple>
#include <random>

using namespace NoobWarrior;

Registry::Registry(const std::filesystem::path &filePath, LuaState* lua) : BaseRegistry("registry", filePath, lua)
{}

RegistryResponse Registry::Open() {
    if (const RegistryResponse res = BaseRegistry::Open(); res != RegistryResponse::Success) return res;
    SetKeyValue("meta.version", NOOBWARRIOR_REGISTRY_VERSION);
    SetKeyValueIfNotSet("language", "en_US");
    SetKeyValueIfNotSet("gui.theme", "fluent");
    SetKeyComment("gui.theme", "The look of the desktop app");
    SetKeyValueIfNotSet("gui.color_scheme", "dark");
    SetKeyComment("gui.color_scheme", "Whether the desktop app uses light or dark colors: \"system\", \"light\" or \"dark\"");
    SetKeyValueIfNotSet("emu.web_style", "");
    SetKeyComment("emu.web_style", "Style for the server emulator website: \"\" for the default look, \"app\" to match gui.theme, or a plugin style id such as \"plugin/style\"");
    SetKeyValueIfNotSet("shell.lua_time_limit", 10);
    SetKeyComment("shell.lua_time_limit", "How many seconds Luau typed into the shell may run before it's stopped, so a mistake like an endless loop can't freeze the servers. 0 removes the limit.");

    SetKeyValueIfNotSet<std::string>("render.backend", "auto");
    SetKeyComment("render.backend", "What draws avatar, place and model thumbnails: \"opengl\" uses the graphics card, \"software\" uses the processor and works everywhere, and \"auto\" tries the graphics card first. Takes effect the next time noobWarrior starts.");

    SetKeyValueIfNotSet<int64_t>("render.supersample", 2);
    SetKeyComment("render.supersample", "How many times larger renders are drawn before being shrunk, which smooths jagged edges. 1 turns it off; 4 is the most.");

    SetKeyValueIfNotSet("render.auto_thumbnails", true);
    SetKeyComment("render.auto_thumbnails", "If true, places, models, accessories and other 3D items added to a database without a thumbnail get one rendered.");

    SetKeyValueIfNotSet<std::string>("render.content_dir", "");
    SetKeyComment("render.content_dir", "An engine's content folder, for the default face and the stud textures. Left empty, the newest installed engine's is used. Takes effect the next time noobWarrior starts.");

    SetKeyValueIfNotSet("shell.ssh.enabled", false);
    SetKeyComment("shell.ssh.enabled", "If true, people can sign in to the shell over SSH with their account's name and password. They need a rank of at least emu.permissions.shell, and each command still checks their rank. Takes effect the next time noobWarrior starts.");
    
    SetKeyValueIfNotSet<uint16_t>("shell.ssh.port", 2222);
    SetKeyComment("shell.ssh.port", "The port the SSH server listens on. It isn't 22 so it doesn't clash with the machine's own SSH server.");
    
    SetKeyValueIfNotSet<std::string>("shell.ssh.address", "0.0.0.0");
    SetKeyComment("shell.ssh.address", "The address the SSH server listens on. 0.0.0.0 accepts connections from anywhere, 127.0.0.1 only from this machine.");

    SetKeyValueIfNotSet("mcp.enabled", false);
    SetKeyComment("mcp.enabled", "If true, starts the Streamable HTTP MCP server at /mcp so AI agents and tools can inspect and control noobWarrior. Changing it from the settings page applies immediately; at launch it only starts when noobWarrior is set to start its servers.");

    SetKeyValueIfNotSet<uint16_t>("mcp.port", 9090);
    SetKeyComment("mcp.port", "The port the HTTP MCP server listens on.");

    SetKeyValueIfNotSet<std::string>("mcp.address", "127.0.0.1");
    SetKeyComment("mcp.address", "The address the HTTP MCP server listens on. Keep 127.0.0.1 unless you intentionally want remote access.");

    SetKeyValueIfNotSet<std::string>("mcp.token", "");
    SetKeyComment("mcp.token", "Bearer token required in the Authorization header for HTTP MCP requests. May be empty only when mcp.address is a loopback address.");
    

    SetKeyValueIfNotSet("lockdown.mode", "off");
    SetKeyComment("lockdown.mode", "Emergency lockdown for the websites, set from the control panel's Emergency page. \"off\" is normal, \"readonly\" lets visitors browse but not post or change anything, and \"offline\" shows them a notice instead of the site. Staff with emu.permissions.emergency are never locked out, and game servers keep running either way.");
    SetKeyValueIfNotSet("lockdown.message", "");
    SetKeyComment("lockdown.message", "Shown to visitors during a lockdown.");
    SetKeyValueIfNotSet("lockdown.pause_signups", false);
    SetKeyComment("lockdown.pause_signups", "If true, nobody can create an account on either website. Unlike emu.auth.registration, this is a temporary switch for raids.");

    SetKeyValueIfNotSet("emu.web_background", "");
    SetKeyComment("emu.web_background", "Image shown behind the server emulator website, as a URL the browser can load (e.g. \"/img/bg.png\"). Leave \"\" for the plain look");
    SetKeyValueIfNotSet("emu.web_background_mode", "cover");
    SetKeyComment("emu.web_background_mode", "How emu.web_background fills the window: \"cover\", \"contain\" or \"tile\"");

    sol::table master_servers_tbl = mLua->create_table();
    SetKeyValueIfNotSet("master_servers", master_servers_tbl);

    sol::table databases_tbl = mLua->create_table();
    SetKeyValueIfNotSet("databases", databases_tbl);

    sol::table plugins_tbl = mLua->create_table();
    SetKeyValueIfNotSet("plugins", plugins_tbl);

    SetKeyValueIfNotSet("disable_rbxl_mutation", false);
    SetKeyComment("disable_rbxl_mutation", "If true, will disable " NOOBWARRIOR_BRAND "'s ability to edit place files on demand when loading plugin datamodels and scripts.");

    SetKeyValueIfNotSet("debug.log_http_server_requests", false);

    SetKeyValueIfNotSet("debug.capture_http_traffic", false);
    SetKeyComment("debug.capture_http_traffic", "If true, the Traffic Inspector starts recording HTTP requests as soon as the emulator server starts. Opening the inspector enables recording too. Bodies are capped at 64 KiB each.");

    SetKeyValueIfNotSet("debug.log_voice_transport", false);
    SetKeyComment("debug.log_voice_transport", "If true, logs high-frequency voice transport diagnostics, including TURN/STUN packet traces and SignalR heartbeat frames. Leave disabled unless troubleshooting voice connectivity.");

    SetKeyValueIfNotSet("allow_multiple_instances", false);
    SetKeyComment("allow_multiple_instances", "If true, lets more than one copy of " NOOBWARRIOR_BRAND " run at once instead of blocking the second one. Only enable this if you know what you're doing!");

    SetKeyValueIfNotSet("plugins.enforce_permissions", true);
    SetKeyComment("plugins.enforce_permissions", "If true, a plugin that calls an API needing a permission it has not declared, or that you have not accepted, gets an error. If false, the call goes through and is only logged.");

    SetKeyValueIfNotSet("gui.handle_join_links", true);
    SetKeyComment("gui.handle_join_links", "If true, the desktop app registers itself for noobwarrior:// links when it starts, so Play buttons on websites open it. Portable copies never register.");

    SetKeyValueIfNotSet<std::string>("wasm.client_dir", "");
    SetKeyComment("wasm.client_dir", "Path to an extracted Roblox WASM WebClient build (containing WebClient.wasm and WasmPlayer.js). Leave empty to auto-discover one inside the engines folder.");

    SetKeyValueIfNotSet("internet.roblox.asset_delivery", "https://assetdelivery.roblox.com/v1/asset/?id={}");
    SetKeyValueIfNotSet("internet.roblox.asset_details", "https://economy.roblox.com/v2/assets/{}/details");
    SetKeyValueIfNotSet("internet.roblox.asset_batch_details", "https://develop.roblox.com/v1/assets?assetIds={}");
    SetKeyValueIfNotSet("internet.roblox.badge_details", "https://badges.roblox.com/v1/badges/{}");
    SetKeyValueIfNotSet("internet.roblox.universe_details", "https://games.roblox.com/v1/games?universeIds={}");
    SetKeyValueIfNotSet("internet.roblox.universe_places", "https://develop.roblox.com/v1/universes/{}/places");
    SetKeyValueIfNotSet("internet.roblox.universe_badges", "https://badges.roblox.com/v1/universes/{}/badges");
    SetKeyValueIfNotSet("internet.roblox.user_details", "https://users.roblox.com/v1/users/{}");
    SetKeyValueIfNotSet("internet.roblox.user_avatar_details", "https://avatar.roblox.com/v1/users/{}/avatar");
    SetKeyValueIfNotSet("internet.roblox.avatar_fetch", "https://avatar.roblox.com/v2/avatar/avatar-fetch?userId={}&placeId=1");
    SetKeyValueIfNotSet("internet.roblox.user_thumbnail", "https://thumbnails.roblox.com/v1/users/avatar-headshot?userIds={}&size=420x420&format=Png&isCircular=false");
    SetKeyValueIfNotSet("internet.roblox.user_avatar", "https://thumbnails.roblox.com/v1/users/avatar?userIds={}&size=420x420&format=Png&isCircular=false");
    SetKeyValueIfNotSet("internet.roblox.group_details", "https://groups.roblox.com/v1/groups/{}");
    SetKeyValueIfNotSet("internet.roblox.bundle_details", "https://catalog.roblox.com/v1/bundles/{}/details");
    SetKeyValueIfNotSet("internet.roblox.pass_details", "https://apis.roblox.com/game-passes/v1/game-passes/{}/product-info");
    SetKeyValueIfNotSet("internet.roblox.devproduct_details", "https://apis.roblox.com/developer-products/v1/developer-products/{}");
    SetKeyValueIfNotSet("internet.roblox.outfit_details", "https://avatar.roblox.com/v1/outfits/{}/details");
    SetKeyValueIfNotSet("internet.roblox.universe_passes", "https://games.roblox.com/v1/games/{}/game-passes?limit=100&sortOrder=Asc");
    SetKeyValueIfNotSet("internet.roblox.universe_devproducts", "https://apis.roblox.com/developer-products/v1/universes/{}/developerproducts?pageNumber={}&pageSize=50");
    SetKeyValueIfNotSet("internet.roblox.asset_thumbnail", "https://thumbnails.roblox.com/v1/assets?assetIds={}&size=420x420&format=Png&isCircular=false");
    SetKeyValueIfNotSet("internet.roblox.universe_thumbnails", "https://thumbnails.roblox.com/v1/games/multiget/thumbnails?universeIds={}&size=768x432&format=Png&countPerUniverse=25&defaults=true");
    SetKeyValueIfNotSet("internet.roblox.universe_icon", "https://thumbnails.roblox.com/v1/games/icons?universeIds={}&size=512x512&format=Png&isCircular=false");
    SetKeyValueIfNotSet("internet.roblox.place_universe", "https://apis.roblox.com/universes/v1/places/{}/universe");

    SetKeyValueIfNotSet("backup.max_depth", 6);
    SetKeyComment("backup.max_depth", "How many levels deep a backup follows related items. Higher captures more related items but is slower; it is clamped to a safe maximum (20) to avoid recursion/stack overflow.");

    SetKeyValueIfNotSet("sdk.recent_projects", mLua->create_table());
    SetKeyComment("sdk.recent_projects", "Paths of the projects most recently opened in the SDK, most recent first. The SDK's welcome page reads this list; deleting it just empties that list.");
    SetKeyValueIfNotSet("sdk.max_recent_projects", 50);
    SetKeyComment("sdk.max_recent_projects", "How many entries sdk.recent_projects keeps before the oldest is dropped.");
    SetKeyValueIfNotSet("sdk.reload_plugins_on_save", false);
    SetKeyComment("sdk.reload_plugins_on_save", "If true, an enabled plugin that is open in the SDK reloads when its files change, whether you save them in the SDK or in another editor.");

    {
        std::random_device rd;
        std::mt19937_64 gen(rd());
        std::uniform_int_distribution<int64_t> dist(1, 2147483646);
        SetKeyValueIfNotSet<int64_t>("user.id", dist(gen));
    }
    SetKeyValueIfNotSet("user.name", "Player");
    SetKeyValueIfNotSet("user.display_name", "Player");

    SetKeyValueIfNotSet("user.appearance.avatar_type", "R6"); // "R6" or "R15"

    SetKeyValueIfNotSet("user.appearance.tshirt", 0);
    SetKeyValueIfNotSet("user.appearance.shirt", 0);
    SetKeyValueIfNotSet("user.appearance.pants", 0);
    SetKeyValueIfNotSet("user.appearance.face", 0);

    SetKeyValueIfNotSet("user.appearance.color.head", "Bright yellow");
    SetKeyValueIfNotSet("user.appearance.color.torso", "Bright blue");
    SetKeyValueIfNotSet("user.appearance.color.left_arm", "Bright yellow");
    SetKeyValueIfNotSet("user.appearance.color.right_arm", "Bright yellow");
    SetKeyValueIfNotSet("user.appearance.color.left_leg", "Br. yellowish green");
    SetKeyValueIfNotSet("user.appearance.color.right_leg", "Br. yellowish green");

    SetKeyValueIfNotSet("user.appearance.accessories", mLua->create_table());

    SetKeyValueIfNotSet("user.appearance.body.package", 0);
    SetKeyValueIfNotSet("user.appearance.body.head", 0);
    SetKeyValueIfNotSet("user.appearance.body.torso", 0);
    SetKeyValueIfNotSet("user.appearance.body.left_arm", 0);
    SetKeyValueIfNotSet("user.appearance.body.right_arm", 0);
    SetKeyValueIfNotSet("user.appearance.body.left_leg", 0);
    SetKeyValueIfNotSet("user.appearance.body.right_leg", 0);

    SetKeyValueIfNotSet("user.appearance.animation.climb", 0);
    SetKeyValueIfNotSet("user.appearance.animation.fall", 0);
    SetKeyValueIfNotSet("user.appearance.animation.idle", 0);
    SetKeyValueIfNotSet("user.appearance.animation.jump", 0);
    SetKeyValueIfNotSet("user.appearance.animation.run", 0);
    SetKeyValueIfNotSet("user.appearance.animation.swim", 0);
    SetKeyValueIfNotSet("user.appearance.animation.walk", 0);

    SetKeyValueIfNotSet("user.appearance.scale.body_type", 0);
    SetKeyValueIfNotSet("user.appearance.scale.depth", 0);
    SetKeyValueIfNotSet("user.appearance.scale.head", 0);
    SetKeyValueIfNotSet("user.appearance.scale.height", 0);
    SetKeyValueIfNotSet("user.appearance.scale.proportion", 0);
    SetKeyValueIfNotSet("user.appearance.scale.width", 0);

    SetKeyValueIfNotSet("emu.branding.title", NOOBWARRIOR_BRAND " Server Emulator");
    SetKeyValueIfNotSet("emu.branding.icon", "/img/icon1024.png");
    SetKeyValueIfNotSet("emu.branding.tagline", "My " NOOBWARRIOR_BRAND " server");
    SetKeyComment("emu.branding", "The branding that people will see when they connect to your website.");

    SetKeyValueIfNotSet("emu.auth.enabled", false);
    SetKeyComment("emu.auth.enabled", "If set to true, requires people to authenticate to join your server.");

    SetKeyValueIfNotSet("emu.auth.type", "master");
    SetKeyComment("emu.auth.type", "If set to \"master\", your server is responsible for all authentication. If set to \"slave\", the server URL set in the \"master\" variable will be responsible for all authentication.");

    SetKeyValueIfNotSet("emu.auth.master", "");
    SetKeyComment("emu.auth.master", "The URL of the master server that your server's authentication system accepts. Does nothing if the auth type is set to \"master\"");

    SetKeyValueIfNotSet("emu.auth.federated_login", true);
    SetKeyComment("emu.auth.federated_login", "Slave mode only. If enabled, players logged in to any master server that is federated (and not defederated) with your master server may join. If disabled, only accounts on your own master server may join.");

    SetKeyValueIfNotSet("emu.master.announce", false);
    SetKeyComment("emu.master.announce", "If enabled, this server emulator will announce itself to the master server at emu.auth.master whenever it has running game servers, so it appears in that master server's public server list. It stops announcing (and is removed from the list) once it has no running game servers. It also publishes every mounted game to that master's game directory, whether or not a server is running. Games in emu.master.unlisted_games are left out.");
    SetKeyComment("emu.master.unlisted_games", "Universe IDs to keep out of the master server's game directory, e.g. { 1818, 13058 }. Every other mounted game is published when emu.master.announce is enabled.");

    SetKeyValueIfNotSet("internet.store_logins_in_file", false);
    SetKeyComment("internet.store_logins_in_file", "If true, your saved logins go in the keychain folder next to your data instead of your system's credential store. That file isn't encrypted, so anyone who can read it can use your sessions.");

    SetKeyValueIfNotSet("emu.primary_server", "");
    SetKeyComment("emu.primary_server", "The address of the server whose games show up in the app beside your own, e.g. https://example.com. It can be a master server or another server emulator. Sign in to it under Settings > Accounts and the app shows your account there instead of your offline player. Leave it blank to show only your own games.");
    
    SetKeyValueIfNotSet<std::string>("emu.auth.registration", "closed");
    SetKeyComment("emu.auth.registration", "Who can make an account on either website: \"open\" for anybody, \"invite\" for people with an invite key, or \"closed\" so only staff can add accounts.");

    SetKeyValueIfNotSet<int64_t>("emu.registration.min_age", 13);
    SetKeyComment("emu.registration.min_age", "Minimum age in years required to register an account on either website. Set to 0 to disable the age requirement.");

    SetKeyValueIfNotSet<std::string>("emu.registration.age_verification", "checkbox");
    SetKeyComment("emu.registration.age_verification", "How the minimum age is checked on registration: \"checkbox\" (confirmation checkbox), \"dob\" (date of birth picker, checked on submit and not stored), or \"dob_store\" (date of birth picker, checked and stored on the account).");

    SetKeyValueIfNotSet<int64_t>("emu.registration.username_min_length", 3);
    SetKeyComment("emu.registration.username_min_length", "Minimum length of usernames created through registration (1 to 20).");

    SetKeyValueIfNotSet<int64_t>("emu.registration.username_max_length", 20);
    SetKeyComment("emu.registration.username_max_length", "Maximum length of usernames created through registration (1 to 20).");

    SetKeyValueIfNotSet<std::string>("emu.registration.username_pattern", "alnum_underscore");
    SetKeyComment("emu.registration.username_pattern", "Allowed characters in registered usernames: \"alnum_underscore\" (letters, numbers, underscores), \"alnum_dash_underscore\" (letters, numbers, hyphens, underscores), or \"any\" (any printable non-whitespace ASCII).");

    sol::table blockedNames = mLua->create_table();
    {
        int idx = 1;
        for (const std::string &name : AuthUtil::DefaultBlockedUsernames())
            blockedNames[idx++] = name;
    }
    SetKeyValueIfNotSet("emu.registration.blocked_usernames", blockedNames);
    SetKeyComment("emu.registration.blocked_usernames", "Case-insensitive list of reserved or blocked usernames that cannot be registered.");

    SetKeyValueIfNotSet<int64_t>("emu.registration.password_min_length", 8);
    SetKeyComment("emu.registration.password_min_length", "Minimum length of passwords created through registration (1 to 128).");

    SetKeyValueIfNotSet("emu.registration.require_email", false);
    SetKeyComment("emu.registration.require_email", "If true, new accounts must provide a valid email address during registration.");

    SetKeyValueIfNotSet("emu.registration.require_email_verification", false);
    SetKeyComment("emu.registration.require_email_verification", "If true and require_email is enabled, a confirmation link is sent when an account registers (requires outbound email to be configured).");

    SetKeyValueIfNotSet("emu.registration.tos_enabled", false);
    SetKeyComment("emu.registration.tos_enabled", "If true, the Terms of Service page (/terms) is enabled and players must agree to it when registering.");

    SetKeyValueIfNotSet<int64_t>("emu.registration.tos_version", 1);
    SetKeyComment("emu.registration.tos_version", "Current Terms of Service version. Increasing this number prompts existing signed-in players to re-accept.");

    SetKeyValueIfNotSet<std::string>("emu.registration.tos_text", AuthUtil::DefaultTosTemplate());
    SetKeyComment("emu.registration.tos_text", "Markdown text of the server's Terms of Service. {{site_name}} is replaced with the server's branding title.");

    SetKeyValueIfNotSet("emu.registration.privacy_enabled", false);
    SetKeyComment("emu.registration.privacy_enabled", "If true, the Privacy Policy page (/privacy) is enabled and players must agree to it when registering.");

    SetKeyValueIfNotSet<int64_t>("emu.registration.privacy_version", 1);
    SetKeyComment("emu.registration.privacy_version", "Current Privacy Policy version. Increasing this number prompts existing signed-in players to re-accept.");

    SetKeyValueIfNotSet<std::string>("emu.registration.privacy_text", AuthUtil::DefaultPrivacyTemplate());
    SetKeyComment("emu.registration.privacy_text", "Markdown text of the server's Privacy Policy. {{site_name}} is replaced with the server's branding title.");

    SetKeyValueIfNotSet("emu.registration.rules_enabled", false);
    SetKeyComment("emu.registration.rules_enabled", "If true, custom server rules / community guidelines are displayed on the registration page and must be accepted.");

    SetKeyValueIfNotSet<std::string>("emu.registration.rules_text", AuthUtil::DefaultRulesTemplate());
    SetKeyComment("emu.registration.rules_text", "Markdown text of the custom server rules shown during registration when emu.registration.rules_enabled is true.");

    SetKeyValueIfNotSet<int64_t>("emu.invites.max_unused", 3);
    SetKeyComment("emu.invites.max_unused", "How many unused invite keys a player can have at once. Staff with emu.permissions.invites.manage have no limit.");

    SetKeyValueIfNotSet<int64_t>("emu.invites.min_account_age_days", 7);
    SetKeyComment("emu.invites.min_account_age_days", "How many days old a player's account has to be before they can make invite keys.");

    SetKeyValueIfNotSet<int64_t>("emu.invites.expire_days", 14);
    SetKeyComment("emu.invites.expire_days", "How many days a player's invite key works for. 0 means it never expires.");

    SetKeyValueIfNotSet("emu.auth.password_based", true);
    SetKeyComment("emu.auth.password_based", "If true, enables password-based authentication. If set to false, then the only way the user will be allowed to login is if they use OAuth2 based services.");

    SetKeyValueIfNotSet("emu.auth.allow_accounts_from_all_mounted_databases", false);
    SetKeyComment("emu.auth.allow_accounts_from_all_mounted_databases", "If true, allows users in any mounted database to be logged into. This is a security risk if enabled because you could import databases from others and they'd be able to login to your server with admin permissions.");

    SetKeyValueIfNotSet("emu.auth.enable_login_filter", false);
    SetKeyComment("emu.auth.enable_login_filter", "Makes it so that any users who are blacklisted or not whitelisted will not be able to log in.");

    SetKeyValueIfNotSet("emu.auth.login_filter_type", "whitelist");
    SetKeyComment("emu.auth.login_filter_type", "This setting only applies if enable_login_filter is set to true. You can set this to either \"blacklist\" or \"whitelist\"");

    SetKeyValueIfNotSet("emu.auth.enable_custom_pfp", false);
    SetKeyComment("emu.auth.enable_custom_pfp", "Lets players upload a profile picture from their account settings. Their picture, or a plain placeholder until they upload one, is then shown wherever their avatar headshot or thumbnail would be, on the website and in games.");

    SetKeyValueIfNotSet("emu.auth.allow_guests", false);
    SetKeyComment("emu.auth.allow_guests", "Only applies when emu.auth.enabled is true. If enabled, players who are not logged in may still join as a Guest instead of being turned away. If disabled, joining requires a logged-in account.");

    SetKeyValueIfNotSet<int64_t>("emu.auth.ticket_ttl", 120);
    SetKeyComment("emu.auth.ticket_ttl", "How long, in seconds, a one-time game-join authentication ticket remains valid before it expires. The game server must redeem it within this window.");

    SetKeyValueIfNotSet<int64_t>("emu.auth.session_ttl_days", 30);
    SetKeyComment("emu.auth.session_ttl_days", "How long, in days, a login session stays valid while idle before the user must sign in again. Each use of a session refreshes this window. Set to 0 to never expire sessions.");

    SetKeyValueIfNotSet<int64_t>("emu.ranks.owner_user_id", 0);
    SetKeyComment("emu.ranks.owner_user_id", "The user id treated as rank 255 no matter what their User.Rank column says. This is the way back in if a rank edit locks you out of your own control panel, and the way to grant yourself the first rank on a fresh server. Set to 0 to disable.");

    SetKeyValueIfNotSet<int64_t>("emu.ranks.default_rank", kUserRankMember);
    SetKeyComment("emu.ranks.default_rank", "The rank number given to accounts created through the website's registration form. Accounts with no rank set at all are also treated as this rank.");

    SetKeyValueIfNotSet("emu.motd", "<h1>Welcome</h1><p>Welcome to my " NOOBWARRIOR_BRAND " server.</p><h2>Rules</h2><p>The operator of this server has not set any rules. However, don't take this as an opportunity to be a jackass and instead have some common courtesy.</p>");

    SetKeyValueIfNotSet("emu.autostart", true);
    SetKeyComment("emu.autostart", "If false, the server emulator does not start on launch.");

    SetKeyValueIfNotSet("emu.auto_download_engines", true);
    SetKeyComment("emu.auto_download_engines", "If enabled, players joining this server's game servers can automatically download a matching Roblox engine from here when they do not have one installed.");

    SetKeyValueIfNotSet<uint16_t>("emu.http_port", 8080);
    SetKeyComment("emu.http_port", "The port that the HTTP server emulator should listen on.");

    SetKeyValueIfNotSet<uint16_t>("emu.https_port", 53640);
    SetKeyComment("emu.https_port", "The port that the HTTPS server emulator should listen on.");

    SetKeyValueIfNotSet("emu.public_ip", "");
    SetKeyComment("emu.public_ip", "The public address that remote clients should use to reach your game servers (e.g. 108.17.63.2 or a domain name). Leave empty to auto-detect your WAN IP via an external service. Set this manually if you are behind NAT/port-forwarding, use a static address, or auto-detection picks the wrong interface.");

    SetKeyValueIfNotSet("emu.public_url", "");
    SetKeyComment("emu.public_url", "The public URL that master servers and remote clients should use to reach this server emulator's web/API server, e.g. https://emu.example.com (useful behind a reverse proxy or Cloudflare Tunnel). Leave empty to advertise your detected IP and emu.https_port.");

    SetKeyValueIfNotSet<std::string>("emu.hosting.connectivity", "auto");
    SetKeyComment("emu.hosting.connectivity", "Use auto, tunnel (master required), or direct (LAN or forwarded ports).");
    SetKeyValueIfNotSet<std::string>("emu.hosting.visibility", "friends");
    SetKeyComment("emu.hosting.visibility", "Room access: private (code), friends or public.");

    SetKeyValueIfNotSet<int>("emu.voice_turn.port", 3478);
    SetKeyComment("emu.voice_turn.port", "The public and local UDP port used by the built-in voice TURN relay. Forward this UDP port from your router to the host.");

    SetKeyValueIfNotSet<int>("emu.voice_turn.relay_port_begin", 49160);
    SetKeyValueIfNotSet<int>("emu.voice_turn.relay_port_end", 49200);
    SetKeyComment("emu.voice_turn.relay_port_begin", "The first UDP media relay port used by voice TURN allocations. Forward the complete configured range to the host.");
    SetKeyComment("emu.voice_turn.relay_port_end", "The last UDP media relay port used by voice TURN allocations. Forward the complete configured range to the host.");

    SetKeyValueIfNotSet<int>("emu.voice_turn.credential_ttl_seconds", 3600);
    SetKeyComment("emu.voice_turn.credential_ttl_seconds", "How long LocalRCC-issued TURN credentials remain valid. Active Players request replacements before expiry.");

    SetKeyValueIfNotSet<int>("emu.voice_turn.max_allocations", 64);
    SetKeyComment("emu.voice_turn.max_allocations", "Maximum simultaneous allocations accepted by the built-in voice TURN relay. Each Player can require both publishing and subscription allocations.");

    SetKeyValueIfNotSet("emu.asset_grab_mode", false);
    SetKeyComment("emu.asset_grab_mode", "If enabled, any asset that is retrieved from Roblox services will be downloaded and saved to a database of your choice. This requires emu.enable_roblox_proxy to be enabled.");

    SetKeyValueIfNotSet("emu.asset_grab_db", "");
    SetKeyComment("emu.asset_grab_db", "Where should the Asset Grab Mode save its assets to?");

    SetKeyValueIfNotSet("emu.video.transcode", true);
    SetKeyComment("emu.video.transcode", "Convert uploaded videos into a format the Roblox engine can play. Requires ffmpeg; if it is missing, videos are stored exactly as uploaded and will only play if they already happen to be readable.");

    SetKeyValueIfNotSet("emu.video.ffmpeg_path", "");
    SetKeyComment("emu.video.ffmpeg_path", "Path to the ffmpeg executable, or to the directory holding ffmpeg and ffprobe. Leave empty to look next to the program first and then on PATH.");

    SetKeyValueIfNotSet("emu.video.format", "auto");
    SetKeyComment("emu.video.format", "How videos are delivered to the engine. The stored asset is never modified; this only chooses what is served from it. \"auto\", the default, serves HLS: the first request for a video queues background segmenting and is answered with the stored file, and later requests get the segments once they are ready. \"mp4\" always serves the stored file, which needs no segment requests but cannot be seeked before it has downloaded.");

    SetKeyValueIfNotSet<int64_t>("emu.video.max_height", 720);
    SetKeyComment("emu.video.max_height", "Videos taller than this are scaled down. Set to 0 to keep the original resolution.");

    SetKeyValueIfNotSet<int64_t>("emu.video.bitrate_kbps", 2000);
    SetKeyComment("emu.video.bitrate_kbps", "Target video bitrate in kbit/s when re-encoding.");

    SetKeyValueIfNotSet<int64_t>("emu.video.audio_kbps", 128);
    SetKeyComment("emu.video.audio_kbps", "Target audio bitrate in kbit/s when re-encoding.");

    SetKeyValueIfNotSet<int64_t>("emu.video.segment_seconds", 6);
    SetKeyComment("emu.video.segment_seconds", "Target length of each HLS segment, in seconds. Shorter segments start playing sooner and seek more precisely, at the cost of more requests.");

    SetKeyValueIfNotSet("emu.video.allow_remux", true);
    SetKeyComment("emu.video.allow_remux", "If the uploaded video is already H.264 and small enough, repackage it without re-encoding. Much faster and lossless, but relies on the file being correctly described by its own headers.");

    sol::table proxies_tbl = mLua->create_table();
    SetKeyValueIfNotSet("emu.proxies", proxies_tbl);
    SetKeyComment("emu.proxies", "Any proxies in this list will be used as a fallback reverse proxy for API requests in case yours fail.");

    SetKeyValueIfNotSet("emu.enable_roblox_proxy", true);
    SetKeyComment("emu.enable_roblox_proxy", "Use the Roblox API as a fallback reverse proxy for API requests. Note that this requires the program to be logged in to your Roblox account in order for it to work.");

    SetKeyValueIfNotSet("emu.game_view_mode", "server");
    SetKeyComment("emu.game_view_mode", "This value can be set to three modes, \"server\", \"game\", and \"place\". If set to \"server\", it will display individual servers on the website. If set to \"game\", it will display an entire Roblox game containing all the servers being hosted for it and the places it contains; this is how Roblox does it for their website. If set to \"place\", individual places that belong to a universe will be shown; this is how Roblox did it before introducing the \"Universe\" system in 2014.");

    SetKeyValueIfNotSet("emu.connect_to_individual_place", true);

    sol::table banners_tbl = mLua->create_table();
    SetKeyValueIfNotSet("emu.banners", banners_tbl);

    // SetKeyValueIfNotSet("emu.banner.background_color", "#ff8000");
    // SetKeyValueIfNotSet("emu.banner.foreground_color", "#ffffff");
    // SetKeyValueIfNotSet("emu.banner.message", "");
    // SetKeyComment("emu.banner", "Customizes the banner that any visitor who connects to your website will see.");

    SetKeyValueIfNotSet("emu.homepage.guest_msg", "");
    SetKeyComment("emu.homepage.guest_msg", "Optional custom HTML shown on the signed-out homepage. Leave \"\" to use the built-in welcome page.");

    if (!GetKeyValue<sol::table>("emu.roles").has_value()) {
        sol::table roles_tbl = mLua->create_table();
        roles_tbl[1] = mLua->create_table();
        roles_tbl[1]["name"] = "Guest";
        roles_tbl[1]["rank"] = 0;

        roles_tbl[2] = mLua->create_table();
        roles_tbl[2]["name"] = "User";
        roles_tbl[2]["rank"] = 1;

        roles_tbl[3] = mLua->create_table();
        roles_tbl[3]["name"] = "Moderator";
        roles_tbl[3]["rank"] = 100;

        roles_tbl[4] = mLua->create_table();
        roles_tbl[4]["name"] = "Administrator";
        roles_tbl[4]["rank"] = 200;

        roles_tbl[5] = mLua->create_table();
        roles_tbl[5]["name"] = "Operator";
        roles_tbl[5]["rank"] = 255;
        SetKeyValue("emu.roles", roles_tbl);
    }
    SetKeyComment("emu.roles", "The ranks that exist on this server, as a list of { name = \"...\", rank = 0-255 } entries. Ranks must be unique; higher means more privileged. Rank 0 is whoever has no account at all, including guests. Rank 255 can always do everything, so a misconfigured emu.permissions cannot lock you out.");

    SetKeyValueIfNotSet("emu.permissions.ugc.catalog.clothing", 100);
    SetKeyComment("emu.permissions.ugc.catalog.clothing", "What rank is able to upload clothing to the website?");

    SetKeyValueIfNotSet("emu.permissions.ugc.catalog.accessories", 100);
    SetKeyComment("emu.permissions.ugc.catalog.accessories", "What rank is able to upload accessories to the website?");

    SetKeyValueIfNotSet("emu.permissions.ugc.catalog.heads", 100);
    SetKeyComment("emu.permissions.ugc.catalog.heads", "What rank is able to upload heads to the website?");

    SetKeyValueIfNotSet("emu.permissions.ugc.catalog.bundles", 100);
    SetKeyComment("emu.permissions.ugc.catalog.bundles", "What rank is able to upload bundles to the website?");

    SetKeyValueIfNotSet("emu.permissions.ugc.catalog.animations", 100);
    SetKeyComment("emu.permissions.ugc.catalog.animations", "What rank is able to upload avatar animations to the website?");

    SetKeyValueIfNotSet("emu.permissions.ugc.catalog.emotes", 100);
    SetKeyComment("emu.permissions.ugc.catalog.emotes", "What rank is able to upload emotes to the website?");

    SetKeyValueIfNotSet("emu.permissions.ugc.catalog.other", 100);
    SetKeyComment("emu.permissions.ugc.catalog.other", "Anything not listed in the emu.permissions.ugc.catalog list goes here.");

    SetKeyValueIfNotSet("emu.permissions.ugc.dev.games", 100);
    SetKeyComment("emu.permissions.ugc.dev.games", "What rank is able to upload games to the website? This includes universes and places.");

    SetKeyValueIfNotSet("emu.permissions.ugc.dev.badges", 1);
    SetKeyComment("emu.permissions.ugc.dev.badges", "What rank is able to upload badges to the website?");

    SetKeyValueIfNotSet("emu.permissions.ugc.dev.passes", 1);
    SetKeyComment("emu.permissions.ugc.dev.passes", "What rank is able to upload gamepasses to the website?");

    SetKeyValueIfNotSet("emu.permissions.ugc.dev.models", 100);
    SetKeyComment("emu.permissions.ugc.dev.models", "What rank is able to upload models to the website?");

    SetKeyValueIfNotSet("emu.permissions.ugc.dev.decals", 100);
    SetKeyComment("emu.permissions.ugc.dev.decals", "What rank is able to upload decals to the website?");

    SetKeyValueIfNotSet("emu.permissions.ugc.dev.video", 100);
    SetKeyComment("emu.permissions.ugc.dev.video", "What rank is able to upload video to the website?");

    SetKeyValueIfNotSet("emu.permissions.ugc.dev.plugins", 100);
    SetKeyComment("emu.permissions.ugc.dev.plugins", "What rank is able to upload plugins to the website?");

    SetKeyValueIfNotSet("emu.permissions.ugc.dev.audio", 100);
    SetKeyComment("emu.permissions.ugc.dev.audio", "What rank is able to upload audio to the website?");

    SetKeyValueIfNotSet("emu.permissions.ugc.dev.animations", 100);
    SetKeyComment("emu.permissions.ugc.dev.animations", "What rank is able to upload game animations to the website?");

    SetKeyValueIfNotSet("emu.permissions.ugc.dev.meshes", 100);
    SetKeyComment("emu.permissions.ugc.dev.meshes", "What rank is able to upload meshes to the website?");

    SetKeyValueIfNotSet("emu.permissions.ugc.dev.other", 100);
    SetKeyComment("emu.permissions.ugc.dev.other", "Anything not listed in the emu.permissions.ugc.dev list goes here.");

    SetKeyValueIfNotSet("emu.permissions.access.home", 1);
    SetKeyComment("emu.permissions.access.servers", "What rank is able to access the Home page on the website?");

    SetKeyValueIfNotSet("emu.permissions.access.servers", 1);
    SetKeyComment("emu.permissions.access.servers", "What rank is able to access the Servers page on the website?");

    SetKeyValueIfNotSet("emu.permissions.access.library", 1);

    SetKeyValueIfNotSet("emu.permissions.access.control_panel", 100);

    SetKeyValueIfNotSet("emu.permissions.remote_start_server", 1);
    SetKeyComment("emu.permissions.remote_start_server", "What rank is able to remotely start game servers? Remotely starting game servers means being able to click \"Play\" on a game and having a server automatically launch for you if none exists.");

    SetKeyValueIfNotSet("emu.servers.on_demand", false);
    SetKeyComment("emu.servers.on_demand", "If enabled, joining a game that has no running server starts one, as long as the player's rank meets emu.permissions.remote_start_server. Players who aren't signed in count as guests. Only games in your mounted databases can be started.");

    SetKeyValueIfNotSet<int64_t>("emu.servers.max_running", 4);
    SetKeyComment("emu.servers.max_running", "The most game servers that may run at once before players stop being able to start new ones.");

    SetKeyValueIfNotSet<int64_t>("emu.servers.start_cooldown", 5);
    SetKeyComment("emu.servers.start_cooldown", "How many seconds a player must wait after starting a server before they can start another.");

    SetKeyValueIfNotSet<int64_t>("emu.servers.idle_shutdown_secs", 30);
    SetKeyComment("emu.servers.idle_shutdown_secs", "How many seconds a game server started on demand may sit empty before it is stopped. 0 keeps them running. Servers you start yourself are never stopped.");

    SetKeyValueIfNotSet<int64_t>("workshop.solo_cache_max_mb", 4096);
    SetKeyComment("workshop.solo_cache_max_mb", "How much disk space the Play Solo workshop cache under cache/workshop_solo may use before the least recently used games are deleted.");

    SetKeyValueIfNotSet("workshop.volunteer_preference", "verified_first");
    SetKeyComment("workshop.volunteer_preference", "Which workshop volunteer hosts Play should prefer: \"verified_first\", \"verified_only\" or \"any\".");

    SetKeyValueIfNotSet("emu.volunteer.enabled", false);
    SetKeyComment("emu.volunteer.enabled", "Host workshop games on demand for other players. Off by default: only turn this on if you understand that games downloaded from a master server will run on this computer.");

    sol::table volunteerMasters = mLua->create_table();
    SetKeyValueIfNotSet("emu.volunteer.masters", volunteerMasters);
    SetKeyComment("emu.volunteer.masters", "Master server base URLs this emulator accepts volunteer jobs from, e.g. { \"https://master.example.com\" }. Jobs are never accepted from a master not in this list.");

    SetKeyValueIfNotSet("emu.volunteer.trust_mode", "master_only");
    SetKeyComment("emu.volunteer.trust_mode", "Which workshop games may be hosted: \"master_only\" (uploaded to a listed master), \"verified_only\" (admin-approved hashes), or \"federated\" (any non-banned master the listed master federates with).");

    sol::table volunteerUploaders = mLua->create_table();
    SetKeyValueIfNotSet("emu.volunteer.allowed_uploaders", volunteerUploaders);
    SetKeyComment("emu.volunteer.allowed_uploaders", "Optional list of user@domain handles whose workshop games may be hosted. Empty means any uploader the trust mode allows.");

    SetKeyValueIfNotSet<int64_t>("emu.volunteer.max_concurrent_servers", 2);
    SetKeyComment("emu.volunteer.max_concurrent_servers", "The most workshop game servers this emulator will run for volunteer jobs at once.");

    SetKeyValueIfNotSet<int64_t>("emu.volunteer.max_db_size_mb", 512);
    SetKeyComment("emu.volunteer.max_db_size_mb", "Refuse volunteer jobs whose .nwdb is larger than this many megabytes.");

    SetKeyValueIfNotSet<int64_t>("emu.volunteer.cache_max_mb", 4096);
    SetKeyComment("emu.volunteer.cache_max_mb", "How much disk space downloaded volunteer .nwdb files under cache/volunteer may use before the least recently used ones are deleted.");

    SetKeyValueIfNotSet<int64_t>("emu.volunteer.idle_shutdown_secs", 180);
    SetKeyComment("emu.volunteer.idle_shutdown_secs", "Stop and unmount a volunteer game server after it has had no players for this many seconds.");

    SetKeyValueIfNotSet("emu.volunteer.region", "");
    SetKeyComment("emu.volunteer.region", "Optional region tag this emulator reports to the master server, such as \"us-east\" or \"eu-west\".");

    SetKeyValueIfNotSet("emu.permissions.volunteer.verified", 200);
    SetKeyComment("emu.permissions.volunteer.verified", "What rank on a master server is marked as a verified workshop volunteer host.");

    SetKeyValueIfNotSet("emu.servers.headless", true);
    SetKeyComment("emu.servers.headless", "If enabled, game servers run by Studio (Local RCC) or RCCService are started hidden, and Studio servers also without graphics where the Studio build allows it. Each one gets a server status window in noobWarrior instead, with its output, players and a command bar that runs Luau on the server. Turn this off to show the engine's own window as before.");

    SetKeyValueIfNotSet("emu.permissions.connect_to_server", 0);
    SetKeyComment("emu.permissions.connect_to_server", "What rank is able to connect to your server? By default, this is set to \"guest\" for convenience reasons.");

    SetKeyValueIfNotSet("emu.permissions.ban", 100);
    SetKeyComment("emu.permissions.ban", "What rank is able to ban and unban users? Only rank 255 can ban someone at or above their own rank.");

    SetKeyValueIfNotSet("emu.permissions.emergency", 100);
    SetKeyComment("emu.permissions.emergency", "What rank is able to use the control panel's Emergency page: lock the websites down, pause sign-ups, take down posts, purge accounts and sign everyone out? Staff at this rank also keep full access during a lockdown.");

    SetKeyValueIfNotSet("emu.permissions.report", 1);
    SetKeyComment("emu.permissions.report", "What rank is able to report forum posts and other users to moderators?");

    SetKeyValueIfNotSet("emu.permissions.users.rank", 200);
    SetKeyComment("emu.permissions.users.rank", "What rank is able to change other users' ranks? Only rank 255 can change the rank of someone at or above their own rank, or give out a rank at or above their own.");

    SetKeyValueIfNotSet("emu.permissions.users.password", 200);
    SetKeyComment("emu.permissions.users.password", "What rank is able to reset other users' passwords from the control panel's Users page: give them a random one, a blank one, or none at all so they can't log in? Only rank 255 can do it to someone at or above their own rank.");

    SetKeyValueIfNotSet("emu.permissions.users.signout", 100);
    SetKeyComment("emu.permissions.users.signout", "What rank is able to sign another user out everywhere from the control panel's Users page?");

    SetKeyValueIfNotSet("emu.permissions.control_panel.status", 200);
    SetKeyComment("emu.permissions.control_panel.status", "What rank sees how busy the machine is on the control panel's Overview: uptime, CPU load, memory, disk space and engine processes?");

    SetKeyValueIfNotSet("emu.permissions.site.pages", 200);
    SetKeyComment("emu.permissions.site.pages", "What rank is able to use the control panel's Pages and Header sections: turn pages off, limit them to higher ranks and choose what the header shows?");

    SetKeyValueIfNotSet("emu.auth.allow_password_change", true);
    SetKeyComment("emu.auth.allow_password_change", "If true, players can change their own password from their Settings page.");

    SetKeyValueIfNotSet("emu.auth.password_change_email_confirm", true);
    SetKeyComment("emu.auth.password_change_email_confirm", "If true, a player who changes their password and has a confirmed email address gets a link by email, and the new password only takes effect once they open it. Ignored when the server can't send email, or the player has no confirmed address: then the change takes effect straight away.");

    SetKeyValueIfNotSet("emu.permissions.forums.post", 1);
    SetKeyComment("emu.permissions.forums.post", "What rank is able to create forum threads and reply to them?");

    SetKeyValueIfNotSet("emu.permissions.forums.moderate", 100);
    SetKeyComment("emu.permissions.forums.moderate", "What rank is able to edit or delete somebody else's forum post? Editing and deleting your own post only requires emu.permissions.forums.post.");

    SetKeyValueIfNotSet("emu.permissions.chat.use", 1);
    SetKeyComment("emu.permissions.chat.use", "What rank is able to use chat: direct messages with friends, group chats and chat rooms?");

    SetKeyValueIfNotSet("emu.permissions.chat.rooms", 200);
    SetKeyComment("emu.permissions.chat.rooms", "What rank is able to create, edit and close the chat rooms everyone can join?");

    SetKeyValueIfNotSet("emu.permissions.chat.moderate", 100);
    SetKeyComment("emu.permissions.chat.moderate", "What rank is able to read any conversation, including private ones, delete messages and mute people from chat? Every time a moderator opens a private conversation it is written to the audit log.");

    SetKeyValueIfNotSet("emu.chat.enabled", true);
    SetKeyComment("emu.chat.enabled", "If true, the website has live chat: direct messages with friends, group chats and chat rooms. Chats are not end-to-end encrypted and moderators can read them, which every conversation says.");

    SetKeyValueIfNotSet<int64_t>("emu.chat.retention_days", 0);
    SetKeyComment("emu.chat.retention_days", "Chat messages older than this many days are deleted, except ones somebody has reported. 0 keeps them forever.");

    SetKeyValueIfNotSet("emu.permissions.forums.structure", 200);
    SetKeyComment("emu.permissions.forums.structure", "What rank is able to create, rename and delete the forum categories and forums themselves?");

    SetKeyValueIfNotSet("emu.permissions.items.write", 200);
    SetKeyComment("emu.permissions.items.write", "What rank is able to add or edit items (assets, badges, universes, users and so on) in the mounted databases through the website's control panel?");

    SetKeyValueIfNotSet("emu.permissions.items.edit", 200);
    SetKeyComment("emu.permissions.items.edit", "What rank is able to open any item in the control panel's Items section and change or delete it: its details, prices, statistics, lists of assets or places, and an asset's files? Accounts can only be edited below your own rank, and never their rank or password.");

    SetKeyValueIfNotSet("emu.permissions.items.download", 200);
    SetKeyComment("emu.permissions.items.download", "What rank is able to download raw item and place files from the website?");

    SetKeyValueIfNotSet("emu.permissions.databases.download", 255);
    SetKeyComment("emu.permissions.databases.download", "What rank is able to download mounted database files from the control panel? The master database holds user accounts and login sessions, so this defaults to the highest rank.");

    SetKeyValueIfNotSet("emu.permissions.federation.manage", 200);
    SetKeyComment("emu.permissions.federation.manage", "What rank is able to add, ban or auto-accept federation peers on the master server? This decides which other servers yours will trust identities from, so it should stay high.");

    SetKeyValueIfNotSet("emu.permissions.workshop.moderate", 100);
    SetKeyComment("emu.permissions.workshop.moderate", "What rank is able to edit or delete somebody else's master server workshop upload?");

    SetKeyValueIfNotSet("emu.permissions.control_panel.execute", 255);
    SetKeyComment("emu.permissions.control_panel.execute", "What rank is able to use the control panel sections that run code or touch files on the machine hosting the server - Luau in the shell, the file system browser and the emergency controls? This is host access rather than game administration, so it defaults to the highest rank.");

    SetKeyValueIfNotSet("emu.permissions.invites.create", 1);
    SetKeyComment("emu.permissions.invites.create", "What rank is able to make invite keys for their friends, within the limits in emu.invites?");

    SetKeyValueIfNotSet("emu.permissions.invites.manage", 100);
    SetKeyComment("emu.permissions.invites.manage", "What rank is able to see the invite tree, make invite keys without limits, revoke anybody's keys and stop players inviting?");

    SetKeyValueIfNotSet("emu.permissions.shell", 200);
    SetKeyComment("emu.permissions.shell", "What rank is able to use the shell, over SSH or in the control panel? What they can run once they're in still depends on each command's own permission, like emu.permissions.control_panel.execute for Luau.");

    SetKeyValueIfNotSet("emu.permissions.control_panel.ranks", 255);
    SetKeyComment("emu.permissions.control_panel.ranks", "What rank is able to edit the rank list in emu.roles and the permissions in emu.permissions? Anybody with this can grant themselves anything, so it defaults to the highest rank.");

    SetKeyValueIfNotSet("emu.currency.enabled", false);
    SetKeyComment("emu.currency.enabled", "If this is enabled, users will have a visible Robux balance on the website and will be able to spend it.");

    SetKeyValueIfNotSet("emu.currency.enable_tix", true);
    SetKeyComment("emu.currency.enable_tix", "Enables the ability for people to spend Tickets, a freemium currency on Roblox that was removed in 2016.");

    SetKeyValueIfNotSet("emu.currency.make_everything_free", true);
    SetKeyComment("emu.currency.make_everything_free", "If this is enabled, everything on the website will be free regardless of the price it is set to. Note that disabling this and keeping the currency feature disabled will make no one be able to buy anything.");

    SetKeyValueIfNotSet("emu.currency.starting_robux", 0);
    SetKeyComment("emu.currency.starting_robux", "If this is set to a number above 0, any new registrars will receive the specified amount of Robux. This does not apply retroactively.");

    SetKeyValueIfNotSet("emu.currency.starting_tix", 0);
    SetKeyComment("emu.currency.starting_tix", "If this is set to a number above 0, any new registrars will receive the specified amount of Tix. This does not apply retroactively.");

    SetKeyValueIfNotSet("emu.currency.daily_robux", 0);
    SetKeyValueIfNotSet("emu.currency.daily_tix", 0);

    SetKeyValueIfNotSet<std::string>("emu.avatar.avatar_types", "both");
    SetKeyComment("emu.avatar.avatar_types", "Which kinds of avatar players may use: \"both\", \"R6\" or \"R15\". With only one, everybody is shown as that kind whatever they picked.");

    struct ScaleDefault { const char *name; double min, max; };
    for (const ScaleDefault &s : { ScaleDefault{"height", 0.90, 1.05}, ScaleDefault{"width", 0.70, 1.00}, ScaleDefault{"head", 0.95, 1.00},
                                   ScaleDefault{"proportion", 0.00, 1.00}, ScaleDefault{"body_type", 0.00, 1.00} }) {
        SetKeyValueIfNotSet(std::format("emu.avatar.scales.{}.min", s.name), s.min);
        SetKeyValueIfNotSet(std::format("emu.avatar.scales.{}.max", s.name), s.max);
    }
    SetKeyComment("emu.avatar.scales", "The smallest and largest each R15 body scale may be. Avatars saved outside these are brought back inside them.");

    SetKeyValueIfNotSet("emu.avatar.limits", mLua->create_table());
    SetKeyComment("emu.avatar.limits", "How many of each kind of item a player may wear at once, by snake_case asset type name, like { hat = 3, hair_accessory = 1 }. Types left out keep the default: 10 for hats and accessories, Roblox's limit for the rest. Classic clothing, faces, heads, body parts, animations and gear are always one each.");

    struct PresetDefault { const char *preset, *head, *torso, *arms, *legs; };
    for (const PresetDefault &p : { PresetDefault{"default", "Bright yellow", "Bright blue", "Bright yellow", "Br. yellowish green"},
                                    PresetDefault{"guest", "Institutional white", "Really black", "Institutional white", "Really black"} }) {
        const std::string base = std::format("emu.avatar.{}", p.preset);
        SetKeyValueIfNotSet<std::string>(base + ".avatar_type", "R6");
        SetKeyValueIfNotSet<std::string>(base + ".colors.head", p.head);
        SetKeyValueIfNotSet<std::string>(base + ".colors.torso", p.torso);
        SetKeyValueIfNotSet<std::string>(base + ".colors.left_arm", p.arms);
        SetKeyValueIfNotSet<std::string>(base + ".colors.right_arm", p.arms);
        SetKeyValueIfNotSet<std::string>(base + ".colors.left_leg", p.legs);
        SetKeyValueIfNotSet<std::string>(base + ".colors.right_leg", p.legs);
        SetKeyValueIfNotSet(base + ".items", mLua->create_table());
    }
    SetKeyComment("emu.avatar.default", "What an account looks like until its owner changes their avatar: avatar_type, BrickColor names for each body part in colors, and the asset ids it wears in items.");
    SetKeyComment("emu.avatar.guest", "What guests look like, in the same shape as emu.avatar.default.");

    {
        sol::table emotes = mLua->create_table();
        const std::tuple<int64_t, const char *> defaults[] = {
            {3576686446, "Hello"}, {3360686498, "Stadium"}, {3576823880, "Point2"}, {3576968026, "Shrug"},
        };
        int position = 1;
        for (const auto &[id, name] : defaults)
            emotes.add(mLua->create_table_with("position", position++, "asset_id", id, "name", name));
        SetKeyValueIfNotSet("emu.avatar.emotes", emotes);
    }
    SetKeyComment("emu.avatar.emotes", "The emotes every player has on their emote wheel, as { position = 1 to 8, asset_id, name }.");

    SetKeyValueIfNotSet("email.enabled", false);
    SetKeyComment("email.enabled", "If true, noobWarrior sends email through the SMTP server below: links that confirm a player's email address and links that reset a forgotten password.");

    SetKeyValueIfNotSet<std::string>("email.smtp.host", "");
    SetKeyComment("email.smtp.host", "The SMTP server to send through, like smtp.example.com.");

    SetKeyValueIfNotSet<int64_t>("email.smtp.port", 587);
    SetKeyComment("email.smtp.port", "Usually 587 for starttls and 465 for tls.");

    SetKeyValueIfNotSet<std::string>("email.smtp.security", "starttls");
    SetKeyComment("email.smtp.security", "\"starttls\" upgrades the connection to TLS before signing in, \"tls\" connects with TLS from the start, and \"none\" sends everything in the clear, which only makes sense for a server on this machine.");

    SetKeyValueIfNotSet<std::string>("email.smtp.username", "");
    SetKeyComment("email.smtp.username", "The name to sign in to the SMTP server with. Leave it empty if the server doesn't need one. The password is kept in the system keychain; email.smtp.password is only used when there isn't one.");

    SetKeyValueIfNotSet<std::string>("email.from.address", "");
    SetKeyComment("email.from.address", "The address emails come from. Many SMTP servers only accept an address that belongs to the account you sign in with.");

    SetKeyValueIfNotSet<std::string>("email.from.name", "");
    SetKeyComment("email.from.name", "The name emails come from. If it's empty, the site's title in emu.branding.title is used.");

    SetKeyValueIfNotSet<std::string>("email.link_url", "");
    SetKeyComment("email.link_url", "The address players visit the site at, like https://play.example.com. Links in emails start with it, and password resets are turned off until it is set.");

    SetKeyValueIfNotSet("android.gles", false);
    SetKeyComment("android.gles", "Render Android clients with OpenGL ES through ANGLE instead of Vulkan. Vulkan is used by default and OpenGL ES is used anyway when no Vulkan driver is available; turn this on if the game window stays black or renders incorrectly.");

    SetKeyValueIfNotSet("client.max_fps", 0);
    SetKeyComment("client.max_fps", "Frame rate limit served to every client through its settings (DFIntTaskSchedulerTargetFps), including old desktop builds that have no in-game frame rate option. 0 leaves each client's own limit alone and -1 removes the limit.");

    SetKeyValueIfNotSet("wine.exe", "wine");
    SetKeyValueIfNotSet("wine.prefix", "");
    return RegistryResponse::Success;
}
