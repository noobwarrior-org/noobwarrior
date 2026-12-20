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
// File: StudioEditHandler.cpp
// Started by: Hattozo
// Started on: 3/22/2025
// Description:
#include <NoobWarrior/HttpServer/Emulator/StudioEditHandler.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Paths.h>
#include <NoobWarrior/ScriptSigning.h>

#include <algorithm>
#include <cstring>
#include <string>

static constexpr const char* lol = R"(--rbxsig%DPs1HxWCagA8POZ7k2EDIlc1u8OjTRR+jAoomcPSQ7LxuX+lOXeqcWa5FiJnSJt5+L9jyuNdKcH7PFWUgCxQZKhYfHFQ5s+o2Q9KxCTsgZyIRgfSyPGMlo14P7j9uCvY1SmUJ8LWZKFYBaBaT82cTnm3wPLuuZPP9fnqYLgtfj0=%
-- Prepended to Edit.lua and Visit.lua and Studio.lua--

pcall(function() game:SetPlaceID(1818) end)

local message = Instance.new("Message")
message.Parent = workspace
message.archivable = false

pcall(function() game:GetService("ScriptInformationProvider"):SetAssetUrl("http://www.roblox.com/Asset/") end)
pcall(function() game:GetService("ContentProvider"):SetThreadPool(16) end)
pcall(function() game:GetService("InsertService"):SetFreeModelUrl("http://www.roblox.com/Game/Tools/InsertAsset.ashx?type=fm&q=%s&pg=%d&rs=%d") end) -- Used for free model search (insert tool)
pcall(function() game:GetService("InsertService"):SetFreeDecalUrl("http://www.roblox.com/Game/Tools/InsertAsset.ashx?type=fd&q=%s&pg=%d&rs=%d") end) -- Used for free decal search (insert tool)

pcall(function() settings().Diagnostics:LegacyScriptMode() end)

pcall(function() game:GetService("InsertService"):SetBaseSetsUrl("http://www.roblox.com/Game/Tools/InsertAsset.ashx?nsets=10&type=base") end)
pcall(function() game:GetService("InsertService"):SetUserSetsUrl("http://www.roblox.com/Game/Tools/InsertAsset.ashx?nsets=20&type=user&userid=%d") end)
pcall(function() game:GetService("InsertService"):SetCollectionUrl("http://www.roblox.com/Game/Tools/InsertAsset.ashx?sid=%d") end)
pcall(function() game:GetService("InsertService"):SetAssetUrl("http://www.roblox.com/Asset/?id=%d") end)
pcall(function() game:GetService("InsertService"):SetAssetVersionUrl("http://www.roblox.com/Asset/?assetversionid=%d") end)

pcall(function() game:GetService("SocialService"):SetFriendUrl("http://www.roblox.com/Game/LuaWebService/HandleSocialRequest.ashx?method=IsFriendsWith&playerid=%d&userid=%d") end)
pcall(function() game:GetService("SocialService"):SetBestFriendUrl("http://www.roblox.com/Game/LuaWebService/HandleSocialRequest.ashx?method=IsBestFriendsWith&playerid=%d&userid=%d") end)
pcall(function() game:GetService("SocialService"):SetGroupUrl("http://www.roblox.com/Game/LuaWebService/HandleSocialRequest.ashx?method=IsInGroup&playerid=%d&groupid=%d") end)
pcall(function() game:GetService("SocialService"):SetGroupRankUrl("http://www.roblox.com/Game/LuaWebService/HandleSocialRequest.ashx?method=GetGroupRank&playerid=%d&groupid=%d") end)
pcall(function() game:GetService("SocialService"):SetGroupRoleUrl("http://www.roblox.com/Game/LuaWebService/HandleSocialRequest.ashx?method=GetGroupRole&playerid=%d&groupid=%d") end)
pcall(function() game:GetService("GamePassService"):SetPlayerHasPassUrl("http://www.roblox.com/Game/GamePass/GamePassHandler.ashx?Action=HasPass&UserID=%d&PassID=%d") end)
pcall(function() game:GetService("MarketplaceService"):SetProductInfoUrl("https://api.roblox.com/marketplace/productinfo?assetId=%d") end)
pcall(function() game:GetService("MarketplaceService"):SetDevProductInfoUrl("https://api.roblox.com/marketplace/productDetails?productId=%d") end)
pcall(function() game:GetService("MarketplaceService"):SetPlayerOwnsAssetUrl("https://api.roblox.com/ownership/hasasset?userId=%d&assetId=%d") end)
pcall(function() game:SetCreatorID(0, Enum.CreatorType.User) end)

pcall(function() settings().Rendering.EnableFRM = true end)
pcall(function() settings()["Task Scheduler"].PriorityMethod = Enum.PriorityMethod.AccumulatedError end)

pcall(function() game:SetScreenshotInfo("") end)
pcall(function() game:SetVideoInfo("") end)

message.Text = "Loading Place. Please wait..."
coroutine.yield()
game:Load("http://www.roblox.com/Asset/?id=1818")

message.Parent = nil

game:GetService("ChangeHistoryService"):SetEnabled(true))";

static constexpr const char* kBaseplateTemplate = R"(local baseplate = Instance.new("Part")
baseplate.Name = "Baseplate"
baseplate.Anchored = true
baseplate.Locked = true
baseplate.FormFactor = Enum.FormFactor.Custom
baseplate.Size = Vector3.new(512, 20, 512)
baseplate.CFrame = CFrame.new(0, -10, 0)
baseplate.BrickColor = BrickColor.new("Dark stone grey")
pcall(function() baseplate.TopSurface = Enum.SurfaceType.Studs end)
baseplate.Parent = workspace
local spawn = Instance.new("SpawnLocation")
spawn.Anchored = true
spawn.Size = Vector3.new(12, 1, 12)
spawn.CFrame = CFrame.new(0, 0.5, 0)
spawn.Parent = workspace)";

static constexpr const char* kFlatTerrainTemplate = R"(pcall(function()
	workspace.Terrain:FillBlock(CFrame.new(0, -10, 0), Vector3.new(512, 20, 512), Enum.Material.Grass)
end)
local spawn = Instance.new("SpawnLocation")
spawn.Anchored = true
spawn.Size = Vector3.new(12, 1, 12)
spawn.CFrame = CFrame.new(0, 0.5, 0)
spawn.Parent = workspace)";

using namespace NoobWarrior;

StudioEditHandler::StudioEditHandler() {

}

void StudioEditHandler::OnRequest(evhttp_request *req, void *userdata) {
    std::string placeId = "1818";
    std::string template_;
    evkeyvalq query;
    if (Handler::ParseQuery(evhttp_request_get_uri(req), &query) == 0) {
        if (const char *val = evhttp_find_header(&query, "template"))
            template_ = val;
        const char *val = evhttp_find_header(&query, "PlaceID");
        if (val != nullptr && *val != 0 && std::all_of(val, val + strlen(val), [](char c) { return c >= '0' && c <= '9'; }))
            placeId = val;
        evhttp_clear_headers(&query);
    }

    std::string script = lol;
    std::string templateBuild;
    if (template_ == "baseplate")
        templateBuild = kBaseplateTemplate;
    else if (template_ == "flatterrain")
        templateBuild = kFlatTerrainTemplate;
    if (!templateBuild.empty()) {
        placeId = "0";
        const std::string load = "game:Load(\"http://www.roblox.com/Asset/?id=1818\")";
        if (size_t pos = script.find(load); pos != std::string::npos)
            script.replace(pos, load.size(), templateBuild);
    }
    for (size_t pos = 0; (pos = script.find("1818", pos)) != std::string::npos; pos += placeId.size())
        script.replace(pos, 4, placeId);

    mCore->Out("StudioEditHandler", "Sending edit script for place {}", placeId);
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "text/plain");
    evbuffer *reply = evbuffer_new();
    if (script.starts_with("--rbxsig%")) {
        const size_t end = script.find('%', 9);
        script = end == std::string::npos ? script : script.substr(end + 1);
    }
    while (!script.empty() && (script.front() == '\r' || script.front() == '\n'))
        script.erase(0, 1);
    script = ScriptSigning::Sign(mCore->GetUserDataDir() / NW_PATH_SSL, "\r\n" + script);
    evbuffer_add(reply, script.data(), script.size());
    evhttp_send_reply(req, 200, nullptr, reply);
    evbuffer_free(reply);
}
