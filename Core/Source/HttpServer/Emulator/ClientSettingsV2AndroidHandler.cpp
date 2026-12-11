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
// File: ClientSettingsV2AndroidHandler.cpp
// Started by: Hattozo
// Started on: 12/2/2026
// Description: The Android app asks for its flags compressed with a zstd
//              dictionary it ships inside the APK, naming that dictionary by
//              content hash in the URL. Serving the compressed form therefore
//              means compressing against the same file, which is extracted
//              beside the installed client; the plain route is the fallback the
//              app uses when the compressed one is unavailable.
#include <NoobWarrior/HttpServer/Emulator/ClientSettingsV2AndroidHandler.h>
#include <NoobWarrior/HttpServer/Emulator/ClientFrameRate.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Paths.h>
#include <NoobWarrior/HttpServer/Emulator/DesktopSettingsFrame.h>

#include <event2/buffer.h>
#include <event2/http.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "FFlagJson/AndroidApp.json.inc.cpp"

using namespace NoobWarrior;

namespace {

std::string LastPathSegment(const char *uri) {
    if (uri == nullptr)
        return {};
    std::string path = uri;
    if (const size_t query = path.find('?'); query != std::string::npos)
        path.erase(query);
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

// The dictionary name in the URL is a content hash, so it is only ever a file
// name; reject anything else rather than letting it walk the filesystem.
bool IsSafeDictionaryName(const std::string &name) {
    if (name.size() != 64 + 4 || !name.ends_with(".dcz"))
        return false;
    for (const char c : std::string_view(name).substr(0, 64)) {
        const bool allowed = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                             (c >= 'A' && c <= 'F');
        if (!allowed)
            return false;
    }
    return true;
}

std::optional<std::vector<char>> FindAndroidDictionary(Core *core, const std::string &name) {
    if (core == nullptr)
        return std::nullopt;

    std::error_code error;
    const std::filesystem::path enginesDir = core->GetUserDataDir() / NW_PATH_ENGINES;
    if (!std::filesystem::exists(enginesDir, error))
        return std::nullopt;

    for (const auto &entry : std::filesystem::directory_iterator(enginesDir, error)) {
        if (!entry.is_directory(error))
            continue;
        const std::filesystem::path path = entry.path() / "root" / "data" / "app" /
            "com.roblox.client" / "assets" / "android" / "shared_compression_dictionaries" / name;
        std::ifstream file(path, std::ios::binary);
        if (!file)
            continue;
        return std::vector<char>{std::istreambuf_iterator<char>(file),
                                 std::istreambuf_iterator<char>()};
    }
    return std::nullopt;
}

void SendBody(evhttp_request *req, const std::string &body, const char *contentType) {
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", contentType);
    evbuffer *reply = evbuffer_new();
    evbuffer_add(reply, body.data(), body.size());
    evhttp_send_reply(req, 200, nullptr, reply);
    evbuffer_free(reply);
}

}

ClientSettingsV2AndroidHandler::ClientSettingsV2AndroidHandler() {}

void ClientSettingsV2AndroidHandler::OnRequest(evhttp_request *req, void *userdata) {
    const char *uri = evhttp_request_get_uri(req);
    std::string settings = AndroidApp_json;
    if (ConfiguredMaxFps(mCore) != 0) {
        nlohmann::json parsed = nlohmann::json::parse(settings, nullptr, false);
        if (!parsed.is_discarded()) {
            ApplyFrameRateOverride(mCore, parsed);
            settings = parsed.dump();
        }
    }
    const std::string segment = LastPathSegment(uri);

    if (!segment.ends_with(".dcz")) {
        SendBody(req, settings, "application/json");
        return;
    }

    if (!IsSafeDictionaryName(segment)) {
        mCore->Out("ClientSettingsV2AndroidHandler", "Refusing dictionary name \"{}\"", segment);
        SendBody(req, settings, "application/json");
        return;
    }

    // The URL names the dictionary with a .dcz extension; on disk the APK ships
    // it as .dict under the same hash.
    const std::string name = segment.substr(0, segment.size() - 4) + ".dict";
    const std::optional<std::vector<char>> dictionary = FindAndroidDictionary(mCore, name);
    if (!dictionary) {
        mCore->Out("ClientSettingsV2AndroidHandler",
            "No Android compression dictionary \"{}\" beside an installed client; serving plain settings",
            name);
        SendBody(req, settings, "application/json");
        return;
    }

    const std::optional<std::string> compressed = CompressWithDictionary(settings, *dictionary);
    if (!compressed) {
        mCore->Out("ClientSettingsV2AndroidHandler", "Compressing the Android settings frame failed");
        SendBody(req, settings, "application/json");
        return;
    }

    mCore->Out("ClientSettingsV2AndroidHandler", "Served {} bytes compressed with \"{}\"",
        compressed->size(), name);
    SendBody(req, *compressed, "application/octet-stream");
}
