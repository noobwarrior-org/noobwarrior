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
// File: ThumbnailHandler.cpp
// Started by: Hattozo
// Started on: 6/6/2026
// Description: Serves the modern thumbnails batch API (POST /v1/batch) by handing back a "Completed"
//              entry per request whose imageUrl points at this server's /emu-thumbnail image endpoint.
//              Thumbnail types retain their Roblox meaning: GameThumbnail is a place carousel image,
//              GameIcon is a universe icon, and asset/user/group thumbnails use their own item records.
#include <NoobWarrior/HttpServer/Emulator/ThumbnailHandler.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>
#include <NoobWarrior/EmuDb/EmuDb.h>

#include <nlohmann/json.hpp>

#include "../../algorithm/gzip.h"

#include <cctype>
#include <cstdlib>
#include <string>
#include <utility>
#include <zlib.h>

using namespace NoobWarrior;

static std::string GetQueryParam(const char* uri, const char* key) {
    std::string out;
    if (uri == nullptr) return out;
    evkeyvalq query;
    if (Handler::ParseQuery(uri, &query) == 0) {
        if (const char* val = evhttp_find_header(&query, key))
            out = val;
        evhttp_clear_headers(&query);
    }
    return out;
}

static std::string NormalizeThumbnailType(std::string type) {
    for (char &c : type)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return type;
}

static std::vector<unsigned char> RetrieveThumbnail(EmuDbManager *dbm, std::string type, int64_t id) {
    type = NormalizeThumbnailType(std::move(type));

    // These two identifiers are deliberately different. CoreScripts requests GameThumbnail with a
    // place id for its 768x432 loading backdrop, but GameIcon with a universe id for the square tile.
    if (type == "gamethumbnail")
        return dbm->RetrievePlaceThumbnailData(id);
    if (type == "gameicon") {
        // PlaceUniverseHandler intentionally uses place==universe as a compatibility fallback when a
        // standalone place has no Universe row. Preserve its icon in that case instead of returning
        // the unknown-universe placeholder.
        const std::optional<int64_t> startPlaceId = dbm->GetStartPlaceIdForUniverse(id);
        return dbm->RetrieveImageData(ItemType::Asset,
            startPlaceId.has_value() && startPlaceId.value() > 0 ? startPlaceId.value() : id);
    }

    if (type.find("headshot") != std::string::npos || type.find("bust") != std::string::npos)
        return dbm->RetrieveUserHeadshotData(id);
    if (type.find("avatar") != std::string::npos)
        return dbm->RetrieveImageData(ItemType::User, id);
    if (type == "groupicon")
        return dbm->RetrieveImageData(ItemType::Group, id);
    if (type == "badgeicon")
        return dbm->RetrieveImageData(ItemType::Badge, id);
    if (type == "bundlethumbnail")
        return dbm->RetrieveImageData(ItemType::Bundle, id);
    if (type == "outfit")
        return dbm->RetrieveImageData(ItemType::Outfit, id);
    if (type == "gamepass")
        return dbm->RetrieveImageData(ItemType::Pass, id);
    if (type == "developerproduct")
        return dbm->RetrieveImageData(ItemType::DevProduct, id);
    return dbm->RetrieveImageData(ItemType::Asset, id);
}

static bool IsUserPictureType(const std::string &normalizedType) {
    return normalizedType.find("headshot") != std::string::npos || normalizedType.find("bust") != std::string::npos
        || normalizedType.find("avatar") != std::string::npos;
}

static void AppendPngChunk(std::vector<unsigned char> &png, const char *type, const std::vector<unsigned char> &data) {
    auto be32 = [&](uint32_t v) {
        for (int shift = 24; shift >= 0; shift -= 8)
            png.push_back(static_cast<unsigned char>(v >> shift));
    };
    be32(static_cast<uint32_t>(data.size()));
    const size_t typeAt = png.size();
    png.insert(png.end(), type, type + 4);
    png.insert(png.end(), data.begin(), data.end());
    be32(static_cast<uint32_t>(crc32(0, png.data() + typeAt, static_cast<uInt>(png.size() - typeAt))));
}

// A grey head-and-shoulders silhouette for accounts that haven't uploaded a profile picture yet, drawn
// here because Core has no image files of its own to serve.
static const std::vector<unsigned char> &PlaceholderPicture() {
    static const std::vector<unsigned char> png = [] {
        constexpr int size = 150;
        std::vector<unsigned char> raw;
        raw.reserve((size * 3 + 1) * size);
        for (int y = 0; y < size; ++y) {
            raw.push_back(0);
            for (int x = 0; x < size; ++x) {
                const double hx = x - 75.0, hy = y - 58.0;
                const double bx = (x - 75.0) / 56.0, by = (y - 152.0) / 58.0;
                const bool figure = hx * hx + hy * hy <= 29.0 * 29.0 || bx * bx + by * by <= 1.0;
                const unsigned char shade = figure ? 0xA2 : 0xD9;
                raw.insert(raw.end(), { shade, static_cast<unsigned char>(shade + 2), static_cast<unsigned char>(shade + 6) });
            }
        }
        uLongf packedSize = compressBound(static_cast<uLong>(raw.size()));
        std::vector<unsigned char> packed(packedSize);
        compress2(packed.data(), &packedSize, raw.data(), static_cast<uLong>(raw.size()), Z_BEST_COMPRESSION);
        packed.resize(packedSize);

        std::vector<unsigned char> out = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
        AppendPngChunk(out, "IHDR", { 0, 0, 0, size, 0, 0, 0, size, 8, 2, 0, 0, 0 });
        AppendPngChunk(out, "IDAT", packed);
        AppendPngChunk(out, "IEND", {});
        return out;
    }();
    return png;
}

ThumbnailHandler::ThumbnailHandler(EmuDbManager *dbm) : mEmuDbManager(dbm) {}

void ThumbnailHandler::OnRequest(evhttp_request *req, void *userdata) {
    const char* uri = evhttp_request_get_uri(req);
    std::string path = uri ? uri : "";
    if (auto q = path.find('?'); q != std::string::npos)
        path.resize(q);

    if (path.find("emu-thumbnail") != std::string::npos)
        ServeImage(req);
    else
        ServeBatch(req);
}

void ThumbnailHandler::ServeBatch(evhttp_request *req) {
    // The request body is a JSON array of { requestId, targetId, type, size, format, ... }.
    std::string bodyStr;
    if (evbuffer* in = evhttp_request_get_input_buffer(req)) {
        size_t len = evbuffer_get_length(in);
        bodyStr.resize(len);
        if (len > 0)
            evbuffer_copyout(in, bodyStr.data(), len);
    }

    GunzipIfNeeded(bodyStr);

    nlohmann::json requests = nlohmann::json::parse(bodyStr, nullptr, false);

    nlohmann::json data = nlohmann::json::array();
    if (requests.is_array()) {
        for (const auto& r : requests) {
            std::string requestId = r.value("requestId", std::string());
            std::string type = r.value("type", std::string("Asset"));

            int64_t targetId = 0;
            if (auto it = r.find("targetId"); it != r.end()) {
                if (it->is_number_integer()) targetId = it->get<int64_t>();
                else if (it->is_string()) targetId = strtoll(it->get<std::string>().c_str(), nullptr, 10);
            }

            // Point at a real thumbnail CDN host (the connect-hook redirects it back to us). Studio's
            // image fetcher appears to only accept thumbnail urls on rbxcdn hosts.
            nlohmann::json entry;
            entry["requestId"] = requestId;
            entry["errorCode"] = 0;
            entry["errorMessage"] = "";
            entry["targetId"] = targetId;
            entry["state"] = "Completed";
            entry["imageUrl"] = "https://t0.rbxcdn.com/emu-thumbnail?assetId=" + std::to_string(targetId) + "&type=" + type;
            entry["version"] = "TN3.5";
            data.push_back(std::move(entry));
        }
    }

    nlohmann::json j;
    j["data"] = std::move(data);

    const std::string out = j.dump();
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
    evbuffer* buf = evbuffer_new();
    evbuffer_add(buf, out.data(), out.size());
    evhttp_send_reply(req, HTTP_OK, nullptr, buf);
    evbuffer_free(buf);
}

void ThumbnailHandler::ServeImage(evhttp_request *req) {
    const char* uri = evhttp_request_get_uri(req);
    std::string idStr = GetQueryParam(uri, "assetId");
    if (idStr.empty())
        idStr = GetQueryParam(uri, "id");

    char* endPtr;
    int64_t id = strtoll(idStr.c_str(), &endPtr, 10);
    if (idStr.empty() || *endPtr != '\0') {
        evhttp_send_error(req, 400, "Invalid asset id");
        return;
    }

    std::vector<unsigned char> image;
    if (ServerEmulator *emu = mCore->GetServerEmulator(); emu != nullptr && ServerEmulator::IsRemoteId(id)) {
        // Remote games only have an icon, which also stands in for the place thumbnail.
        const std::string type = NormalizeThumbnailType(GetQueryParam(uri, "type"));
        if (type == "gameicon")
            image = emu->GetRemoteGameIcon(id);
        else if (type == "gamethumbnail")
            if (const auto remote = emu->FindRemoteGameByPlace(id))
                image = emu->GetRemoteGameIcon(remote->UniverseId);
    }
    const bool userPicture = IsUserPictureType(NormalizeThumbnailType(GetQueryParam(uri, "type")));
    if (ServerEmulator *emu = mCore->GetServerEmulator(); emu != nullptr && image.empty() && userPicture)
        image = emu->GetPrimaryHeadshot(id);
    // With profile pictures on, nobody's avatar render is shown: their own picture or a placeholder.
    if (image.empty() && userPicture && mCore->GetRegistry() != nullptr
        && mCore->GetRegistry()->GetKeyValue<bool>("emu.auth.enable_custom_pfp").value_or(false)) {
        if (EmuDb *master = mEmuDbManager->GetMasterDatabase(); master != nullptr && !master->Fail())
            image = master->RetrieveUserProfilePicture(id);
        if (image.empty())
            image = PlaceholderPicture();
    }
    if (image.empty())
        image = RetrieveThumbnail(mEmuDbManager, GetQueryParam(uri, "type"), id);
    if (image.empty()) {
        evhttp_send_error(req, 404, "No image");
        return;
    }

    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "image/png");
    evhttp_add_header(evhttp_request_get_output_headers(req), "X-Content-Type-Options", "nosniff");
    evbuffer* buf = evbuffer_new();
    evbuffer_add(buf, image.data(), image.size());
    evhttp_send_reply(req, HTTP_OK, nullptr, buf);
    evbuffer_free(buf);
}
