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
// File: EngineDownloadHandler.cpp
// Started by: Hattozo
// Started on: 12/31/2026
// Description: /emu/v1/engine-download, which lets peers download a matching Roblox engine
//              from the host instead of installing one by hand.
#include <NoobWarrior/HttpServer/Emulator/EngineDownloadHandler.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>
#include <NoobWarrior/Log.h>

#include <event2/buffer.h>
#include <event2/http.h>
#include <nlohmann/json.hpp>
#include <zip.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fcntl.h>
#include <string_view>
#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

using namespace NoobWarrior;

namespace {

std::string PathToUtf8(const std::filesystem::path &path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::string GenericPathToUtf8(const std::filesystem::path &path) {
    const std::u8string text = path.generic_u8string();
    return std::string(text.begin(), text.end());
}

std::string SanitizeFilename(const std::string &name) {
    std::string out;
    out.reserve(name.size());
    for (unsigned char c : name) {
        out += std::isalnum(c) || c == '.' || c == '-' || c == '_' ? static_cast<char>(c) : '_';
    }
    return out.empty() ? "engine" : out;
}

bool IsPrecompressedExtension(const std::filesystem::path &path) {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".webp" ||
           ext == ".ogg" || ext == ".mp3" || ext == ".mp4" || ext == ".webm" ||
           ext == ".zip" || ext == ".gz" || ext == ".xz" || ext == ".7z" ||
           ext == ".zst" || ext == ".woff2" || ext == ".ktx" || ext == ".pvr";
}

bool IsCachedZipFresh(const std::filesystem::path &zipPath, const std::filesystem::path &engineDir,
                      const std::filesystem::path &engineFile) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::is_regular_file(zipPath, ec) || ec)
        return false;
    const auto zipTime = fs::last_write_time(zipPath, ec);
    if (ec)
        return false;
    const auto dirTime = fs::last_write_time(engineDir, ec);
    if (!ec && dirTime > zipTime)
        return false;
    if (!engineFile.empty()) {
        std::error_code fileEc;
        const auto fileTime = fs::last_write_time(engineFile, fileEc);
        if (!fileEc && fileTime > zipTime)
            return false;
    }
    return true;
}

std::optional<EngineSide> ParseEngineSideQueryValue(const std::string &value) {
    std::string side = value;
    std::transform(side.begin(), side.end(), side.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (side.empty() || side == "client") return EngineSide::Client;
    if (side == "studio") return EngineSide::Studio;
    if (side == "server") return EngineSide::Server;
    return std::nullopt;
}

std::string AsciiLower(std::string text) {
    for (char &c : text) {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    return text;
}

bool ShouldSkipInEngineArchive(const std::string &lowerNameInZip) {
    // Exclude host-local runtime artifacts (hook/injector logs, RCC server config,
    // user fast-flag overrides, and CA backup files) from shared engine zips.
    if (lowerNameInZip == "gameserver.json" ||
        lowerNameInZip == "ssl/cacert.pem.noobwarrior.bak")
        return true;
    if (lowerNameInZip.find('/') == std::string::npos && lowerNameInZip.ends_with(".log"))
        return true;
    const size_t slash = lowerNameInZip.rfind('/');
    const std::string_view base = slash == std::string::npos
        ? std::string_view(lowerNameInZip)
        : std::string_view(lowerNameInZip).substr(slash + 1);
    return base == "clientappsettings.json";
}

bool BuildEngineZip(const std::filesystem::path &engineDir, const std::filesystem::path &zipPath,
                    const std::atomic<bool> &shuttingDown, std::string &error) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(zipPath.parent_path(), ec);
    if (ec) {
        error = "Could not create the download cache folder.";
        return false;
    }

    const fs::path tempPath = zipPath.parent_path() / (zipPath.filename().string() + ".tmp");
    fs::remove(tempPath, ec);
    int zipError = 0;
    zip_t *archive = zip_open(PathToUtf8(tempPath).c_str(), ZIP_CREATE | ZIP_TRUNCATE, &zipError);
    if (archive == nullptr) {
        error = "Could not create the engine archive.";
        return false;
    }

    auto discard = [&]() {
        zip_discard(archive);
        std::error_code removeEc;
        fs::remove(tempPath, removeEc);
    };

    const fs::path cleanCaBackup = engineDir / "ssl" / "cacert.pem.noobwarrior.bak";
    std::error_code backupEc;
    const bool hasCleanCaBackup = fs::is_regular_file(cleanCaBackup, backupEc) && !backupEc;

    for (fs::recursive_directory_iterator it(engineDir, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (shuttingDown.load())
            break;
        const fs::path relative = fs::relative(it->path(), engineDir, ec);
        if (ec) {
            error = "Could not read the installed engine folder.";
            discard();
            return false;
        }
        // ZIP entry names must always use forward slashes regardless of host OS.
        const std::string nameInZip = GenericPathToUtf8(relative);
        if (nameInZip.empty())
            continue;
        if (it->is_directory(ec) && !ec) {
            if (zip_dir_add(archive, nameInZip.c_str(), ZIP_FL_ENC_UTF_8) < 0) {
                error = "Could not add a folder to the engine archive.";
                discard();
                return false;
            }
            continue;
        }
        if (!it->is_regular_file(ec) || ec)
            continue;
        const std::string lowerName = AsciiLower(nameInZip);
        if (ShouldSkipInEngineArchive(lowerName))
            continue;
        const fs::path &sourcePath = (lowerName == "ssl/cacert.pem" && hasCleanCaBackup)
            ? cleanCaBackup
            : it->path();
        zip_source_t *source = zip_source_file(archive, PathToUtf8(sourcePath).c_str(), 0, ZIP_LENGTH_TO_END);
        if (source == nullptr) {
            error = "Could not add a file to the engine archive.";
            discard();
            return false;
        }
        const zip_int64_t index = zip_file_add(archive, nameInZip.c_str(), source,
                                               ZIP_FL_ENC_UTF_8 | ZIP_FL_OVERWRITE);
        if (index < 0) {
            zip_source_free(source);
            error = "Could not add a file to the engine archive.";
            discard();
            return false;
        }
        // Fast compression keeps first-request archive build time well below client timeouts.
        if (IsPrecompressedExtension(it->path()))
            zip_set_file_compression(archive, static_cast<zip_uint64_t>(index), ZIP_CM_STORE, 0);
        else
            zip_set_file_compression(archive, static_cast<zip_uint64_t>(index), ZIP_CM_DEFLATE, 1);
    }
    if (ec) {
        error = "Could not read the installed engine folder.";
        discard();
        return false;
    }
    if (shuttingDown.load()) {
        discard();
        error = "The server stopped while preparing the engine archive.";
        return false;
    }
    if (zip_close(archive) != 0) {
        zip_discard(archive);
        std::error_code removeEc;
        fs::remove(tempPath, removeEc);
        error = "Could not finish the engine archive.";
        return false;
    }
    fs::rename(tempPath, zipPath, ec);
    if (ec) {
        std::error_code removeEc;
        fs::remove(tempPath, removeEc);
        error = "Could not save the engine archive.";
        return false;
    }
    return true;
}

} // namespace

EngineDownloadHandler::EngineDownloadHandler(ServerEmulator *emu) : mEmu(emu) {}

EngineDownloadHandler::~EngineDownloadHandler() {
    *mAlive = false;
    mShuttingDown.store(true);
    Pause();
    for (Worker &worker : mWorkers)
        if (worker.Thread.joinable())
            worker.Thread.join();
    mWorkers.clear();
}

void EngineDownloadHandler::ReapFinishedWorkers() {
    for (auto it = mWorkers.begin(); it != mWorkers.end();) {
        if (it->Done->load(std::memory_order_acquire)) {
            if (it->Thread.joinable())
                it->Thread.join();
            it = mWorkers.erase(it);
        } else {
            ++it;
        }
    }
}

void EngineDownloadHandler::Pause() {
    mActive = false;
    for (auto &[_, pending] : mPending) {
        for (const auto &request : pending) {
            if (request->Connection != nullptr)
                evhttp_connection_set_closecb(request->Connection, nullptr, nullptr);
            request->Connection = nullptr;
            request->Request = nullptr;
            request->Connected = false;
        }
    }
    mPending.clear();
}

void EngineDownloadHandler::Resume() {
    mActive = true;
}

void EngineDownloadHandler::OnClientDisconnect(evhttp_connection *, void *arg) {
    auto *pending = static_cast<Pending *>(arg);
    pending->Connected = false;
    pending->Connection = nullptr;
}

void EngineDownloadHandler::ReplyError(evhttp_request *req, int status, const std::string &message,
                                       const char *statusText) {
    const std::string body = nlohmann::json{{"Error", message}}.dump();
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
    evhttp_add_header(evhttp_request_get_output_headers(req), "Cache-Control", "no-store");
    evbuffer *buffer = evbuffer_new();
    evbuffer_add(buffer, body.data(), body.size());
    evhttp_send_reply(req, status, statusText, buffer);
    evbuffer_free(buffer);
}

void EngineDownloadHandler::ReplyWithZip(evhttp_request *req, const std::filesystem::path &zipPath,
                                         const Engine &engine) {
    std::error_code ec;
    const uint64_t size = std::filesystem::file_size(zipPath, ec);
    if (ec) {
        ReplyError(req, HTTP_INTERNAL, "Could not read the engine archive.", "Internal Server Error");
        return;
    }
#ifdef _WIN32
    const int fd = _wopen(zipPath.c_str(), _O_RDONLY | _O_BINARY);
#else
    const int fd = open(zipPath.c_str(), O_RDONLY);
#endif
    if (fd < 0) {
        ReplyError(req, HTTP_INTERNAL, "Could not open the engine archive.", "Internal Server Error");
        return;
    }
    evbuffer_file_segment *segment = evbuffer_file_segment_new(
        fd, 0, static_cast<ev_off_t>(size), EVBUF_FS_CLOSE_ON_FREE);
    if (segment == nullptr) {
#ifdef _WIN32
        _close(fd);
#else
        close(fd);
#endif
        ReplyError(req, HTTP_INTERNAL, "Could not read the engine archive.", "Internal Server Error");
        return;
    }
    evbuffer *body = evbuffer_new();
    if (evbuffer_add_file_segment(body, segment, 0, static_cast<ev_off_t>(size)) != 0) {
        evbuffer_file_segment_free(segment);
        evbuffer_free(body);
        ReplyError(req, HTTP_INTERNAL, "Could not read the engine archive.", "Internal Server Error");
        return;
    }
    evbuffer_file_segment_free(segment);

    evkeyvalq *headers = evhttp_request_get_output_headers(req);
    evhttp_add_header(headers, "Content-Type", "application/zip");
    evhttp_add_header(headers, "Cache-Control", "no-store");
    const std::string disposition = "attachment; filename=\"" + SanitizeFilename(engine.Hash) + ".zip\"";
    evhttp_add_header(headers, "Content-Disposition", disposition.c_str());
    evhttp_add_header(headers, "X-NoobWarrior-Engine-Hash", engine.Hash.c_str());
    evhttp_add_header(headers, "X-NoobWarrior-Engine-Version", engine.Version.c_str());
    evhttp_add_header(headers, "X-NoobWarrior-Engine-Os", EngineOsAsQueryValue(engine.Os));
    evhttp_add_header(headers, "X-NoobWarrior-Engine-Arch", EngineArchitectureAsQueryValue(engine.Architecture));
    evhttp_send_reply(req, HTTP_OK, "OK", body);
    evbuffer_free(body);
}

void EngineDownloadHandler::OnBuildFinished(const std::string &hash, const std::filesystem::path &zipPath,
                                            bool ok, const std::string &error) {
    ReapFinishedWorkers();
    mBuilds.erase(hash);
    auto pendingIt = mPending.find(hash);
    if (pendingIt == mPending.end())
        return;
    std::vector<std::shared_ptr<Pending>> requests = std::move(pendingIt->second);
    mPending.erase(pendingIt);
    for (const auto &pending : requests) {
        if (pending->Connection != nullptr)
            evhttp_connection_set_closecb(pending->Connection, nullptr, nullptr);
        pending->Connection = nullptr;
        if (!pending->Connected || !mActive || pending->Request == nullptr)
            continue;
        if (ok)
            ReplyWithZip(pending->Request, zipPath, pending->Engine);
        else
            ReplyError(pending->Request, HTTP_INTERNAL, error.empty() ? "Could not prepare the engine." : error,
                       "Internal Server Error");
    }
}

void EngineDownloadHandler::OnRequest(evhttp_request *req, void *userdata) {
    ReapFinishedWorkers();
    if (evhttp_request_get_command(req) != EVHTTP_REQ_GET) {
        ReplyError(req, 405, "Send this as a GET.", "Method Not Allowed");
        return;
    }

    Core *core = mEmu != nullptr ? mEmu->GetCore() : nullptr;
    if (core == nullptr) {
        ReplyError(req, HTTP_INTERNAL, "Server core is unavailable.", "Internal Server Error");
        return;
    }
    Registry *registry = core->GetRegistry();
    const bool allowed = registry == nullptr ||
        registry->GetKeyValue<bool>("emu.auto_download_engines").value_or(true);
    if (!allowed) {
        ReplyError(req, HTTP_FORBIDDEN,
            "This server does not allow joining players to download its engines.", "Forbidden");
        return;
    }

    std::string sideName, version, hash, osName, archName;
    if (const char *uri = evhttp_request_get_uri(req)) {
        evkeyvalq query;
        if (Handler::ParseQuery(uri, &query) == 0) {
            if (const char *value = evhttp_find_header(&query, "side"))
                sideName = value;
            if (const char *value = evhttp_find_header(&query, "version"))
                version = value;
            if (const char *value = evhttp_find_header(&query, "hash"))
                hash = value;
            if (const char *value = evhttp_find_header(&query, "os"))
                osName = value;
            if (const char *value = evhttp_find_header(&query, "arch"))
                archName = value;
            evhttp_clear_headers(&query);
        }
    }

    std::optional<EngineSide> parsedSide = ParseEngineSideQueryValue(sideName);
    if (!parsedSide.has_value()) {
        ReplyError(req, HTTP_BADREQUEST, "Unknown engine side.", "Bad Request");
        return;
    }
    // Studio and Server sharing over this endpoint is not enabled yet.
    if (*parsedSide != EngineSide::Client) {
        ReplyError(req, HTTP_FORBIDDEN,
            "Downloading Studio or Server engines from a host is not enabled.", "Forbidden");
        return;
    }

    std::optional<EngineOs> parsedOs = ParseEngineOsQueryValue(osName);
    if (!parsedOs.has_value()) {
        ReplyError(req, HTTP_BADREQUEST, "Unknown engine OS.", "Bad Request");
        return;
    }
    std::optional<EngineArchitecture> parsedArch;
    if (!archName.empty()) {
        parsedArch = ParseEngineArchitectureQueryValue(archName);
        if (!parsedArch.has_value()) {
            ReplyError(req, HTTP_BADREQUEST, "Unknown engine architecture.", "Bad Request");
            return;
        }
    }

    Engine want {};
    want.Side = *parsedSide;
    want.Os = *parsedOs;
    want.Version = version;
    want.Hash = hash;
    std::optional<Engine> match = PickDownloadableEngine(core->GetInstalledEngines(), want, parsedArch);
    if (!match) {
        ReplyError(req, HTTP_NOTFOUND,
            "This server does not have a matching engine to share.", "Not Found");
        return;
    }

    const std::filesystem::path engineDir = core->GetUserDataDir() / NW_PATH_ENGINES / match->Hash;
    const std::filesystem::path cacheDir = core->GetUserDataDir() / NW_PATH_CACHE / "engine-downloads";
    const std::filesystem::path zipPath = cacheDir / (match->Hash + ".zip");
    if (!mBuilds.contains(match->Hash) && IsCachedZipFresh(zipPath, engineDir, match->FilePath)) {
        ReplyWithZip(req, zipPath, *match);
        return;
    }

    auto pending = std::make_shared<Pending>();
    pending->Request = req;
    pending->Connection = evhttp_request_get_connection(req);
    pending->Connected = pending->Connection != nullptr;
    pending->Engine = *match;
    if (pending->Connection != nullptr)
        evhttp_connection_set_closecb(pending->Connection, &EngineDownloadHandler::OnClientDisconnect, pending.get());
    mPending[match->Hash].push_back(pending);

    if (mBuilds.contains(match->Hash))
        return;

    mBuilds[match->Hash] = Build{zipPath};
    auto done = std::make_shared<std::atomic<bool>>(false);
    std::weak_ptr<bool> alive = mAlive;
    std::thread worker([this, alive, done, hashKey = match->Hash, engineDir, zipPath]() {
        struct DoneGuard {
            std::shared_ptr<std::atomic<bool>> Flag;
            ~DoneGuard() { Flag->store(true, std::memory_order_release); }
        } doneGuard { done };

        std::string error;
        const bool ok = BuildEngineZip(engineDir, zipPath, mShuttingDown, error);
        if (mShuttingDown.load())
            return;
        mEmu->GetCore()->RunOnEventLoop([this, alive, hashKey, zipPath, ok, error]() {
            auto lock = alive.lock();
            if (!lock || !*lock)
                return;
            OnBuildFinished(hashKey, zipPath, ok, error);
        });
    });
    mWorkers.push_back({std::move(worker), std::move(done)});
}
