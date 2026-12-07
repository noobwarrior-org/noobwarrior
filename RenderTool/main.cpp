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
// File: main.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: noobwarrior-render: renders a place, model, mesh, asset or avatar to a PNG from the
//              command line, without starting Core.
#include <cpr/cpr.h>
#include <curl/curl.h>

#include <NoobWarrior/EmuDb/EmuDb.h>
#include <NoobWarrior/Render/Renderer.h>

#include "../Core/Source/algorithm/gzip.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

using namespace NoobWarrior;
using namespace NoobWarrior::Render;

namespace {
std::optional<Bytes> ReadFile(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return std::nullopt;
    return Bytes(std::istreambuf_iterator<char>(in), {});
}

class ToolAssetSource : public AssetSource {
public:
    std::vector<std::unique_ptr<EmuDb>> Databases;
    std::vector<std::filesystem::path> AssetDirs;
    std::filesystem::path ContentDir;
    bool Verbose {false};
    bool UseProxy {false};
    std::string ProxyCookie;
    std::unique_ptr<cpr::Session> Session;

    std::optional<Bytes> FetchAsset(int64_t id) override {
        auto found = Lookup(id);
        if ((!found || found->empty()) && UseProxy && id > 0) {
            if (!Session) {
                Session = std::make_unique<cpr::Session>();
                Session->SetUserAgent(cpr::UserAgent {"Roblox/WinINet"});
                Session->SetTimeout(cpr::Timeout {10000});
                curl_easy_setopt(Session->GetCurlHolder()->handle, CURLOPT_SSL_OPTIONS, (long)CURLSSLOPT_NATIVE_CA);
            }
            Session->SetUrl(cpr::Url {"https://assetdelivery.roblox.com/v1/asset/?id=" + std::to_string(id)});
            cpr::Header hdr;
            if (!ProxyCookie.empty())
                hdr["Cookie"] = ".ROBLOSECURITY=" + ProxyCookie + ";";
            Session->SetHeader(hdr);
            cpr::Response resp = Session->Get();
            if (resp.error.code == cpr::ErrorCode::OK && resp.status_code == 200 && !resp.text.empty()) {
                Bytes data(resp.text.begin(), resp.text.end());
                GunzipIfNeeded(data);
                found = std::move(data);
            }
        }
        if (Verbose)
            std::cerr << "fetch " << id << ": " << (found ? std::to_string(found->size()) + " bytes" : std::string("missing")) << "\n";
        return found;
    }

    std::optional<Bytes> Lookup(int64_t id) {
        for (const auto &dir : AssetDirs) {
            if (auto b = ReadFile(dir / std::to_string(id)))
                return b;
            std::error_code ec;
            for (const auto &entry : std::filesystem::directory_iterator(dir, ec))
                if (entry.path().stem() == std::to_string(id))
                    if (auto b = ReadFile(entry.path()))
                        return b;
        }
        for (const auto &db : Databases) {
            Bytes data;
            if (db->RetrieveDecodedAssetData(id, 0, &data) == SqlDb::Response::Success && !data.empty())
                return data;
        }
        return std::nullopt;
    }

    std::optional<Bytes> FetchEngineContent(const std::string &path) override {
        if (ContentDir.empty() || path.find("..") != std::string::npos)
            return std::nullopt;
        if (path.starts_with("PlatformContent/"))
            return ReadFile(ContentDir.parent_path() / path);
        return ReadFile(ContentDir / path);
    }
};

int Usage() {
    std::cerr <<
        "usage: noobwarrior-render [options] <input> <output.png>\n"
        "  <input>               a .rbxl/.rbxlx/.rbxm/.rbxmx/.mesh file, asset:<id>, or avatar[:<json file>]\n"
        "  --size WxH            output size (default 420x420)\n"
        "  --ss N                supersampling factor 1-4 (default 2)\n"
        "  --backend NAME        auto, software or opengl (default auto)\n"
        "  --content DIR         engine content folder for rbxasset:// (e.g. <engine>/content)\n"
        "  --db FILE             a .nwdb to load assets from (repeatable)\n"
        "  --assets DIR          a folder of assets named by id (repeatable)\n"
        "  --camera MODE         thumbnail or saved (default thumbnail)\n"
        "  --view VIEW           full or headshot, for avatars (default full)\n"
        "  --transparent/--opaque  force the background\n"
        "  --r15                 render the avatar as R15\n";
    return 2;
}
}

int main(int argc, char **argv) {
    RenderOptions options;
    BackendType backendType = BackendType::Auto;
    ToolAssetSource source;
    AvatarView view = AvatarView::FullBody;
    bool r15 = false;
    std::vector<std::string> positional;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : std::string(); };
        if (arg == "--size") {
            const std::string v = next();
            if (std::sscanf(v.c_str(), "%dx%d", &options.Width, &options.Height) != 2)
                return Usage();
        } else if (arg == "--ss") {
            options.Supersample = std::atoi(next().c_str());
        } else if (arg == "--backend") {
            backendType = ParseBackendType(next());
        } else if (arg == "--content") {
            source.ContentDir = next();
        } else if (arg == "--db") {
            auto db = std::make_unique<EmuDb>(next(), true, SqlDb::OpenMode::ReadOnly);
            if (db->Fail()) {
                std::cerr << "could not open database\n";
                return 1;
            }
            source.Databases.push_back(std::move(db));
        } else if (arg == "--assets") {
            source.AssetDirs.push_back(next());
        } else if (arg == "--camera") {
            options.Camera = next() == "saved" ? CameraMode::Saved : CameraMode::Thumbnail;
        } else if (arg == "--view") {
            view = next() == "headshot" ? AvatarView::Headshot : AvatarView::FullBody;
        } else if (arg == "--transparent") {
            options.TransparentBackground = true;
        } else if (arg == "--opaque") {
            options.TransparentBackground = false;
        } else if (arg == "--verbose") {
            source.Verbose = true;
        } else if (arg == "--proxy") {
            source.UseProxy = true;
        } else if (arg == "--cookie") {
            source.ProxyCookie = next();
        } else if (arg == "--r15") {
            r15 = true;
        } else if (arg.starts_with("--")) {
            return Usage();
        } else {
            positional.push_back(arg);
        }
    }
    if (positional.size() != 2)
        return Usage();

    // Decodes any image the renderer can read (including .dds) to PNG, for inspecting textures.
    if (positional[0].starts_with("image:")) {
        auto bytes = ReadFile(positional[0].substr(6));
        const Image img = bytes ? Image::Decode(*bytes) : Image();
        if (img.Empty()) {
            std::cerr << "could not decode image\n";
            return 1;
        }
        const Bytes png = img.EncodePng();
        std::ofstream(positional[1], std::ios::binary).write(reinterpret_cast<const char *>(png.data()), static_cast<std::streamsize>(png.size()));
        std::cerr << "decoded " << img.Width << "x" << img.Height << "\n";
        return 0;
    }

    std::string error;
    std::unique_ptr<Backend> backend = CreateBackend(backendType, &error);
    if (!backend) {
        std::cerr << "no backend: " << error << "\n";
        return 1;
    }
    std::cerr << "backend: " << backend->Describe() << "\n";

    const auto start = std::chrono::steady_clock::now();
    const std::string &input = positional[0];
    RenderResult result;
    if (input.starts_with("asset:")) {
        result = RenderAsset(*backend, std::strtoll(input.c_str() + 6, nullptr, 10), source, options);
    } else if (input == "avatar" || input.starts_with("avatar:")) {
        AvatarDescription avatar;
        if (input.size() > 7) {
            auto bytes = ReadFile(input.substr(7));
            const nlohmann::json j = bytes ? nlohmann::json::parse(bytes->begin(), bytes->end(), nullptr, false) : nlohmann::json();
            avatar = j.contains("assetAndAssetTypeIds") || j.contains("bodyColor3s") ? AvatarDescription::FromAvatarFetchJson(j)
                                                                                      : AvatarDescription::FromEditorJson(j);
        }
        if (r15)
            avatar.Rig = AvatarDescription::RigType::R15;
        result = RenderAvatar(*backend, avatar, view, source, options);
    } else {
        auto bytes = ReadFile(input);
        if (!bytes) {
            std::cerr << "could not read " << input << "\n";
            return 1;
        }
        result = RenderFile(*backend, *bytes, source, options);
    }
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();

    for (const std::string &m : result.Missing)
        std::cerr << "missing: " << m << "\n";
    if (!result.Ok) {
        std::cerr << "render failed: " << result.Error << "\n";
        return 1;
    }
    const Bytes png = result.Picture.EncodePng();
    std::ofstream out(positional[1], std::ios::binary);
    out.write(reinterpret_cast<const char *>(png.data()), static_cast<std::streamsize>(png.size()));
    std::cerr << "rendered " << result.Picture.Width << "x" << result.Picture.Height << " in " << ms << " ms\n";
    return out ? 0 : 1;
}
