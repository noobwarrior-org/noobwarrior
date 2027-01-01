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
// File: Engine.cpp
// Started by: Hattozo
// Started on: 8/8/2025
// Description: Implementation for all methods related to handling Roblox clients
#include <cpr/cpr.h>

#include <NoobWarrior/Date.h>
#include <NoobWarrior/Log.h>
#include <NoobWarrior/Engine.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/PeFile.h>
#include <NoobWarrior/PluginManager.h>
#include <NoobWarrior/Registry.h>
#include <NoobWarrior/ScriptSigning.h>
#include <NoobWarrior/Roblox/FileFormat/StudioServerPlace.h>
#include <NoobWarrior/Roblox/FileFormat/StudioServerPlaceCache.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/HttpServer/Emulator/AvatarAppearance.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/Paths.h>

#include <curl/curl.h>
#include <openssl/evp.h>
#include <nlohmann/json.hpp>
#include <zip.h>
#include <zipconf.h>

#include <cctype>
#include <chrono>
#include <thread>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <mutex>
#include <regex>
#include <set>

#if defined(_WIN32)
#include <windows.h>
#include <tlhelp32.h>
#include <shlobj.h>
#endif

#include <climits>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <unordered_map>

#if (defined(__unix__) || defined(__APPLE__)) && !defined(__ANDROID__)
#include <fcntl.h>
#include <pwd.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

#if defined(__APPLE__)
#define NOOBWARRIOR_WINE_VERSION "wine-11.23"
#else
#define NOOBWARRIOR_WINE_VERSION "wine-11.14"
#endif

using namespace NoobWarrior;

static void ReportEngineLaunchProgress(const EngineLaunchProgressCallback &callback,
                                       EngineLaunchStage stage, double progress,
                                       uint64_t placeBytes = 0) {
    if (callback)
        callback({stage, progress, placeBytes});
}

const SupportedEngine NoobWarrior::kSupportedEngines[] = {
    { EngineSide::Studio, "0.749.0.7491426", "version-7f4fdf0456f844a4" },
    { EngineSide::Client, "0.749.0.7491426", "version-aef21dbbee1e453e", EngineOs::Web },
    { EngineSide::Client, "2.748.1527",      "android-2.748.1527", EngineOs::Android },
    { EngineSide::Client, "0.574.0.5740446", "version-08c4cfa3d43c47ef" },
    { EngineSide::Studio, "0.574.0.5740446", "version-c2e4d104afaf449c" },
    { EngineSide::Client, "0.463.0.417004",  "version-5a54208fe8e24e87" },
    { EngineSide::Studio, "0.463.0.417004",  "version-ef266da340bc4058" },
    { EngineSide::Server, "0.463.0.417004",  "version-07b64feec0bd47c1" },
    { EngineSide::Client, "0.271.1.97962",   "version-934c86ec4aa148f0" },
    { EngineSide::Studio, "0.271.1.97962",   "version-506d9e2f695a4b05" },
    { EngineSide::Server, "0.271.1.97962",   "version-fedf97ac79e4494f" },
};
const size_t NoobWarrior::kSupportedEngineCount = std::size(kSupportedEngines);

namespace {

std::string PathToUtf8(const std::filesystem::path &path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::filesystem::path LongPathForWrite(const std::filesystem::path &path) {
#if defined(_WIN32)
    std::error_code ec;
    const std::wstring abs = std::filesystem::absolute(path, ec).make_preferred().wstring();
    if (!ec && !abs.empty() && !abs.starts_with(L"\\\\?\\"))
        return std::filesystem::path(L"\\\\?\\" + abs);
#endif
    return path;
}

std::string AsciiLower(std::string text) {
    for (char &c : text) {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    return text;
}

struct SupportedEngineCodeDigest {
    EngineSide Side;
    EngineOs Os;
    EngineArchitecture Architecture;
    const char *Version;
    const char *Sha256;
};

constexpr SupportedEngineCodeDigest kSupportedEngineCodeDigests[] = {
    { EngineSide::Studio, EngineOs::Windows, EngineArchitecture::x86_64, "0.749.0.7491426", "a1b8e5eb95a9ca373a7901146f678fe09cff26b8623705fa8189ac3ec0f39c97" },
    { EngineSide::Client, EngineOs::Web, EngineArchitecture::wasm32, "0.749.0.7491426", "fd4828cf17d31dedaa4222f12b01670c3512b503204c6d354ea0e483cdb00f0b" },
    { EngineSide::Client, EngineOs::Android, EngineArchitecture::x86_64, "2.748.1527", "a0fa9e4a13f77eeb76dda4c7c5ce895f98307e84ddacf0a7d9cd955c2c1c0a78" },
    { EngineSide::Client, EngineOs::Windows, EngineArchitecture::x86, "0.574.0.5740446", "84ed36db619e218ab054c41c3699340b39cdb808164714134b8870db1229aa25" },
    { EngineSide::Studio, EngineOs::Windows, EngineArchitecture::x86_64, "0.574.0.5740446", "27e94f55910b26d71171835bb694820175260ba4aaceccb854e3ea9553b517ff" },
    { EngineSide::Client, EngineOs::Windows, EngineArchitecture::x86, "0.463.0.417004", "3d590a9c016dd6d13d89386b0b763cf757e017d8f687c5d3ac902af565ee15f2" },
    { EngineSide::Studio, EngineOs::Windows, EngineArchitecture::x86_64, "0.463.0.417004", "5cf7871fdf18f519bb0961de3f9677797bddfeb184a82f71fd7c9087293946fc" },
    { EngineSide::Server, EngineOs::Windows, EngineArchitecture::x86, "0.463.0.417004", "c56aafd4ea1278588961ce939d8911b94c16e96f859c5f73762a253b1d2e9329" },
    { EngineSide::Client, EngineOs::Windows, EngineArchitecture::x86, "0.271.1.97962", "31a2d3b197013b9aa56f0f2660524311f651b8b1c9ffe4b37f4e1fa07244e8bc" },
    { EngineSide::Studio, EngineOs::Windows, EngineArchitecture::x86, "0.271.1.97962", "b399092496f497f4f72d04763388d14d84897b1b027bb4a4a7c85ce36eb0bc2d" },
    { EngineSide::Server, EngineOs::Windows, EngineArchitecture::x86, "0.271.1.97962", "a63f5f327dd3f465840489b9a9ae1b5e25ecb1a525f87af1d794f87abc65e45c" },
};

bool IsEngineCodeFile(const std::filesystem::path &path) {
    const std::string name = AsciiLower(PathToUtf8(path.filename()));
    static constexpr std::string_view kExactNames[] = {
        "appsettings.xml",
        "qt.conf",
    };
    for (std::string_view exact : kExactNames) {
        if (name == exact)
            return true;
    }
    static constexpr std::string_view kExtensions[] = {
        ".exe", ".dll", ".so", ".dylib", ".wasm", ".js", ".mjs", ".cjs",
        ".lua", ".luac", ".luau", ".rbxm", ".rbxmx", ".rbxl", ".rbxlx", ".rbxp",
        ".bat", ".cmd", ".com", ".scr", ".ps1", ".vbs", ".vbe", ".wsf", ".wsh", ".jar", ".pyd",
        ".ocx", ".cpl", ".drv", ".ax", ".asi", ".msi", ".msp", ".hta", ".pif", ".lnk", ".msc",
        ".reg", ".inf", ".manifest", ".local", ".config", ".node",
        ".sh", ".dex", ".odex", ".vdex", ".apk", ".py", ".pyc", ".html", ".htm",
    };
    for (std::string_view extension : kExtensions) {
        if (name.size() >= extension.size() &&
            name.compare(name.size() - extension.size(), extension.size(), extension) == 0)
            return true;
    }
    return name.find(".so.") != std::string::npos;
}

bool DigestUint32(EVP_MD_CTX *context, uint32_t value) {
    unsigned char bytes[4] = {
        static_cast<unsigned char>(value >> 24),
        static_cast<unsigned char>(value >> 16),
        static_cast<unsigned char>(value >> 8),
        static_cast<unsigned char>(value),
    };
    return EVP_DigestUpdate(context, bytes, sizeof(bytes)) == 1;
}

bool DigestUint64(EVP_MD_CTX *context, uint64_t value) {
    unsigned char bytes[8] = {
        static_cast<unsigned char>(value >> 56),
        static_cast<unsigned char>(value >> 48),
        static_cast<unsigned char>(value >> 40),
        static_cast<unsigned char>(value >> 32),
        static_cast<unsigned char>(value >> 24),
        static_cast<unsigned char>(value >> 16),
        static_cast<unsigned char>(value >> 8),
        static_cast<unsigned char>(value),
    };
    return EVP_DigestUpdate(context, bytes, sizeof(bytes)) == 1;
}

std::string DigestHex(const unsigned char *digest, unsigned int length) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string text;
    text.reserve(length * 2);
    for (unsigned int i = 0; i < length; ++i) {
        text.push_back(kHex[digest[i] >> 4]);
        text.push_back(kHex[digest[i] & 0xF]);
    }
    return text;
}

bool IsEraPlaceholderVersion(const std::string &version) {
    // PrepareJoin uses "0.<era>.0" when no game server is running yet.
    if (version.size() < 5 || !version.starts_with("0.") || !version.ends_with(".0"))
        return false;
    const std::string_view middle(version.data() + 2, version.size() - 4);
    return !middle.empty() && std::all_of(middle.begin(), middle.end(), [](unsigned char c) {
        return std::isdigit(c) != 0;
    });
}

bool HasSupportedEngineCodeDigest(const SupportedEngine &supported, const Engine &request) {
    for (const auto &entry : kSupportedEngineCodeDigests) {
        if (entry.Side != supported.Side || entry.Os != supported.Os ||
            entry.Version != std::string_view(supported.Version))
            continue;
        if (supported.Os == EngineOs::Android && entry.Architecture != request.Architecture)
            continue;
        return true;
    }
    return false;
}

bool IsSupportedModernServerForAndroid(const std::string &version, int androidEra, bool allowPlaceholder) {
    const int wantedEra = ParseEraVersion(version);
    if (wantedEra < 0 || !AreClientAndServerErasCompatible(androidEra, wantedEra))
        return false;
    for (const auto &server : kSupportedEngines) {
        if (server.Side != EngineSide::Studio && server.Side != EngineSide::Server)
            continue;
        if (version == server.Version)
            return true;
        if (allowPlaceholder && ParseEraVersion(server.Version) == wantedEra)
            return true;
    }
    return false;
}

} // namespace

const char *NoobWarrior::FindSupportedEngineCodeDigest(const Engine &engine) {
    for (const auto &entry : kSupportedEngineCodeDigests) {
        if (entry.Side == engine.Side && entry.Os == engine.Os &&
            entry.Architecture == engine.Architecture && engine.Version == entry.Version)
            return entry.Sha256;
    }
    return nullptr;
}

std::optional<std::string> NoobWarrior::ComputeEngineCodeDigest(const std::filesystem::path &dir, std::string &error) {
    namespace fs = std::filesystem;
    struct Entry {
        std::string Path;
        uint64_t Size { 0 };
        std::array<unsigned char, 32> Digest {};
    };
    struct EvpCtxGuard {
        EVP_MD_CTX *Ctx { nullptr };
        ~EvpCtxGuard() {
            if (Ctx != nullptr)
                EVP_MD_CTX_free(Ctx);
        }
    };

    const fs::path root = LongPathForWrite(dir);
    std::error_code ec;
    if (!fs::is_directory(root, ec) || ec) {
        error = "The engine folder could not be read.";
        return std::nullopt;
    }

    EvpCtxGuard fileContext { EVP_MD_CTX_new() };
    if (fileContext.Ctx == nullptr) {
        error = "Could not hash the engine files.";
        return std::nullopt;
    }
    std::vector<char> buffer(1 << 16);
    std::vector<Entry> entries;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code itemEc;
        const fs::file_status status = it->symlink_status(itemEc);
        if (itemEc) {
            error = "Could not read the engine folder.";
            return std::nullopt;
        }
        if (fs::is_symlink(status)) {
            error = "The engine folder contains a symbolic link.";
            return std::nullopt;
        }
        if (!fs::is_regular_file(status) || !IsEngineCodeFile(it->path()))
            continue;

        const fs::path relative = fs::relative(it->path(), root, itemEc);
        if (itemEc) {
            error = "Could not read the engine folder.";
            return std::nullopt;
        }
        const std::u8string utf8Path = relative.generic_u8string();
        std::string path(utf8Path.begin(), utf8Path.end());

        std::ifstream input(it->path(), std::ios::binary);
        if (!input.is_open() || EVP_DigestInit_ex(fileContext.Ctx, EVP_sha256(), nullptr) != 1) {
            error = "Could not read an engine file for verification.";
            return std::nullopt;
        }
        uint64_t bytesRead = 0;
        bool updateOk = true;
        while (input) {
            input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            const std::streamsize count = input.gcount();
            if (count > 0) {
                bytesRead += static_cast<uint64_t>(count);
                if (EVP_DigestUpdate(fileContext.Ctx, buffer.data(), static_cast<size_t>(count)) != 1) {
                    updateOk = false;
                    break;
                }
            }
        }
        unsigned char digest[EVP_MAX_MD_SIZE];
        unsigned int digestLength = 0;
        const bool readOk = !input.bad();
        const bool finalOk = updateOk && EVP_DigestFinal_ex(fileContext.Ctx, digest, &digestLength) == 1;
        if (!readOk || !finalOk || digestLength != 32) {
            error = "Could not read an engine file for verification.";
            return std::nullopt;
        }
        Entry entry {};
        entry.Path = std::move(path);
        entry.Size = bytesRead;
        std::copy_n(digest, 32, entry.Digest.begin());
        entries.push_back(std::move(entry));
    }
    if (ec) {
        error = "Could not read the engine folder.";
        return std::nullopt;
    }
    if (entries.empty()) {
        error = "The engine has no executable files.";
        return std::nullopt;
    }
    std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) { return a.Path < b.Path; });

    EvpCtxGuard manifest { EVP_MD_CTX_new() };
    if (manifest.Ctx == nullptr || EVP_DigestInit_ex(manifest.Ctx, EVP_sha256(), nullptr) != 1) {
        error = "Could not hash the engine files.";
        return std::nullopt;
    }
    static constexpr std::string_view kHeader = "nw-engine-code-v1";
    bool ok = EVP_DigestUpdate(manifest.Ctx, kHeader.data(), kHeader.size()) == 1 &&
              DigestUint64(manifest.Ctx, entries.size());
    for (const Entry &entry : entries) {
        if (!ok)
            break;
        ok = DigestUint32(manifest.Ctx, static_cast<uint32_t>(entry.Path.size())) &&
             EVP_DigestUpdate(manifest.Ctx, entry.Path.data(), entry.Path.size()) == 1 &&
             DigestUint64(manifest.Ctx, entry.Size) &&
             EVP_DigestUpdate(manifest.Ctx, entry.Digest.data(), entry.Digest.size()) == 1;
    }
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digestLength = 0;
    if (!ok || EVP_DigestFinal_ex(manifest.Ctx, digest, &digestLength) != 1) {
        error = "Could not hash the engine files.";
        return std::nullopt;
    }
    return DigestHex(digest, digestLength);
}

bool NoobWarrior::VerifyDownloadedEngine(const std::filesystem::path &dir, const Engine &detected,
                                         bool allowUnverified, std::string &error,
                                         std::string *actualDigestOut) {
    if (const char *trustedDigest = FindSupportedEngineCodeDigest(detected)) {
        std::string verifyError;
        const std::optional<std::string> actualDigest = ComputeEngineCodeDigest(dir, verifyError);
        if (actualDigestOut != nullptr)
            *actualDigestOut = actualDigest.value_or(std::string());
        if (!actualDigest.has_value()) {
            error = verifyError;
            return false;
        }
        if (*actualDigest != trustedDigest) {
            error = "The downloaded engine's executable files do not match the trusted build.";
            return false;
        }
        return true;
    }
    if (!allowUnverified) {
        error = "The server sent an engine build that does not match any verified build.";
        return false;
    }
    return true;
}

const SupportedEngine *NoobWarrior::FindSupportedEngine(const Engine &engine) {
    for (const auto &supported : kSupportedEngines) {
        if (supported.Side == engine.Side && supported.Os == engine.Os && engine.Version == supported.Version)
            return &supported;
    }
    return nullptr;
}

bool NoobWarrior::IsSupportedEngineDownload(const Engine &engine) {
    const int wantedEra = ParseEraVersion(engine.Version);
    const bool placeholder = IsEraPlaceholderVersion(engine.Version);
    for (const auto &supported : kSupportedEngines) {
        if (supported.Side != engine.Side || supported.Os != engine.Os)
            continue;
        bool matches = false;
        if (!engine.Hash.empty()) {
            matches = engine.Hash == supported.Hash;
        } else if (!engine.Version.empty()) {
            if (engine.Version == supported.Version) {
                matches = true;
            } else {
                const int supportedEra = ParseEraVersion(supported.Version);
                if (placeholder && wantedEra >= 0 && wantedEra == supportedEra)
                    matches = true;
                else if (engine.Os == EngineOs::Android &&
                         IsSupportedModernServerForAndroid(engine.Version, supportedEra, placeholder))
                    matches = true;
            }
        }
        if (!matches)
            continue;
        if (HasSupportedEngineCodeDigest(supported, engine))
            return true;
    }
    return false;
}

namespace {

#if defined(__APPLE__) && defined(__aarch64__)
constexpr const char *kAndroidAbi = "arm64-v8a";
constexpr EngineArchitecture kAndroidHostArchitecture = EngineArchitecture::arm64;
#else
constexpr const char *kAndroidAbi = "x86_64";
constexpr EngineArchitecture kAndroidHostArchitecture = EngineArchitecture::x86_64;
#endif

EngineArchitecture ReadElfArchitecture(const std::filesystem::path &library) {
    std::ifstream in(library, std::ios::binary);
    unsigned char header[20] = {};
    in.read(reinterpret_cast<char *>(header), sizeof(header));
    const unsigned machine = header[18] | (header[19] << 8);
    return machine == 183 ? EngineArchitecture::arm64 : machine == 3 ? EngineArchitecture::x86 : EngineArchitecture::x86_64;
}

const char *ArchitectureAsString(EngineArchitecture arch) {
    switch (arch) {
    case EngineArchitecture::x86: return "x86";
    case EngineArchitecture::x86_64: return "x86_64";
    case EngineArchitecture::arm64: return "arm64";
    case EngineArchitecture::wasm32: return "wasm32";
    }
    return "?";
}

#if (defined(__unix__) || defined(__APPLE__)) && !defined(__ANDROID__)
struct WinePlatformConfig {
    const char *WineVersion;
    const char *WineDownloadUrl;
    const char *WineArchiveName;
    const char *WineArchiveSubdir;
    int         WineStripComponents;
    const char *DxvkVersion;
    const char *DxvkDownloadUrl;
    const char *DxvkArchiveName;
    const char *WebView2DownloadUrl;
    const char *WebView2InstallerName;
    bool        AutoDownloadSupported;
};

const WinePlatformConfig &GetWinePlatformConfig() {
#if defined(__APPLE__)
    static const WinePlatformConfig kConfig {
        .WineVersion           = NOOBWARRIOR_WINE_VERSION,
        .WineDownloadUrl       = "https://github.com/Gcenx/macOS_Wine_builds/releases/download/11.23/wine-staging-11.23-macos-x64.tar.xz",
        .WineArchiveName       = "wine-staging-11.23-macos-x64.tar.xz",
        .WineArchiveSubdir     = "Wine Staging.app/Contents/Resources/wine",
        .WineStripComponents   = 4,
        .DxvkVersion           = "dxvk-macOS-async-v1.10.3-20230507",
        .DxvkDownloadUrl       = "https://github.com/Gcenx/DXVK-macOS/releases/download/v1.10.3-20230507/dxvk-macOS-async-v1.10.3-20230507.tar.gz",
        .DxvkArchiveName       = "dxvk-macOS-async-v1.10.3-20230507.tar.gz",
        .WebView2DownloadUrl   = "https://go.microsoft.com/fwlink/?linkid=2124701",
        .WebView2InstallerName = "MicrosoftEdgeWebView2RuntimeInstallerX64.exe",
        .AutoDownloadSupported = true,
    };
    return kConfig;
#else
    static const WinePlatformConfig kConfig {
        .WineVersion           = NOOBWARRIOR_WINE_VERSION,
        .WineDownloadUrl       = "https://github.com/Kron4ek/Wine-Builds/releases/download/11.14/wine-11.14-amd64-wow64.tar.xz",
        .WineArchiveName       = "wine-11.14-amd64-wow64.tar.xz",
        .WineArchiveSubdir     = "",
        .WineStripComponents   = 1,
        .DxvkVersion           = "dxvk-2.5.3",
        .DxvkDownloadUrl       = "https://github.com/doitsujin/dxvk/releases/download/v2.5.3/dxvk-2.5.3.tar.gz",
        .DxvkArchiveName       = "dxvk-2.5.3.tar.gz",
        .WebView2DownloadUrl   = "https://go.microsoft.com/fwlink/?linkid=2124701",
        .WebView2InstallerName = "MicrosoftEdgeWebView2RuntimeInstallerX64.exe",
        .AutoDownloadSupported = true,
    };
    return kConfig;
#endif
}

std::filesystem::path ResolveWinePrefix(const std::filesystem::path &userDataDir, Registry *registry) {
    if (registry != nullptr) {
        if (auto configured = registry->GetKeyValue<std::string>("wine.prefix");
            configured.has_value() && !configured->empty()) {
            return std::filesystem::path(*configured);
        }
    }
    return userDataDir / NW_PATH_WINE_PREFIX;
}

std::string ResolveWineUsername() {
    auto readEnv = [](const char *name) -> std::string {
        const char *value = std::getenv(name);
        return (value != nullptr && *value != '\0') ? std::string(value) : std::string();
    };
    if (std::string user = readEnv("USER"); !user.empty())
        return user;
    if (std::string logname = readEnv("LOGNAME"); !logname.empty())
        return logname;
    if (const struct passwd *pw = getpwuid(getuid());
        pw != nullptr && pw->pw_name != nullptr && *pw->pw_name != '\0') {
        return pw->pw_name;
    }
    if (std::string username = readEnv("USERNAME"); !username.empty())
        return username;
    return {};
}

std::string ReadTrimmedStamp(const std::filesystem::path &path) {
    std::ifstream in(path);
    if (!in.is_open())
        return {};
    std::string content;
    std::getline(in, content);
    while (!content.empty() && (content.back() == '\r' || content.back() == '\n' || content.back() == ' '))
        content.pop_back();
    return content;
}

bool WriteStamp(const std::filesystem::path &path, const std::string &value) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        return false;
    out << value << "\n";
    out.close();
    return static_cast<bool>(out);
}

bool IsBundledWineCurrent(const std::filesystem::path &wineRoot, const WinePlatformConfig &cfg) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(wineRoot / "bin" / "wine", ec) || ec)
        return false;
    return ReadTrimmedStamp(wineRoot / ".noobwarrior-wine-version") == cfg.WineVersion;
}

bool IsDxvkInstalledInPrefix(const std::filesystem::path &winePrefix, const WinePlatformConfig &cfg) {
    std::error_code ec;
    if (ReadTrimmedStamp(winePrefix / ".noobwarrior-dxvk-version") != cfg.DxvkVersion)
        return false;
    const std::filesystem::path system32 = winePrefix / "drive_c" / "windows" / "system32";
    return std::filesystem::is_regular_file(system32 / "d3d11.dll", ec) && !ec &&
           std::filesystem::is_regular_file(system32 / "dxgi.dll", ec) && !ec;
}

bool IsWebView2InstalledInPrefix(const std::filesystem::path &winePrefix) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const std::array<fs::path, 2> appDirs = {
        winePrefix / "drive_c" / "Program Files (x86)" / "Microsoft" / "EdgeWebView" / "Application",
        winePrefix / "drive_c" / "Program Files" / "Microsoft" / "EdgeWebView" / "Application",
    };

    bool foundExecutable = false;
    for (const fs::path &appDir : appDirs) {
        if (!fs::is_directory(appDir, ec) || ec)
            continue;
        for (fs::directory_iterator it(appDir, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_directory(ec) || ec)
                continue;
            if (fs::is_regular_file(it->path() / "msedgewebview2.exe", ec) && !ec) {
                foundExecutable = true;
                break;
            }
        }
        if (foundExecutable)
            break;
    }
    if (!foundExecutable)
        return false;

    std::ifstream sysReg(winePrefix / "system.reg");
    if (!sysReg.is_open())
        return false;
    std::string line;
    while (std::getline(sysReg, line)) {
        if (line.find("F3017226-FE2A-4295-8BDF-00C3A9A7E4C5") != std::string::npos)
            return true;
    }
    return false;
}

int RunProcessAndWait(const std::string &exe,
                      const std::vector<std::string> &args,
                      const std::vector<std::pair<std::string, std::string>> &extraEnv,
                      const std::function<bool()> &isCancelled = {}) {
    std::vector<std::string> argvStorage;
    argvStorage.reserve(args.size() + 1);
    argvStorage.push_back(exe);
    argvStorage.insert(argvStorage.end(), args.begin(), args.end());

    std::vector<char *> argvPtrs;
    argvPtrs.reserve(argvStorage.size() + 1);
    for (auto &arg : argvStorage)
        argvPtrs.push_back(arg.data());
    argvPtrs.push_back(nullptr);

    std::vector<std::string> envStrings;
    for (char **ep = environ; ep && *ep; ++ep) {
        std::string_view text(*ep);
        bool overridden = false;
        for (const auto &[name, value] : extraEnv) {
            if (text.size() > name.size() && text[name.size()] == '=' && text.starts_with(name)) {
                overridden = true;
                break;
            }
        }
        if (!overridden)
            envStrings.emplace_back(text);
    }
    for (const auto &[name, value] : extraEnv)
        envStrings.push_back(name + "=" + value);

    std::vector<char *> envPtrs;
    envPtrs.reserve(envStrings.size() + 1);
    for (auto &entry : envStrings)
        envPtrs.push_back(entry.data());
    envPtrs.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);

    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
    posix_spawnattr_setpgroup(&attr, 0);

    pid_t pid = 0;
    const bool isAbsolute = std::filesystem::path(exe).is_absolute();
    const int spawnErr = isAbsolute
        ? posix_spawn(&pid, exe.c_str(), &actions, &attr, argvPtrs.data(), envPtrs.data())
        : posix_spawnp(&pid, exe.c_str(), &actions, &attr, argvPtrs.data(), envPtrs.data());
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attr);
    if (spawnErr != 0)
        return -1;

    int status = 0;
    auto lastCancelPoll = std::chrono::steady_clock::now();
    while (true) {
        const pid_t result = waitpid(pid, &status, isCancelled ? WNOHANG : 0);
        if (result == pid) {
            if (WIFEXITED(status))
                return WEXITSTATUS(status);
            return -1;
        }
        if (result < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        const auto now = std::chrono::steady_clock::now();
        if (isCancelled && now - lastCancelPoll >= std::chrono::milliseconds(250)) {
            lastCancelPoll = now;
            if (isCancelled()) {
                kill(-pid, SIGTERM);
                pid_t reaped = 0;
                for (int i = 0; i < 40 && (reaped = waitpid(pid, &status, WNOHANG)) == 0; ++i)
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                if (reaped == 0) {
                    kill(-pid, SIGKILL);
                    waitpid(pid, &status, 0);
                }
                return -1;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

bool DownloadFileWithProgress(const std::string &url,
                              const std::filesystem::path &destPath,
                              const std::function<bool(double)> &onProgress) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(destPath.parent_path(), ec);
    if (ec)
        return false;

    const fs::path tempPath = destPath.string() + ".part";
    fs::remove(tempPath, ec);

    std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        return false;

    auto lastReport = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    double lastProgress = -2.0;

    cpr::Session session;
    session.SetUrl(cpr::Url{url});
    session.SetRedirect(cpr::Redirect{true});
    session.SetConnectTimeout(cpr::ConnectTimeout{std::chrono::seconds(30)});
    session.SetLowSpeed(cpr::LowSpeed{1024, 60});
    session.SetProgressCallback(cpr::ProgressCallback{
        [&](cpr::cpr_pf_arg_t downloadTotal, cpr::cpr_pf_arg_t downloadNow,
            cpr::cpr_pf_arg_t, cpr::cpr_pf_arg_t, intptr_t) -> bool {
            if (!onProgress)
                return true;
            const double progress = downloadTotal > 0
                ? std::clamp(static_cast<double>(downloadNow) / static_cast<double>(downloadTotal), 0.0, 1.0)
                : -1.0;
            const auto now = std::chrono::steady_clock::now();
            if (now - lastReport >= std::chrono::milliseconds(50) ||
                std::abs(progress - lastProgress) >= 0.01) {
                lastReport = now;
                lastProgress = progress;
                return onProgress(progress);
            }
            return true;
        }
    });

    const cpr::Response response = session.Download(out);
    out.close();
    if (!out || response.error.code != cpr::ErrorCode::OK ||
        response.status_code < 200 || response.status_code >= 300) {
        fs::remove(tempPath, ec);
        return false;
    }

    fs::rename(tempPath, destPath, ec);
    if (ec) {
        fs::remove(tempPath, ec);
        return false;
    }
    return true;
}

std::optional<std::string> CustomWineExe(Registry *registry) {
    if (registry == nullptr)
        return std::nullopt;
    std::string exe = registry->GetKeyValue<std::string>("wine.exe").value_or("");
    if (exe.empty() || exe == "wine")
        return std::nullopt;
    return exe;
}

std::string WebView2PolicyArgs(uint16_t emuHttpsPort) {
    return "--host-resolver-rules=\"MAP *.roblox.com 127.0.0.1:" + std::to_string(emuHttpsPort) +
        ",MAP roblox.com 127.0.0.1:" + std::to_string(emuHttpsPort) +
        "\" --ignore-certificate-errors --no-sandbox --disable-gpu --disable-gpu-sandbox "
        "--disable-features=RendererCodeIntegrity";
}

bool ConfigureWineWebView2Policy(const std::string &wineExe,
                                 const std::filesystem::path &winePrefix,
                                 uint16_t emuHttpsPort,
                                 const std::function<bool()> &isCancelled = {}) {
    // Under Wine, Chromium/Edge WebView2 child processes crash unless the sandbox and GPU process
    // are disabled. Setting the HKLM policy key ensures both the emulator host-resolver rules and
    // the Wine stability flags are applied together (HKLM policy overrides WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS).
    const std::string desiredArgs = WebView2PolicyArgs(emuHttpsPort);

    const std::filesystem::path stampPath = winePrefix / ".noobwarrior-wv2-args";
    if (ReadTrimmedStamp(stampPath) == desiredArgs)
        return true;

    const std::vector<std::pair<std::string, std::string>> wineEnv = {
        {"WINEPREFIX", winePrefix.generic_string()},
        {"WINEDEBUG", "-all"},
    };
    const int rc = RunProcessAndWait(
        wineExe,
        {"reg", "add",
         "HKLM\\Software\\Policies\\Microsoft\\Edge\\WebView2\\AdditionalBrowserArguments",
         "/v", "*", "/t", "REG_SZ", "/d", desiredArgs, "/f"},
        wineEnv, isCancelled);
    if (rc != 0)
        return false;

    // Remove any stale HKCU override that could shadow HKLM.
    RunProcessAndWait(
        wineExe,
        {"reg", "delete",
         "HKCU\\Software\\Policies\\Microsoft\\Edge\\WebView2\\AdditionalBrowserArguments",
         "/v", "*", "/f"},
        wineEnv, isCancelled);

    WriteStamp(stampPath, desiredArgs);
    return true;
}
#endif

}

std::optional<Engine> NoobWarrior::InspectEngineDirectory(const std::filesystem::path &dir) {
    {
        std::error_code androidEc;
        const std::filesystem::path library = dir / "libroblox.so";
        const std::filesystem::path versionFile = dir / "android-version.txt";
        if (std::filesystem::is_regular_file(library, androidEc) && std::filesystem::is_regular_file(versionFile, androidEc)) {
            std::ifstream in(versionFile);
            std::string version;
            std::getline(in, version);
            while (!version.empty() && std::isspace(static_cast<unsigned char>(version.back())))
                version.pop_back();
            Engine engine {};
            engine.Source       = EngineSource::Local;
            engine.Os           = EngineOs::Android;
            engine.Type         = EngineType::Roblox;
            engine.Side         = EngineSide::Client;
            engine.Hash         = dir.filename().string();
            engine.FilePath     = library;
            engine.Architecture = ReadElfArchitecture(library);
            engine.Version      = version;
            return engine;
        }
    }

    {
        std::error_code wasmEc;
        const std::filesystem::path wasm = dir / "WebClient.wasm";
        if (std::filesystem::is_regular_file(wasm, wasmEc)
                && std::filesystem::is_regular_file(dir / "WasmPlayer.js", wasmEc)
                && std::filesystem::is_regular_file(dir / "WebClient.js", wasmEc)) {
            Engine engine {};
            engine.Source       = EngineSource::Local;
            engine.Os           = EngineOs::Web;
            engine.Type         = EngineType::Roblox;
            engine.Side         = EngineSide::Client;
            engine.Hash         = dir.filename().string();
            engine.FilePath     = wasm;
            engine.Architecture = EngineArchitecture::wasm32;
            // client-settings/client-version.json is whatever was live when it was archived, not this build.
            std::ifstream report(dir / "download-report.json");
            nlohmann::json json = nlohmann::json::parse(report, nullptr, false);
            if (json.is_object() && json.contains("engineVersion") && json["engineVersion"].is_string())
                engine.Version = json["engineVersion"].get<std::string>();
            return engine;
        }
    }

    static const std::unordered_map<std::string, EngineSide> exeToSide = {
        {"RobloxPlayerBeta.exe", EngineSide::Client},
        {"RCCService.exe",       EngineSide::Server},
        {"RobloxStudioBeta.exe", EngineSide::Studio},
    };

    std::error_code ec;
    std::filesystem::path exe;
    EngineSide side {};
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        auto found = exeToSide.find(it->path().filename().string());
        if (found != exeToSide.end()) {
            exe = it->path();
            side = found->second;
            break;
        }
    }
    if (exe.empty()) return std::nullopt;

    Engine engine {};
    engine.Source       = EngineSource::Local;
    engine.Os           = EngineOs::Windows;
    engine.Type         = EngineType::Roblox;
    engine.Side         = side;
    engine.Hash         = dir.filename().string();
    engine.FilePath     = exe;
    engine.Architecture = Pe::ReadMachine(exe) == Pe::Machine::x86_64 ? EngineArchitecture::x86_64
                                                                      : EngineArchitecture::x86;
    engine.Version      = Pe::ReadProductVersion(exe);
    return engine;
}

std::vector<Engine> Core::GetInstalledEngines() {
    std::vector<Engine> engines;
    std::filesystem::path enginesDir = GetUserDataDir() / NW_PATH_ENGINES;
    if (!std::filesystem::exists(enginesDir))
        return engines;

    // Collect entries sorted by last_write_time ascending so older (earlier-installed)
    // engines are preferred when PickBestMatch falls back to side-only matching.
    std::vector<std::filesystem::directory_entry> entries;
    for (const auto &entry : std::filesystem::directory_iterator(enginesDir)) {
        if (entry.is_directory())
            entries.push_back(entry);
    }
    std::sort(entries.begin(), entries.end(), [](const auto &a, const auto &b) {
        return a.last_write_time() < b.last_write_time();
    });

    for (const auto &entry : entries) {
        if (auto engine = InspectEngineDirectory(entry.path())) {
            /* Out("Engine", "Detected engine in \"{}\": side={} arch={} version=\"{}\"",
                entry.path().filename().string(),
                EngineSideAsString(engine->Side),
                ArchitectureAsString(engine->Architecture),
                engine->Version); */
            engines.push_back(*engine);
        } /* else {
            Out("Engine", "Skipping \"{}\" - no recognised Roblox executable found inside",
                entry.path().filename().string());
        }*/
    }
    return engines;
}

std::vector<Engine> Core::GetAllEngines() {
    return {};
}

int NoobWarrior::ParseEraVersion(const std::string &version) {
    if (version.empty()) return -1;
    size_t firstDot = version.find('.');
    if (firstDot == std::string::npos) return -1;
    size_t secondDot = version.find('.', firstDot + 1);
    std::string era = version.substr(firstDot + 1,
        secondDot == std::string::npos ? std::string::npos : secondDot - firstDot - 1);
    try { return std::stoi(era); } catch (...) { return -1; }
}

bool NoobWarrior::IsModernClientEra(int era) {
    return era >= 700;
}

bool NoobWarrior::AreClientAndServerErasCompatible(int clientEra, int serverEra) {
    if (clientEra < 0 || serverEra < 0)
        return false;
    if (clientEra == serverEra)
        return true;
    // Modern Studio 0.749 servers are joined by Android 2.748 (and adjacent modern builds).
    return IsModernClientEra(clientEra) && IsModernClientEra(serverEra) && std::abs(clientEra - serverEra) <= 1;
}

bool NoobWarrior::IsAndroidRuntimeSupportedOnHost() {
#if defined(_WIN32) || (defined(__APPLE__) && defined(__aarch64__)) || (defined(__linux__) && defined(__x86_64__) && !defined(__ANDROID__)) || defined(__ANDROID__)
    return true;
#else
    return false;
#endif
}

EngineArchitecture NoobWarrior::GetAndroidRuntimeArchitecture() {
    return kAndroidHostArchitecture;
}

const char *NoobWarrior::EngineOsAsQueryValue(EngineOs os) {
    switch (os) {
    case EngineOs::Windows: return "windows";
    case EngineOs::Mac:     return "mac";
    case EngineOs::Linux:   return "linux";
    case EngineOs::Android: return "android";
    case EngineOs::Ios:     return "ios";
    case EngineOs::Web:     return "web";
    }
    return "windows";
}

const char *NoobWarrior::EngineArchitectureAsQueryValue(EngineArchitecture arch) {
    return ArchitectureAsString(arch);
}

std::optional<EngineOs> NoobWarrior::ParseEngineOsQueryValue(const std::string &value) {
    std::string os = value;
    std::transform(os.begin(), os.end(), os.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (os.empty() || os == "windows") return EngineOs::Windows;
    if (os == "android") return EngineOs::Android;
    if (os == "mac" || os == "macos") return EngineOs::Mac;
    if (os == "linux") return EngineOs::Linux;
    if (os == "ios") return EngineOs::Ios;
    if (os == "web") return EngineOs::Web;
    return std::nullopt;
}

std::optional<EngineArchitecture> NoobWarrior::ParseEngineArchitectureQueryValue(const std::string &value) {
    std::string arch = value;
    std::transform(arch.begin(), arch.end(), arch.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (arch == "x86_64" || arch == "x64" || arch == "amd64") return EngineArchitecture::x86_64;
    if (arch == "arm64" || arch == "aarch64" || arch == "arm64-v8a") return EngineArchitecture::arm64;
    if (arch == "x86" || arch == "i386" || arch == "i686") return EngineArchitecture::x86;
    if (arch == "wasm32") return EngineArchitecture::wasm32;
    return std::nullopt;
}

static std::optional<Engine> PickBestMatch(const std::vector<Engine> &installed, const Engine &want) {
    const Engine *exactMatch = nullptr;
    const Engine *closestEra = nullptr;
    int           closestDelta = INT_MAX;
    const Engine *sideOnlyFallback = nullptr;

    const int wantEra = ParseEraVersion(want.Version);

    for (const auto &candidate : installed) {
        if (!want.Hash.empty() && candidate.Hash != want.Hash)
            continue;
        if (candidate.Side != want.Side)
            continue;
        // A WebClient runs in a browser, so a native launch must never resolve to one.
        if ((candidate.Os == EngineOs::Web) != (want.Os == EngineOs::Web))
            continue;
        if (want.Os == EngineOs::Android && candidate.Os != EngineOs::Android)
            continue;
        if (candidate.Os == EngineOs::Android) {
            if (!IsAndroidRuntimeSupportedOnHost())
                continue;
            if (want.Hash.empty() && candidate.Architecture != GetAndroidRuntimeArchitecture())
                continue;
            // Only modern clients run on the Android Runtime; never match Android for legacy eras.
            if (want.Os != EngineOs::Android && wantEra >= 0 && !IsModernClientEra(wantEra))
                continue;
        }

        if (!want.Version.empty() && !candidate.Version.empty()
                && candidate.Version == want.Version) {
            exactMatch = &candidate;
            break;
        }

        const int candidateEra = ParseEraVersion(candidate.Version);
        if (wantEra >= 0 && candidateEra >= 0) {
            int delta = std::abs(wantEra - candidateEra);
            if (delta < closestDelta) {
                closestDelta = delta;
                closestEra = &candidate;
            }
        }

        if (sideOnlyFallback == nullptr)
            sideOnlyFallback = &candidate;
    }

    if (exactMatch) return *exactMatch;
    if (closestEra) return *closestEra;
    if (sideOnlyFallback) return *sideOnlyFallback;
    return std::nullopt;
}

std::optional<Engine> NoobWarrior::PickDownloadableEngine(const std::vector<Engine> &installed, const Engine &want,
                                                          std::optional<EngineArchitecture> arch) {
    const Engine *exact = nullptr;
    const Engine *sameEra = nullptr;
    const Engine *compatibleEra = nullptr;
    const Engine *anyOfSide = nullptr;
    const int wantEra = ParseEraVersion(want.Version);

    // Only modern clients support the Android Runtime; refuse Android matches for legacy eras.
    if (want.Os == EngineOs::Android && wantEra >= 0 && !IsModernClientEra(wantEra))
        return std::nullopt;

    for (const auto &candidate : installed) {
        if (candidate.Side != want.Side || candidate.Os != want.Os)
            continue;
        if (arch.has_value() && candidate.Architecture != *arch)
            continue;
        if (!want.Hash.empty()) {
            if (candidate.Hash == want.Hash)
                return candidate;
            continue;
        }
        if (want.Version.empty()) {
            if (want.Os == EngineOs::Android) {
                const int candidateEra = ParseEraVersion(candidate.Version);
                if (candidateEra >= 0 && !IsModernClientEra(candidateEra))
                    continue;
            }
            if (anyOfSide == nullptr)
                anyOfSide = &candidate;
            continue;
        }
        if (!candidate.Version.empty() && candidate.Version == want.Version) {
            exact = &candidate;
            break;
        }
        const int candidateEra = ParseEraVersion(candidate.Version);
        if (wantEra >= 0 && candidateEra >= 0) {
            if (candidateEra == wantEra && sameEra == nullptr)
                sameEra = &candidate;
            else if (AreClientAndServerErasCompatible(candidateEra, wantEra) && compatibleEra == nullptr)
                compatibleEra = &candidate;
        }
    }

    if (exact) return *exact;
    if (sameEra) return *sameEra;
    if (compatibleEra) return *compatibleEra;
    if (want.Version.empty() && anyOfSide) return *anyOfSide;
    return std::nullopt;
}

std::vector<DownloadableEngineInfo> NoobWarrior::ListDownloadableEngines(const std::vector<Engine> &installed,
                                                                         const std::string &serverVersion) {
    std::vector<DownloadableEngineInfo> offers;
    if (serverVersion.empty())
        return offers;

    Engine want {};
    want.Side = EngineSide::Client;
    want.Os = EngineOs::Windows;
    want.Version = serverVersion;
    if (PickDownloadableEngine(installed, want).has_value())
        offers.push_back({EngineSide::Client, EngineOs::Windows, std::nullopt});

    const int serverEra = ParseEraVersion(serverVersion);
    if (IsModernClientEra(serverEra)) {
        want.Os = EngineOs::Android;
        for (EngineArchitecture arch : {EngineArchitecture::x86_64, EngineArchitecture::arm64}) {
            if (PickDownloadableEngine(installed, want, arch).has_value())
                offers.push_back({EngineSide::Client, EngineOs::Android, arch});
        }
    }
    return offers;
}

std::filesystem::path Core::GetEngineDirectory(const Engine &engine) {
    if (!engine.Hash.empty()) {
        std::filesystem::path candidate = GetUserDataDir() / NW_PATH_ENGINES / engine.Hash;
        if (std::filesystem::exists(candidate))
            return candidate;
    }
    if (auto picked = PickBestMatch(GetInstalledEngines(), engine))
        return GetUserDataDir() / NW_PATH_ENGINES / picked->Hash;
    return {};
}

std::optional<Engine> Core::ResolveInstalledEngine(const Engine &want) {
    return PickBestMatch(GetInstalledEngines(), want);
}

static std::string ReadApkVersionName(zip_t *apk) {
    zip_stat_t st;
    if (zip_stat(apk, "AndroidManifest.xml", 0, &st) != 0)
        return {};
    zip_file_t *file = zip_fopen(apk, "AndroidManifest.xml", 0);
    if (file == nullptr)
        return {};
    std::vector<unsigned char> data(static_cast<size_t>(st.size));
    zip_int64_t read = zip_fread(file, data.data(), data.size());
    zip_fclose(file);
    if (read <= 0)
        return {};
    data.resize(static_cast<size_t>(read));

    // The binary manifest keeps versionName in its UTF-16 string pool. Roblox's app versions are
    // shaped major.era.build with a three-digit era, which nothing else in the pool resembles.
    static const std::regex kAppVersion(R"(^\d+\.\d{3}\.\d+$)");
    std::string current;
    auto flush = [&]() -> std::string {
        std::string candidate;
        if (std::regex_match(current, kAppVersion))
            candidate = current;
        current.clear();
        return candidate;
    };
    for (size_t i = 0; i + 1 < data.size(); i += 2) {
        unsigned char c = data[i];
        if (data[i + 1] == 0 && (std::isdigit(c) || c == '.')) {
            current += static_cast<char>(c);
            continue;
        }
        if (std::string found = flush(); !found.empty())
            return found;
    }
    return flush();
}

static bool ExtractAndroidApk(const std::filesystem::path &apkPath, const std::filesystem::path &staging,
                              std::string &version, std::string &error,
                              const std::function<void(double)> &progress) {
    namespace fs = std::filesystem;
    int zipError = 0;
    zip_t *apk = zip_open(apkPath.string().c_str(), ZIP_RDONLY, &zipError);
    if (apk == nullptr) {
        error = "\"" + apkPath.string() + "\" could not be opened as an APK.";
        return false;
    }
    version = ReadApkVersionName(apk);
    if (version.empty()) {
        zip_close(apk);
        error = "Could not read the Roblox app version from \"" + apkPath.string() + "\".";
        return false;
    }

    const std::string libPrefix = std::string("lib/") + kAndroidAbi + "/";
    const std::string assetPrefix = "assets/";
    const fs::path assetRoot = staging / "root" / "data" / "app" / "com.roblox.client" / "assets";
    std::vector<std::pair<zip_uint64_t, fs::path>> entries;
    uint64_t totalBytes = 0;
    bool hasLibrary = false;
    const zip_int64_t count = zip_get_num_entries(apk, 0);
    for (zip_int64_t i = 0; i < count; i++) {
        zip_stat_t st;
        if (zip_stat_index(apk, static_cast<zip_uint64_t>(i), 0, &st) != 0 || st.name == nullptr)
            continue;
        std::string name = st.name;
        if (name.empty() || name.back() == '/' || name.find("..") != std::string::npos)
            continue;
        fs::path target;
        if (name.starts_with(libPrefix) && name.find('/', libPrefix.size()) == std::string::npos) {
            target = staging / name.substr(libPrefix.size());
            hasLibrary |= name == libPrefix + "libroblox.so";
        } else if (name.starts_with(assetPrefix)) {
            target = assetRoot / fs::path(name.substr(assetPrefix.size()));
        } else {
            continue;
        }
        entries.emplace_back(static_cast<zip_uint64_t>(i), target);
        totalBytes += st.size;
    }
    if (!hasLibrary) {
        zip_close(apk);
        error = "\"" + apkPath.string() + "\" has no " + kAndroidAbi + " libroblox.so; an APK with " + kAndroidAbi +
                " libraries is required.";
        return false;
    }

    std::error_code ec;
    uint64_t doneBytes = 0;
    std::vector<char> buffer(1 << 16);
    for (auto [index, target] : entries) {
#if defined(_WIN32)
        // Deep asset paths under a long profile directory pass MAX_PATH, which the extended-length
        // form lifts without needing the process to be long-path aware.
        target = fs::path(L"\\\\?\\" + fs::absolute(target, ec).make_preferred().wstring());
#endif
        fs::create_directories(target.parent_path(), ec);
        zip_file_t *in = zip_fopen_index(apk, index, 0);
        std::ofstream out(target, std::ios::binary);
        if (in == nullptr || !out) {
            if (in != nullptr)
                zip_fclose(in);
            zip_close(apk);
            error = "Could not extract \"" + target.string() + "\".";
            return false;
        }
        zip_int64_t n;
        while ((n = zip_fread(in, buffer.data(), buffer.size())) > 0) {
            out.write(buffer.data(), n);
            doneBytes += static_cast<uint64_t>(n);
        }
        zip_fclose(in);
        if (progress && totalBytes > 0)
            progress(static_cast<double>(doneBytes) / static_cast<double>(totalBytes));
    }
    zip_close(apk);
    std::ofstream(staging / "android-version.txt") << version << "\n";
    return true;
}

std::optional<Engine> Core::ImportEngine(const std::filesystem::path &input, std::string &error,
                                         const std::function<void(double)> &progress) {
    namespace fs = std::filesystem;
    std::error_code ec;

    if (fs::is_regular_file(input, ec) && input.extension() == ".apk") {
        const fs::path enginesDir = GetUserDataDir() / NW_PATH_ENGINES;
        fs::create_directories(enginesDir, ec);
        const fs::path staging = GetUserDataDir() / ".engine-import" / "android";
        fs::remove_all(staging, ec);
        std::string version;
        if (!ExtractAndroidApk(input, staging, version, error, progress)) {
            fs::remove_all(staging, ec);
            return std::nullopt;
        }
        for (const auto &installed : GetInstalledEngines()) {
            if (installed.Os == EngineOs::Android && installed.Version == version) {
                fs::remove_all(staging, ec);
                error = "Android client " + version + " is already installed as \"" + installed.Hash + "\".";
                return std::nullopt;
            }
        }
        std::string uniqueName = "android-" + version;
        for (int i = 2; fs::exists(enginesDir / uniqueName, ec); i++)
            uniqueName = "android-" + version + "-" + std::to_string(i);
        fs::rename(staging, enginesDir / uniqueName, ec);
        if (ec) {
            error = "Could not move the extracted APK into \"" + (enginesDir / uniqueName).string() + "\": " + ec.message();
            fs::remove_all(staging, ec);
            return std::nullopt;
        }
        fs::remove(staging.parent_path(), ec);
        Out("Engine", "Imported Android client {} from \"{}\" as \"{}\"", version, input.string(), uniqueName);
        return InspectEngineDirectory(enginesDir / uniqueName);
    }

    fs::path source = input;
    if (fs::is_regular_file(source, ec))
        source = source.parent_path();
    if (!fs::is_directory(source, ec)) {
        error = "\"" + input.string() + "\" is not a folder.";
        return std::nullopt;
    }

    auto detected = InspectEngineDirectory(source);
    if (!detected) {
        error = "No RobloxPlayerBeta.exe, RobloxStudioBeta.exe, RCCService.exe or WebClient.wasm was found in \"" + source.string() + "\".";
        return std::nullopt;
    }

    const fs::path enginesDir = GetUserDataDir() / NW_PATH_ENGINES;
    fs::create_directories(enginesDir, ec);
    if (fs::equivalent(source.parent_path(), enginesDir, ec)) {
        error = "This build is already installed.";
        return std::nullopt;
    }

    for (const auto &installed : GetInstalledEngines()) {
        if (installed.Side == detected->Side && installed.Os == detected->Os
                && installed.Version == detected->Version
                && installed.Architecture == detected->Architecture) {
            error = EngineSideAsString(installed.Side) + " " + installed.Version + " is already installed as \"" + installed.Hash + "\".";
            return std::nullopt;
        }
    }

    std::string name;
    if (auto supported = FindSupportedEngine(*detected))
        name = supported->Hash;
    else if (source.filename().string().starts_with("version-"))
        name = source.filename().string();
    else if (detected->Os == EngineOs::Android)
        name = "android-" + (detected->Version.empty() ? "unknown" : detected->Version);
    else {
        name = EngineSideAsString(detected->Side) + "-" + (detected->Version.empty() ? "unknown" : detected->Version);
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) {
            return std::isalnum(c) || c == '.' || c == '-' ? static_cast<char>(std::tolower(c)) : '_';
        });
    }
    std::string uniqueName = name;
    for (int i = 2; fs::exists(enginesDir / uniqueName, ec); i++)
        uniqueName = name + "-" + std::to_string(i);

    const fs::path staging = GetUserDataDir() / ".engine-import" / uniqueName;
    fs::remove_all(staging, ec);

    std::vector<fs::path> files;
    uintmax_t totalBytes = 0;
    for (fs::recursive_directory_iterator it(source, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec)) {
            files.push_back(it->path());
            totalBytes += it->file_size(ec);
        }
    }
    if (ec) {
        error = "Could not read \"" + source.string() + "\": " + ec.message();
        return std::nullopt;
    }

    uintmax_t copiedBytes = 0;
    for (const auto &file : files) {
        const fs::path target = staging / fs::relative(file, source, ec);
        if (!ec) fs::create_directories(target.parent_path(), ec);
        if (!ec) fs::copy_file(file, target, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            error = "Could not copy \"" + file.string() + "\": " + ec.message();
            fs::remove_all(staging, ec);
            return std::nullopt;
        }
        copiedBytes += fs::file_size(file, ec);
        if (progress && totalBytes > 0)
            progress(static_cast<double>(copiedBytes) / static_cast<double>(totalBytes));
    }

    const fs::path destination = enginesDir / uniqueName;
    fs::rename(staging, destination, ec);
    if (ec) {
        error = "Could not move the copied files into \"" + destination.string() + "\": " + ec.message();
        fs::remove_all(staging, ec);
        return std::nullopt;
    }
    fs::remove(staging.parent_path(), ec);

    Out("Engine", "Imported \"{}\" as \"{}\"", source.string(), uniqueName);
    detected->Hash = uniqueName;
    detected->FilePath = destination / detected->FilePath.filename();
    return detected;
}

bool Core::UninstallEngine(const Engine &engine, std::string &error) {
    namespace fs = std::filesystem;
    if (engine.Hash.empty() || engine.Hash == "." || engine.Hash == ".."
            || engine.Hash.find_first_of("/\:") != std::string::npos) {
        error = "Invalid engine folder name.";
        return false;
    }
    std::error_code ec;
    const fs::path dir = GetUserDataDir() / NW_PATH_ENGINES / engine.Hash;
    if (!fs::is_directory(dir, ec)) {
        error = "\"" + dir.string() + "\" does not exist.";
        return false;
    }
    fs::remove_all(dir, ec);
    if (ec) {
        error = "Could not delete \"" + dir.string() + "\": " + ec.message() + ". Close any Roblox process using it and try again.";
        return false;
    }
    std::error_code cacheEc;
    fs::remove(GetUserDataDir() / NW_PATH_CACHE / "engine-downloads" / (engine.Hash + ".zip"), cacheEc);
    Out("Engine", "Uninstalled \"{}\"", engine.Hash);
    return true;
}

void Core::DiscoverEngines() {

}

bool Core::IsEngineInManifest(const Engine &engine) {
    auto installed = GetInstalledEngines();
    bool ok = PickBestMatch(installed, engine).has_value();
    if (!ok) {
        Out("Engine", "No installed engine matches side={} version=\"{}\" hash=\"{}\" "
                     "(scanned {} engine directories)",
            EngineSideAsString(engine.Side), engine.Version, engine.Hash, installed.size());
    }
    return ok;
}

bool Core::NeedsWineUpdate() {
#if (defined(__unix__) || defined(__APPLE__)) && !defined(__ANDROID__)
    const WinePlatformConfig &cfg = GetWinePlatformConfig();
    if (!cfg.AutoDownloadSupported)
        return false;
    const std::filesystem::path userDataDir = GetUserDataDir();
    const std::filesystem::path wineRoot = userDataDir / NW_PATH_WINE_ROOT;
    const std::filesystem::path winePrefix = ResolveWinePrefix(userDataDir, mRegistry);
    const uint16_t emuHttpsPort = mRegistry != nullptr
        ? static_cast<uint16_t>(mRegistry->GetKeyValue<int>("emu.https_port").value_or(53640))
        : 53640;
    return (!CustomWineExe(mRegistry) && !IsBundledWineCurrent(wineRoot, cfg)) ||
           !IsDxvkInstalledInPrefix(winePrefix, cfg) ||
           !IsWebView2InstalledInPrefix(winePrefix) ||
           ReadTrimmedStamp(winePrefix / ".noobwarrior-wv2-args") != WebView2PolicyArgs(emuHttpsPort);
#else
    return false;
#endif
}

void Core::UpdateWine(std::function<bool(WineUpdateState, double)> callback) {
#if (defined(__unix__) || defined(__APPLE__)) && !defined(__ANDROID__)
    const WinePlatformConfig &cfg = GetWinePlatformConfig();
    if (!cfg.AutoDownloadSupported) {
        Out("Wine", "Automatic Wine/DXVK/WebView2 download is currently a placeholder on this platform; using existing Wine setup.");
        if (callback)
            callback(WineUpdateState::Success, 1.0);
        return;
    }

    if (mWineUpdateRunning.exchange(true)) {
        Out("Wine", "A Wine update is already in progress.");
        if (callback)
            callback(WineUpdateState::Failed, 0.0);
        return;
    }
    if (mWineUpdateThread.joinable())
        mWineUpdateThread.join();
    mWineUpdateCancel.store(false);

    const std::filesystem::path userDataDir = GetUserDataDir();
    const std::filesystem::path wineRoot = userDataDir / NW_PATH_WINE_ROOT;
    const std::filesystem::path winePrefix = ResolveWinePrefix(userDataDir, mRegistry);
    const std::filesystem::path downloadsDir = userDataDir / NW_PATH_CACHE_DOWNLOADS;
    const uint16_t emuHttpsPort = mRegistry != nullptr
        ? static_cast<uint16_t>(mRegistry->GetKeyValue<int>("emu.https_port").value_or(53640))
        : 53640;

    const std::optional<std::string> customWine = CustomWineExe(mRegistry);

    mWineUpdateThread = std::thread([this, callback = std::move(callback), wineRoot, winePrefix, downloadsDir,
                                     emuHttpsPort, customWine, &cfg]() {
        namespace fs = std::filesystem;
        struct ResetGuard {
            std::atomic<bool> &Running;
            ~ResetGuard() { Running.store(false); }
        } resetGuard {mWineUpdateRunning};

        std::atomic<bool> cancelled {false};
        auto notify = [&](WineUpdateState state, double progress) -> bool {
            if (cancelled.load(std::memory_order_relaxed) || mWineUpdateCancel.load(std::memory_order_relaxed))
                return false;
            if (callback && !callback(state, progress)) {
                cancelled.store(true, std::memory_order_relaxed);
                return false;
            }
            return true;
        };
        auto pollCancelledFor = [&](WineUpdateState state) -> std::function<bool()> {
            return [&notify, state]() { return !notify(state, -1.0); };
        };
        auto fail = [&](const std::string &reason) {
            if (!cancelled.load(std::memory_order_relaxed))
                NoobWarrior::Out("Wine", "{}", reason);
            if (callback && !mWineUpdateCancel.load(std::memory_order_relaxed))
                callback(WineUpdateState::Failed, 0.0);
        };

        std::error_code ec;
        fs::create_directories(downloadsDir, ec);
        fs::create_directories(winePrefix, ec);

        // 1. Download and install Wine into <UserDataDir>/wine/root
        if (!customWine && !IsBundledWineCurrent(wineRoot, cfg)) {
            const fs::path wineArchive = downloadsDir / cfg.WineArchiveName;
            NoobWarrior::Out("Wine", "Downloading {} from {}", cfg.WineVersion, cfg.WineDownloadUrl);
            if (!notify(WineUpdateState::DownloadingWine, 0.0)) {
                fail("Wine download cancelled");
                return;
            }
            const bool downloaded = DownloadFileWithProgress(
                cfg.WineDownloadUrl, wineArchive,
                [&](double progress) { return notify(WineUpdateState::DownloadingWine, progress); });
            if (!downloaded) {
                fail("Failed to download Wine from " + std::string(cfg.WineDownloadUrl));
                return;
            }

            NoobWarrior::Out("Wine", "Extracting {} into {}", cfg.WineArchiveName, wineRoot.string());
            if (!notify(WineUpdateState::InstallingWine, -1.0)) {
                fs::remove(wineArchive, ec);
                fail("Wine installation cancelled");
                return;
            }

            // Shut down any old wineserver before swapping wine/root out from under it.
            const fs::path oldWineserver = wineRoot / "bin" / "wineserver";
            if (fs::is_regular_file(oldWineserver, ec) && !ec) {
                RunProcessAndWait(oldWineserver.string(), {"-k"},
                    {{"WINEPREFIX", winePrefix.generic_string()}, {"WINEDEBUG", "-all"}});
            }

            const fs::path stagingRoot = wineRoot.parent_path() / "root.staging";
            fs::remove_all(stagingRoot, ec);
            fs::create_directories(stagingRoot, ec);

            std::vector<std::string> tarArgs = {
                "-xf", wineArchive.string(),
                "-C", stagingRoot.string(),
                "--strip-components=" + std::to_string(cfg.WineStripComponents),
            };
            if (cfg.WineArchiveSubdir != nullptr && *cfg.WineArchiveSubdir != '\0')
                tarArgs.push_back(cfg.WineArchiveSubdir);

            const int tarRc = RunProcessAndWait("tar", tarArgs, {}, pollCancelledFor(WineUpdateState::InstallingWine));
            fs::remove(wineArchive, ec);
            if (tarRc != 0 || !fs::is_regular_file(stagingRoot / "bin" / "wine", ec) || ec) {
                fs::remove_all(stagingRoot, ec);
                fail("Failed to extract Wine archive into " + wineRoot.string());
                return;
            }

            const fs::path backupRoot = wineRoot.parent_path() / "root.old";
            fs::remove_all(backupRoot, ec);
            if (fs::exists(wineRoot, ec)) {
                fs::rename(wineRoot, backupRoot, ec);
                if (ec) {
                    fs::remove_all(stagingRoot, ec);
                    fail("Failed to move previous Wine directory aside: " + ec.message());
                    return;
                }
            }
            fs::rename(stagingRoot, wineRoot, ec);
            if (ec) {
                if (fs::exists(backupRoot, ec)) {
                    std::error_code restoreEc;
                    fs::rename(backupRoot, wineRoot, restoreEc);
                }
                fs::remove_all(stagingRoot, ec);
                fail("Failed to move extracted Wine into " + wineRoot.string() + ": " + ec.message());
                return;
            }
            fs::remove_all(backupRoot, ec);
            WriteStamp(wineRoot / ".noobwarrior-wine-version", cfg.WineVersion);
            NoobWarrior::Out("Wine", "Installed {} into {}", cfg.WineVersion, wineRoot.string());
        }

        const std::string wineExe = customWine ? *customWine : (wineRoot / "bin" / "wine").string();
        if (fs::path(wineExe).is_absolute() && (!fs::is_regular_file(wineExe, ec) || ec)) {
            fail("Wine binary is missing at " + wineExe);
            return;
        }

        const std::vector<std::pair<std::string, std::string>> wineEnv = {
            {"WINEPREFIX", winePrefix.generic_string()},
            {"WINEDEBUG", "-all"},
            {"WINEDLLOVERRIDES", "mscoree,mshtml="},
        };

        const bool needDxvk = !IsDxvkInstalledInPrefix(winePrefix, cfg);
        const bool needWebView2 = !IsWebView2InstalledInPrefix(winePrefix);
        if (needDxvk || needWebView2 || !fs::is_regular_file(winePrefix / "system.reg", ec)) {
            NoobWarrior::Out("Wine", "Initializing/updating Wine prefix at {}", winePrefix.string());
            const WineUpdateState initStage = needDxvk ? WineUpdateState::InstallingDxvk : WineUpdateState::InstallingWebView2;
            if (!notify(initStage, -1.0)) {
                fail("Wine prefix initialization cancelled");
                return;
            }
            if (RunProcessAndWait(wineExe, {"wineboot", "-u"}, wineEnv, pollCancelledFor(initStage)) != 0) {
                fail("Failed to initialize Wine prefix at " + winePrefix.string());
                return;
            }
        }

        // 2. Download and install DXVK into the Wine prefix
        if (needDxvk) {
            const fs::path dxvkArchive = downloadsDir / cfg.DxvkArchiveName;
            NoobWarrior::Out("Wine", "Downloading {} from {}", cfg.DxvkVersion, cfg.DxvkDownloadUrl);
            if (!notify(WineUpdateState::DownloadingDxvk, 0.0)) {
                fail("DXVK download cancelled");
                return;
            }
            const bool downloaded = DownloadFileWithProgress(
                cfg.DxvkDownloadUrl, dxvkArchive,
                [&](double progress) { return notify(WineUpdateState::DownloadingDxvk, progress); });
            if (!downloaded) {
                fail("Failed to download DXVK from " + std::string(cfg.DxvkDownloadUrl));
                return;
            }

            NoobWarrior::Out("Wine", "Installing {} into prefix {}", cfg.DxvkVersion, winePrefix.string());
            if (!notify(WineUpdateState::InstallingDxvk, -1.0)) {
                fs::remove(dxvkArchive, ec);
                fail("DXVK installation cancelled");
                return;
            }

            const fs::path dxvkExtract = downloadsDir / "dxvk-extract";
            fs::remove_all(dxvkExtract, ec);
            fs::create_directories(dxvkExtract, ec);
            const int tarRc = RunProcessAndWait("tar", {"-xf", dxvkArchive.string(), "-C", dxvkExtract.string()}, {}, pollCancelledFor(WineUpdateState::InstallingDxvk));
            fs::remove(dxvkArchive, ec);
            if (tarRc != 0) {
                fs::remove_all(dxvkExtract, ec);
                fail("Failed to extract DXVK archive");
                return;
            }

            fs::path x64Dir, x32Dir;
            for (fs::recursive_directory_iterator it(dxvkExtract, ec), end; !ec && it != end; it.increment(ec)) {
                if (!it->is_directory(ec) || ec)
                    continue;
                const std::string name = it->path().filename().string();
                if (name == "x64") x64Dir = it->path();
                else if (name == "x32") x32Dir = it->path();
            }

            std::set<std::string> installedDllStems;
            auto copyDllDir = [&](const fs::path &srcDir, const fs::path &dstDir) -> bool {
                if (srcDir.empty() || !fs::is_directory(srcDir, ec))
                    return true;
                fs::create_directories(dstDir, ec);
                if (ec)
                    return false;
                for (fs::directory_iterator it(srcDir, ec), end; !ec && it != end; it.increment(ec)) {
                    if (!it->is_regular_file(ec) || ec)
                        continue;
                    if (it->path().extension() != ".dll")
                        continue;
                    const fs::path dstFile = dstDir / it->path().filename();
                    std::error_code removeEc;
                    fs::remove(dstFile, removeEc);
                    fs::copy_file(it->path(), dstFile,
                                  fs::copy_options::overwrite_existing, ec);
                    if (ec)
                        return false;
                    installedDllStems.insert(it->path().stem().string());
                }
                return true;
            };

            const bool copied64 = copyDllDir(x64Dir, winePrefix / "drive_c" / "windows" / "system32");
            const bool copied32 = copyDllDir(x32Dir, winePrefix / "drive_c" / "windows" / "syswow64");
            fs::remove_all(dxvkExtract, ec);
            if (!copied64 || !copied32 || installedDllStems.empty()) {
                fail("Failed to copy DXVK DLLs into Wine prefix");
                return;
            }

            for (const std::string &stem : installedDllStems) {
                const int regRc = RunProcessAndWait(
                    wineExe,
                    {"reg", "add", "HKCU\\Software\\Wine\\DllOverrides",
                     "/v", stem, "/t", "REG_SZ", "/d", "native", "/f"},
                    wineEnv, pollCancelledFor(WineUpdateState::InstallingDxvk));
                if (regRc != 0) {
                    fail("Failed to register Wine DLL override for " + stem);
                    return;
                }
            }

            WriteStamp(winePrefix / ".noobwarrior-dxvk-version", cfg.DxvkVersion);
            NoobWarrior::Out("Wine", "Installed {} ({} DLL overrides) into {}",
                      cfg.DxvkVersion, installedDllStems.size(), winePrefix.string());
        }

        // 3. Download and install WebView2 Runtime into the Wine prefix
        if (needWebView2) {
            const fs::path wv2Installer = downloadsDir / cfg.WebView2InstallerName;
            NoobWarrior::Out("Wine", "Downloading WebView2 Runtime from {}", cfg.WebView2DownloadUrl);
            if (!notify(WineUpdateState::DownloadingWebView2, 0.0)) {
                fail("WebView2 download cancelled");
                return;
            }
            const bool downloaded = DownloadFileWithProgress(
                cfg.WebView2DownloadUrl, wv2Installer,
                [&](double progress) { return notify(WineUpdateState::DownloadingWebView2, progress); });
            if (!downloaded) {
                fail("Failed to download WebView2 Runtime from " + std::string(cfg.WebView2DownloadUrl));
                return;
            }

            NoobWarrior::Out("Wine", "Installing WebView2 Runtime silently into {}", winePrefix.string());
            if (!notify(WineUpdateState::InstallingWebView2, -1.0)) {
                fs::remove(wv2Installer, ec);
                fail("WebView2 installation cancelled");
                return;
            }

            const std::vector<std::pair<std::string, std::string>> wv2Env = {
                {"WINEPREFIX", winePrefix.generic_string()},
                {"WINEDEBUG", "-all"},
            };
            const int installRc = RunProcessAndWait(
                wineExe,
                {wv2Installer.string(), "/silent", "/install"},
                wv2Env, pollCancelledFor(WineUpdateState::InstallingWebView2));
            fs::remove(wv2Installer, ec);
            if (installRc != 0 || !IsWebView2InstalledInPrefix(winePrefix)) {
                fail("WebView2 Runtime silent installation failed (exit code " + std::to_string(installRc) + ")");
                return;
            }
            NoobWarrior::Out("Wine", "Installed WebView2 Runtime into {}", winePrefix.string());
        }

        // 4. Configure WebView2 browser arguments policy for Wine + local emulator routing
        if (!ConfigureWineWebView2Policy(wineExe, winePrefix, emuHttpsPort,
                                         pollCancelledFor(WineUpdateState::InstallingWebView2))) {
            fail("Failed to configure WebView2 policy in Wine registry");
            return;
        }

        if (callback && !mWineUpdateCancel.load(std::memory_order_relaxed))
            callback(WineUpdateState::Success, 1.0);
    });
#else
    if (callback)
        callback(WineUpdateState::Success, 1.0);
#endif
}

void Core::CancelWineUpdate() {
    mWineUpdateCancel.store(true);
    if (mWineUpdateThread.joinable())
        mWineUpdateThread.join();
}

namespace {

constexpr uint64_t kMaxEngineArchiveDownloadBytes = 2ULL * 1024 * 1024 * 1024; // 2 GiB

bool DownloadEngineArchive(const std::string &url, const std::filesystem::path &destination,
                           std::string &error, bool &cancelled,
                           const std::function<bool(double)> &progress,
                           const std::atomic<bool> *cancelFlag) {
    namespace fs = std::filesystem;
    cancelled = false;
    std::error_code ec;
    fs::create_directories(destination.parent_path(), ec);
    if (ec) {
        error = "Could not create the downloads folder: " + ec.message();
        return false;
    }

    const fs::path temporary = destination.parent_path() / (destination.filename().string() + ".part");
    fs::remove(temporary, ec);
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        error = "Could not open the download file for writing.";
        return false;
    }

    auto lastReport = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    double lastProgress = -2.0;
    bool callbackCancelled = false;
    bool exceededLimit = false;

    cpr::Session session;
    session.SetUrl(cpr::Url{url});
    session.SetVerifySsl(cpr::VerifySsl{false}); // hosts usually have self-signed certificates
    session.SetRedirect(cpr::Redirect{false});   // do not follow redirects with TLS verification disabled
    session.SetConnectTimeout(cpr::ConnectTimeout{std::chrono::seconds(30)});
    session.SetLowSpeed(cpr::LowSpeed{1024, 120});
    session.SetProgressCallback(cpr::ProgressCallback{
        [&](cpr::cpr_pf_arg_t total, cpr::cpr_pf_arg_t now,
            cpr::cpr_pf_arg_t, cpr::cpr_pf_arg_t, intptr_t) -> bool {
            if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_relaxed)) {
                callbackCancelled = true;
                return false;
            }
            if ((total > 0 && static_cast<uint64_t>(total) > kMaxEngineArchiveDownloadBytes) ||
                (now > 0 && static_cast<uint64_t>(now) > kMaxEngineArchiveDownloadBytes)) {
                exceededLimit = true;
                return false;
            }
            if (!progress)
                return true;
            const double fraction = total > 0
                ? std::clamp(static_cast<double>(now) / static_cast<double>(total), 0.0, 1.0)
                : -1.0;
            const auto time = std::chrono::steady_clock::now();
            if (time - lastReport >= std::chrono::milliseconds(50) ||
                std::abs(fraction - lastProgress) >= 0.01) {
                lastReport = time;
                lastProgress = fraction;
                if (!progress(fraction)) {
                    callbackCancelled = true;
                    return false;
                }
            }
            return true;
        }
    });

    const cpr::Response response = session.Download(out);
    out.close();

    if (callbackCancelled || (cancelFlag != nullptr && cancelFlag->load(std::memory_order_relaxed))) {
        fs::remove(temporary, ec);
        cancelled = true;
        error = "The download was cancelled.";
        return false;
    }
    if (exceededLimit) {
        fs::remove(temporary, ec);
        error = "The downloaded engine archive exceeds the maximum allowed size.";
        return false;
    }
    if (response.error.code != cpr::ErrorCode::OK) {
        fs::remove(temporary, ec);
        error = response.error.message.empty() ? "Could not reach the server." : response.error.message;
        return false;
    }
    if (!out) {
        fs::remove(temporary, ec);
        error = "Could not finish writing the downloaded engine to disk.";
        return false;
    }
    if (response.status_code == 403) {
        fs::remove(temporary, ec);
        error = "The server does not allow joining players to download its engines.";
        return false;
    }
    if (response.status_code == 404) {
        fs::remove(temporary, ec);
        error = "The server does not have a matching engine to download.";
        return false;
    }
    if (response.status_code < 200 || response.status_code >= 300) {
        fs::remove(temporary, ec);
        error = "The download failed (HTTP " + std::to_string(response.status_code) + ").";
        return false;
    }

    fs::rename(temporary, destination, ec);
    if (ec) {
        fs::remove(temporary, ec);
        error = "Could not save the downloaded engine.";
        return false;
    }
    return true;
}

std::string SafeDownloadName(const std::string &text) {
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text) {
        out += std::isalnum(c) || c == '.' || c == '-' || c == '_' ? static_cast<char>(c) : '_';
    }
    if (out.empty())
        out = "client";
    return out;
}

std::string ChooseImportedEngineName(const Engine &detected) {
    if (const SupportedEngine *supported = FindSupportedEngine(detected))
        return supported->Hash;
    if (detected.Os == EngineOs::Android)
        return "android-" + (detected.Version.empty() ? "unknown" : detected.Version);
    std::string name = EngineSideAsString(detected.Side) + "-" +
        (detected.Version.empty() ? "unknown" : detected.Version);
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) {
        return std::isalnum(c) || c == '.' || c == '-' ? static_cast<char>(std::tolower(c)) : '_';
    });
    return name;
}

} // namespace

bool NoobWarrior::ExtractEngineArchive(const std::filesystem::path &archivePath, const std::filesystem::path &stagingDir,
                                       std::string &error, const std::function<bool(double)> &progress,
                                       const std::atomic<bool> *cancelFlag, uint64_t maxExtractedBytes) {
    namespace fs = std::filesystem;
    int zipError = 0;
    zip_t *archive = zip_open(PathToUtf8(archivePath).c_str(), ZIP_RDONLY, &zipError);
    if (archive == nullptr) {
        error = "The downloaded client is not a valid zip archive.";
        return false;
    }

    struct Entry {
        zip_uint64_t Index;
        fs::path Target;
        bool Directory;
    };
    std::vector<Entry> entries;
    uint64_t totalBytes = 0;
    const zip_int64_t count = zip_get_num_entries(archive, 0);
    for (zip_int64_t i = 0; i < count; ++i) {
        zip_stat_t st;
        if (zip_stat_index(archive, static_cast<zip_uint64_t>(i), 0, &st) != 0 || st.name == nullptr)
            continue;
        std::string name = st.name;
        if (name.find('\0') != std::string::npos) {
            zip_close(archive);
            error = "The downloaded client archive contains an unsafe file path.";
            return false;
        }
        std::replace(name.begin(), name.end(), '\\', '/');
        if (name.empty() || name[0] == '/' || (name.size() > 1 && name[1] == ':')) {
            zip_close(archive);
            error = "The downloaded client archive contains an unsafe file path.";
            return false;
        }
        const bool directory = name.back() == '/';
        const fs::path relative(std::u8string_view(reinterpret_cast<const char8_t *>(name.data()), name.size()));
        if (relative.is_absolute() || relative.has_root_path()) {
            zip_close(archive);
            error = "The downloaded client archive contains an unsafe file path.";
            return false;
        }
        bool unsafe = false;
        for (const auto &part : relative) {
            if (part == "..") {
                unsafe = true;
                break;
            }
        }
        if (unsafe) {
            zip_close(archive);
            error = "The downloaded client archive contains an unsafe file path.";
            return false;
        }
        entries.push_back({static_cast<zip_uint64_t>(i), stagingDir / relative, directory});
        if (!directory && (st.valid & ZIP_STAT_SIZE)) {
            if (st.size > maxExtractedBytes || totalBytes > maxExtractedBytes - st.size) {
                zip_close(archive);
                error = "The downloaded client archive is too large.";
                return false;
            }
            totalBytes += st.size;
        }
    }

    std::error_code ec;
    fs::remove_all(stagingDir, ec);
    fs::create_directories(stagingDir, ec);
    if (ec) {
        zip_close(archive);
        error = "Could not create the folder for the downloaded client.";
        return false;
    }

    uint64_t doneBytes = 0;
    auto lastReport = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    double lastProgress = -2.0;
    std::vector<char> buffer(1 << 16);
    for (const Entry &entry : entries) {
        if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_relaxed)) {
            zip_close(archive);
            fs::remove_all(stagingDir, ec);
            error = "The install was cancelled.";
            return false;
        }
        const fs::path target = LongPathForWrite(entry.Target);
        if (entry.Directory) {
            fs::create_directories(target, ec);
            if (ec) {
                zip_close(archive);
                fs::remove_all(stagingDir, ec);
                error = "Could not extract the downloaded client.";
                return false;
            }
            continue;
        }
        fs::create_directories(target.parent_path(), ec);
        if (ec) {
            zip_close(archive);
            fs::remove_all(stagingDir, ec);
            error = "Could not extract the downloaded client.";
            return false;
        }
        zip_file_t *input = zip_fopen_index(archive, entry.Index, 0);
        std::ofstream output(target, std::ios::binary | std::ios::trunc);
        if (input == nullptr || !output.is_open()) {
            if (input != nullptr)
                zip_fclose(input);
            zip_close(archive);
            fs::remove_all(stagingDir, ec);
            error = "Could not extract the downloaded client.";
            return false;
        }
        zip_int64_t read = 0;
        while ((read = zip_fread(input, buffer.data(), buffer.size())) > 0) {
            if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_relaxed)) {
                zip_fclose(input);
                output.close();
                zip_close(archive);
                fs::remove_all(stagingDir, ec);
                error = "The install was cancelled.";
                return false;
            }
            const uint64_t chunk = static_cast<uint64_t>(read);
            if (chunk > maxExtractedBytes || doneBytes > maxExtractedBytes - chunk) {
                zip_fclose(input);
                output.close();
                zip_close(archive);
                fs::remove_all(stagingDir, ec);
                error = "The downloaded client archive is too large.";
                return false;
            }
            output.write(buffer.data(), read);
            doneBytes += chunk;
            if (progress && totalBytes > 0) {
                const double fraction = std::clamp(static_cast<double>(doneBytes) / static_cast<double>(totalBytes), 0.0, 1.0);
                const auto now = std::chrono::steady_clock::now();
                if (now - lastReport >= std::chrono::milliseconds(50) ||
                    std::abs(fraction - lastProgress) >= 0.01) {
                    lastReport = now;
                    lastProgress = fraction;
                    if (!progress(fraction)) {
                        zip_fclose(input);
                        output.close();
                        zip_close(archive);
                        fs::remove_all(stagingDir, ec);
                        error = "The install was cancelled.";
                        return false;
                    }
                }
            }
        }
        zip_fclose(input);
        output.close();
        if (read < 0 || !output) {
            zip_close(archive);
            fs::remove_all(stagingDir, ec);
            error = "Could not extract the downloaded client.";
            return false;
        }
    }
    zip_close(archive);
    return true;
}

void Core::CancelEngineDownloads() {
    mEngineDownloadCancel.store(true);
    std::vector<EngineDownloadWorker> workers;
    {
        std::lock_guard lock(mEngineDownloadThreadsMutex);
        workers = std::move(mEngineDownloadThreads);
        mEngineDownloadThreads.clear();
    }
    for (EngineDownloadWorker &worker : workers) {
        if (worker.Thread.joinable())
            worker.Thread.join();
    }
}

void Core::DownloadAndInstallEngine(const Engine &engine, std::function<void(const EngineDownloadResult &)> callback,
                                    std::function<bool(EngineInstallState, double)> progress,
                                    bool allowUnverified) {
    const std::string url = engine.RemoteUrl.IsBlank() ? std::string() : std::string(engine.RemoteUrl);
    if (url.empty()) {
        EngineDownloadResult res {};
        res.Error = "No download source is available for this client.";
        Out("Download", "Failed to find a client to download: {}", res.Error);
        if (callback)
            callback(res);
        return;
    }

    auto done = std::make_shared<std::atomic<bool>>(false);
    std::thread worker([this, engine, url, done, allowUnverified, callback = std::move(callback), progress = std::move(progress)]() mutable {
        struct DoneGuard {
            std::shared_ptr<std::atomic<bool>> Flag;
            ~DoneGuard() { Flag->store(true, std::memory_order_release); }
        } doneGuard { done };

        bool cancelled = false;
        auto notify = [&](EngineInstallState state, double fraction) -> bool {
            if (mEngineDownloadCancel.load(std::memory_order_relaxed)) {
                cancelled = true;
                return false;
            }
            if (progress && !progress(state, fraction)) {
                cancelled = true;
                return false;
            }
            return true;
        };
        auto finish = [&](const EngineDownloadResult &res) {
            if (callback)
                callback(res);
        };
        auto finishCancelled = [&]() {
            EngineDownloadResult res {};
            res.Cancelled = true;
            res.Error = "The download was cancelled.";
            finish(res);
        };

        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path downloadsDir = GetUserDataDir() / NW_PATH_CACHE_DOWNLOADS_ENGINES;
        fs::create_directories(downloadsDir, ec);
        if (ec) {
            EngineDownloadResult res {};
            res.Error = "Could not create the downloads folder: " + ec.message();
            Out("Download", "{}", res.Error);
            finish(res);
            return;
        }

        const std::string key = SafeDownloadName(!engine.Hash.empty() ? engine.Hash : engine.Version);
        const std::string suffix = AuthUtil::RandomHex(4);
        const fs::path archivePath = downloadsDir / (key + "-" + suffix + ".zip");
        fs::remove(archivePath, ec);

        Out("Download", "Downloading client {} ({}) from {}", engine.Version, EngineOsAsQueryValue(engine.Os), url);
        if (!notify(EngineInstallState::DownloadingFiles, 0.0)) {
            finishCancelled();
            return;
        }
        std::string error;
        bool downloadCancelled = false;
        if (!DownloadEngineArchive(url, archivePath, error, downloadCancelled,
                                   [&](double fraction) { return notify(EngineInstallState::DownloadingFiles, fraction); },
                                   &mEngineDownloadCancel)) {
            if (downloadCancelled || cancelled) {
                Out("Download", "Cancelled download of client {}", engine.Version);
                finishCancelled();
            } else {
                Out("Download", "Failed to download client {}: {}", engine.Version, error);
                EngineDownloadResult res {};
                res.Error = error;
                finish(res);
            }
            return;
        }

        if (!notify(EngineInstallState::ExtractingFiles, 0.0)) {
            fs::remove(archivePath, ec);
            finishCancelled();
            return;
        }
        const fs::path stagingDir = GetUserDataDir() / ".engine-import" / ("download-" + key + "-" + suffix);
        if (!ExtractEngineArchive(archivePath, stagingDir, error,
                                  [&](double fraction) { return notify(EngineInstallState::ExtractingFiles, fraction); },
                                  &mEngineDownloadCancel)) {
            fs::remove(archivePath, ec);
            fs::remove_all(stagingDir, ec);
            if (cancelled || mEngineDownloadCancel.load(std::memory_order_relaxed)) {
                Out("Download", "Cancelled extraction of client {}", engine.Version);
                finishCancelled();
            } else {
                Out("Download", "Failed to extract client {}: {}", engine.Version, error);
                EngineDownloadResult res {};
                res.Error = error;
                finish(res);
            }
            return;
        }
        fs::remove(archivePath, ec);

        std::optional<Engine> detected = InspectEngineDirectory(stagingDir);
        if (!detected) {
            fs::remove_all(stagingDir, ec);
            EngineDownloadResult res {};
            res.Error = "The downloaded file did not contain a Roblox client.";
            finish(res);
            return;
        }
        const bool wrongSide = engine.Side != detected->Side;
        const bool wrongOs = engine.Os != detected->Os;
        const int wantedEra = engine.Version.empty() ? -1 : ParseEraVersion(engine.Version);
        const int gotEra = ParseEraVersion(detected->Version);
        const bool wrongVersion = wantedEra >= 0 && !AreClientAndServerErasCompatible(gotEra, wantedEra);
        bool wrongAndroid = false;
        if (detected->Os == EngineOs::Android) {
            if (!IsAndroidRuntimeSupportedOnHost() ||
                detected->Architecture != GetAndroidRuntimeArchitecture() ||
                !IsModernClientEra(gotEra)) {
                wrongAndroid = true;
            }
        }
        if (wrongSide || wrongOs || wrongVersion || wrongAndroid) {
            fs::remove_all(stagingDir, ec);
            EngineDownloadResult res {};
            res.Error = "The server sent a client that cannot join its game server on this system.";
            finish(res);
            return;
        }

        std::string verifyError;
        std::string actualDigest;
        if (!VerifyDownloadedEngine(stagingDir, *detected, allowUnverified, verifyError, &actualDigest)) {
            fs::remove_all(stagingDir, ec);
            if (const char *trustedDigest = FindSupportedEngineCodeDigest(*detected)) {
                Out("Download", "Executable code digest mismatch for engine {} ({}): expected {}, got {}",
                    detected->Version, EngineSideAsString(detected->Side),
                    trustedDigest, actualDigest.empty() ? verifyError : actualDigest);
            } else {
                Out("Download", "Refusing unverified engine {} ({}, {}, {}) without explicit approval",
                    detected->Version, EngineSideAsString(detected->Side),
                    EngineOsAsQueryValue(detected->Os), EngineArchitectureAsQueryValue(detected->Architecture));
            }
            EngineDownloadResult res {};
            res.Error = verifyError;
            finish(res);
            return;
        }

        if (FindSupportedEngineCodeDigest(*detected) != nullptr) {
            // Drop any host-supplied fast-flag overrides (e.g. ClientSettings/ClientAppSettings.json)
            // so a host cannot inject FFlags into a verified client build while still allowing hosts
            // with local FFlag tweaks to share their installation.
            const fs::path stagingRoot = LongPathForWrite(stagingDir);
            std::error_code walkEc;
            std::vector<fs::path> flagOverrides;
            for (fs::recursive_directory_iterator it(stagingRoot, walkEc), end; !walkEc && it != end; it.increment(walkEc)) {
                std::error_code itemEc;
                if (it->is_regular_file(itemEc) && !itemEc &&
                    AsciiLower(PathToUtf8(it->path().filename())) == "clientappsettings.json") {
                    flagOverrides.push_back(it->path());
                }
            }
            for (const fs::path &overrideFile : flagOverrides) {
                std::error_code removeEc;
                fs::remove(overrideFile, removeEc);
            }
        }

        // Move the staged folder directly into engines/ (no second full copy).
        Engine installedEngine {};
        {
            std::lock_guard installLock(mEngineInstallMutex);
            for (const auto &existing : GetInstalledEngines()) {
                if (existing.Side == detected->Side && existing.Os == detected->Os &&
                    existing.Version == detected->Version && existing.Architecture == detected->Architecture) {
                    fs::remove_all(stagingDir, ec);
                    Out("Download", "Client {} is already installed as \"{}\"", existing.Version, existing.Hash);
                    notify(EngineInstallState::Success, 1.0);
                    EngineDownloadResult res {};
                    res.Ok = true;
                    res.Installed = existing;
                    finish(res);
                    return;
                }
            }

            const fs::path enginesDir = GetUserDataDir() / NW_PATH_ENGINES;
            fs::create_directories(enginesDir, ec);
            if (ec) {
                fs::remove_all(stagingDir, ec);
                EngineDownloadResult res {};
                res.Error = "Could not create the engines folder: " + ec.message();
                finish(res);
                return;
            }

            const std::string baseName = ChooseImportedEngineName(*detected);
            std::string uniqueName = baseName;
            for (int i = 2; fs::exists(enginesDir / uniqueName, ec); ++i)
                uniqueName = baseName + "-" + std::to_string(i);

            const fs::path destination = enginesDir / uniqueName;
            fs::rename(stagingDir, destination, ec);
            if (ec) {
                fs::remove_all(stagingDir, ec);
                EngineDownloadResult res {};
                res.Error = "Could not move the downloaded client into \"" + destination.string() + "\": " + ec.message();
                Out("Download", "Failed to install client {}: {}", engine.Version, res.Error);
                finish(res);
                return;
            }
            std::error_code cleanupEc;
            fs::remove(stagingDir.parent_path(), cleanupEc);
            fs::remove(GetUserDataDir() / NW_PATH_CACHE / "engine-downloads" / (uniqueName + ".zip"), cleanupEc);

            installedEngine = *detected;
            installedEngine.Hash = uniqueName;
            installedEngine.FilePath = destination / detected->FilePath.filename();
        }

        Out("Download", "Installed client {} as \"{}\"", installedEngine.Version, installedEngine.Hash);
        notify(EngineInstallState::Success, 1.0);
        EngineDownloadResult res {};
        res.Ok = true;
        res.Installed = installedEngine;
        finish(res);
    });
    {
        std::lock_guard lock(mEngineDownloadThreadsMutex);
        for (auto it = mEngineDownloadThreads.begin(); it != mEngineDownloadThreads.end();) {
            if (it->Done->load(std::memory_order_acquire)) {
                if (it->Thread.joinable())
                    it->Thread.join();
                it = mEngineDownloadThreads.erase(it);
            } else {
                ++it;
            }
        }
        mEngineDownloadThreads.push_back({std::move(worker), std::move(done)});
    }
}

#if defined(_WIN32)
static std::string LastErrorStr(DWORD err = GetLastError()) {
    char buf[512] = {0};
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, err, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                   buf, (DWORD)sizeof(buf), nullptr);
    return std::string(buf);
}
#endif

static bool MergeEmulatorCertIntoEngineCaBundle(const std::filesystem::path &emuCertPath,
                                                 const std::filesystem::path &engineDir) {
    static constexpr const char *kMarker = "# noobWarrior emulator CA";
    const std::filesystem::path caBundle = engineDir / "ssl" / "cacert.pem";
    const std::filesystem::path backup = engineDir / "ssl" / "cacert.pem.noobwarrior.bak";

    auto readFile = [](const std::filesystem::path &path, std::string &contents) {
        std::ifstream input(path, std::ios::binary);
        if (!input.is_open())
            return false;
        contents.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
        return !input.bad();
    };

    std::string emulatorCert;
    if (!readFile(emuCertPath, emulatorCert) || emulatorCert.empty()) {
        Out("LaunchEngine", "Could not read emulator CA certificate {}", emuCertPath.string());
        return false;
    }

    std::error_code filesystemError;
    if (!std::filesystem::is_regular_file(caBundle, filesystemError) || filesystemError) {
        Out("LaunchEngine", "Could not find engine CA bundle {}", caBundle.string());
        return false;
    }

    if (!std::filesystem::exists(backup, filesystemError)) {
        filesystemError.clear();
        if (!std::filesystem::copy_file(caBundle, backup, std::filesystem::copy_options::none,
                                        filesystemError)) {
            // Another simultaneous launch may have created the backup between exists and copy_file.
            std::error_code backupError;
            if (!std::filesystem::is_regular_file(backup, backupError) || backupError) {
                Out("LaunchEngine", "Could not back up engine CA bundle {} to {}: {}",
                    caBundle.string(), backup.string(), filesystemError.message());
                return false;
            }
        } else {
            Out("LaunchEngine", "Backed up engine CA bundle to {}", backup.string());
        }
    } else if (filesystemError || !std::filesystem::is_regular_file(backup, filesystemError) || filesystemError) {
        Out("LaunchEngine", "Engine CA backup is not a readable file: {}", backup.string());
        return false;
    }

    // Always rebuild from the durable backup. If that backup came from an older direct-merge run,
    // remove its tagged block in memory so the current certificate remains idempotent.
    std::string baseBundle;
    if (!readFile(backup, baseBundle)) {
        Out("LaunchEngine", "Could not read engine CA backup {}", backup.string());
        return false;
    }
    if (const size_t markerPosition = baseBundle.find(kMarker); markerPosition != std::string::npos)
        baseBundle.erase(markerPosition);

    std::string merged = baseBundle;
    if (!merged.empty() && merged.back() != '\n')
        merged.push_back('\n');
    merged += kMarker;
    merged.push_back('\n');
    merged += emulatorCert;
    if (!merged.empty() && merged.back() != '\n')
        merged.push_back('\n');

    std::string installedBundle;
    if (readFile(caBundle, installedBundle) && installedBundle == merged) {
        Out("LaunchEngine", "Engine CA bundle already includes the current emulator CA; backup is {}",
            backup.string());
        return true;
    }

    std::ofstream output(caBundle, std::ios::binary | std::ios::trunc);
    if (!output.is_open()) {
        Out("LaunchEngine", "Could not open {} to merge emulator CA", caBundle.string());
        return false;
    }
    output.write(merged.data(), static_cast<std::streamsize>(merged.size()));
    output.close();
    if (!output) {
        Out("LaunchEngine", "Could not finish writing merged engine CA bundle {}; restore from {}",
            caBundle.string(), backup.string());
        return false;
    }

    Out("LaunchEngine", "Merged emulator CA into {}; original backup is {}",
        caBundle.string(), backup.string());
    return true;
}

EngineLaunchResponse Core::LaunchProcessThroughInjector(EngineArchitecture arch, const std::filesystem::path &filePath, EngineStartParameters params) {
    const std::filesystem::path &injectorPath = GetInstallDataDir() / (arch == EngineArchitecture::x86_64 ? "noobhook_x86-64_injector.exe" : "noobhook_x86_injector.exe");
    if (!std::filesystem::exists(injectorPath)) {
        Out("Inject", "Failed to create injector process: Injector process doesn't exist!");
        return EngineLaunchResponse::FailedToCreateProcess;
    }

    std::vector<std::string> args;
    args.push_back(injectorPath.string());
    args.push_back("--file");
#if defined(_WIN32)
    args.push_back("\"" + filePath.string() + "\"");
#else
    args.push_back(GetWinePath(filePath));
#endif
    if (!params.Ip.empty()) {
        args.push_back("--ip");
        args.push_back(params.Ip);
    }
    if (params.Port.has_value()) {
        args.push_back("--port");
        args.push_back(std::to_string(params.Port.value()));
    }
    if (params.PlaceId.has_value()) {
        args.push_back("--placeid");
        args.push_back(std::to_string(params.PlaceId.value()));
    }

    // Auth-mode launch ticket the client replays to PlaceLauncher (see LaunchEngine). Substituted for
    // the injector's default -t "1".
    if (params.LaunchTicket.has_value() && !params.LaunchTicket->empty()) {
        args.push_back("--authticket");
        args.push_back("\"" + *params.LaunchTicket + "\"");
    }

    EngineSide launchSide = params.LaunchSide.value_or(params.Engine.Side);
    const char* sideStr = launchSide == EngineSide::Client ? "client"
                        : launchSide == EngineSide::Server ? "server"
                        : "studio";
    args.push_back("--side");
    args.push_back(sideStr);

    uint16_t emuHttpPort  = static_cast<uint16_t>(mRegistry->GetKeyValue<int>("emu.http_port").value_or(8080));
    uint16_t emuHttpsPort = static_cast<uint16_t>(mRegistry->GetKeyValue<int>("emu.https_port").value_or(53640));
    args.push_back("--emuhttp");
    args.push_back(std::to_string(emuHttpPort));
    args.push_back("--emuhttps");
    args.push_back(std::to_string(emuHttpsPort));

    // Select arguments from the executable that will actually be launched. params.Engine may be a
    // requested version which PickBestMatch resolved to a different installed build.
    const std::string detectedVersion = Pe::ReadProductVersion(filePath);
    const int era = ParseEraVersion(detectedVersion.empty() ? params.Engine.Version : detectedVersion);
    if (filePath.filename() == "RobloxPlayerBeta.exe" && GetServerEmulator() != nullptr)
        GetServerEmulator()->SetCurrentLaunchEra(era);

    // 0.574+'s Player and Studio HTTP stacks explicitly open ssl/cacert.pem beside the executable.
    // Preserve the original bundle once, then install an idempotent merge in that existing location.
    std::filesystem::path emuCert = GetUserDataDir() / NW_PATH_SSL / "cert.pem";
    const bool usesMergedEngineCa = era >= 574 &&
        (filePath.filename() == "RobloxPlayerBeta.exe" ||
         filePath.filename() == "RobloxStudioBeta.exe");
    if (usesMergedEngineCa && !MergeEmulatorCertIntoEngineCaBundle(emuCert, filePath.parent_path()))
        return EngineLaunchResponse::Failed;

    // Keep the established --play path for 0.574 and the legacy argument set for 0.463 and older.
    args.push_back("--scheme");
    args.push_back(era >= 0 && era <= 463 ? "old" : "new");

    if (params.Headless.value_or(false))
        args.push_back("--headless");
    if (params.FlagsFile.has_value()) {
        args.push_back("--flagsfile");
#if defined(_WIN32)
        args.push_back("\"" + params.FlagsFile->string() + "\"");
#else
        args.push_back(GetWinePath(*params.FlagsFile));
#endif
    }

    std::string argsStr;
    for (int i = 0; i < args.size(); i++) {
        argsStr += args[i];
        if (i < args.size() - 1) {
            argsStr += " ";
        }
    }
    // 2016-era engines check downloaded scripts against a key the hook swaps for this one.
    const std::string scriptKey = era >= 0 && era < 463 ? ScriptSigning::PublicKeyBlob(GetUserDataDir() / NW_PATH_SSL) : std::string();

    // Keep hook, LocalRcc, and injector logs out of the engine folder (and install dir) so
    // multiple launches don't clobber each other and shared engine zips don't leak local logs.
    const std::filesystem::path hookLogDir = GetUserDataDir() / NW_PATH_LOGS_HOOK;
    {
        std::error_code logDirEc;
        std::filesystem::create_directories(hookLogDir, logDirEc);
    }
    const std::string logStamp = Date::GetCurrentTimeAsString(false) + "-" + sideStr + "-" + AuthUtil::RandomHex(2);
    const std::filesystem::path hookLogPath = hookLogDir / ("noobhook-" + logStamp + ".log");
    const std::filesystem::path localRccLogPath = hookLogDir / ("localrcc-" + logStamp + ".log");
    const std::filesystem::path injectorLogPath = hookLogDir / "noobhook_injector.log";

    Out("Inject", "Launching process \"{}\"", argsStr);
#if defined(_WIN32)
    PROCESS_INFORMATION pi {};
    STARTUPINFOA si = {};
    si.cb = sizeof(si);
    BOOL created = FALSE;
    DWORD err = 0;
    {
        static std::mutex sLaunchEnvMutex;
        std::lock_guard lock(sLaunchEnvMutex);
        const std::wstring hookLogWide = std::filesystem::absolute(hookLogPath).wstring();
        const std::wstring localRccLogWide = std::filesystem::absolute(localRccLogPath).wstring();
        const std::wstring injectorLogWide = std::filesystem::absolute(injectorLogPath).wstring();
        SetEnvironmentVariableA("NOOBHOOK_SCRIPT_KEY", scriptKey.empty() ? nullptr : scriptKey.c_str());
        SetEnvironmentVariableW(L"NOOBHOOK_LOG_PATH", hookLogWide.c_str());
        SetEnvironmentVariableW(L"NOOBHOOK_LOCALRCC_LOG_PATH", localRccLogWide.c_str());
        SetEnvironmentVariableW(L"NOOBHOOK_INJECTOR_LOG_PATH", injectorLogWide.c_str());
        created = CreateProcessA(nullptr, const_cast<char*>(argsStr.c_str()), nullptr, nullptr, FALSE, 0,
                                 nullptr, nullptr, &si, &pi);
        if (!created)
            err = GetLastError();
        SetEnvironmentVariableA("NOOBHOOK_SCRIPT_KEY", nullptr);
        SetEnvironmentVariableW(L"NOOBHOOK_LOG_PATH", nullptr);
        SetEnvironmentVariableW(L"NOOBHOOK_LOCALRCC_LOG_PATH", nullptr);
        SetEnvironmentVariableW(L"NOOBHOOK_INJECTOR_LOG_PATH", nullptr);
    }
    if (!created) {
        Out("Inject", "Failed to create injector process: {} ({})", err, LastErrorStr(err));
        return EngineLaunchResponse::FailedToCreateProcess;
    }

    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    return EngineLaunchResponse::Success;
#elif (defined(__unix__) || defined(__APPLE__)) && !defined(__ANDROID__)
    pid_t pid = 0;
    std::filesystem::path wine_root   = GetUserDataDir() / NW_PATH_WINE_ROOT;
    std::filesystem::path bundled_wine = wine_root / "bin" / "wine";

    std::string wine_exe_str;
    bool wine_is_absolute;
    if (std::optional<std::string> custom = CustomWineExe(mRegistry)) {
        wine_exe_str = *custom;
        wine_is_absolute = std::filesystem::path(wine_exe_str).is_absolute();
    } else if (std::filesystem::exists(bundled_wine)) {
        wine_exe_str = bundled_wine.string();
        wine_is_absolute = true;
    } else {
        wine_exe_str = "wine";
        wine_is_absolute = false;
    }
    if (wine_exe_str.empty()) {
        return EngineLaunchResponse::WineMissing;
    }
    
    std::string winePrefix = ResolveWinePrefix(GetUserDataDir(), mRegistry).generic_string();
    std::string wineprefix_env = "WINEPREFIX=" + winePrefix;

    std::vector<char*> argv_ptrs;
    argv_ptrs.push_back(wine_exe_str.data());
    for (auto& arg : args)
        argv_ptrs.push_back(arg.data());
    argv_ptrs.push_back(nullptr);

    // Studio 0.574 ships Qt 5.15.3 whose GDI font engine (QWindowsFontEngine) dereferences
    // uninitialized memory if GetOutlineTextMetricsW returns 0 under Wine. Its qwindows.dll
    // ships QWindowsFontDatabaseFT compiled in, so force FreeType to bypass the GDI path.
    const bool useQtFreeType = era == 574 && filePath.filename() == "RobloxStudioBeta.exe";

    std::vector<std::string> env_strings;
    for (char** ep = environ; ep && *ep; ep++) {
        if (strncmp(*ep, "WINEPREFIX=", 11) == 0)
            continue;
        if (strncmp(*ep, "NOOBHOOK_SCRIPT_KEY=", 20) == 0 ||
            strncmp(*ep, "NOOBHOOK_LOG_PATH=", 18) == 0 ||
            strncmp(*ep, "NOOBHOOK_LOCALRCC_LOG_PATH=", 27) == 0 ||
            strncmp(*ep, "NOOBHOOK_INJECTOR_LOG_PATH=", 27) == 0)
            continue;
        if (useQtFreeType && strncmp(*ep, "QT_QPA_PLATFORM=", 16) == 0)
            continue;
        env_strings.push_back(*ep);
    }
    env_strings.push_back(wineprefix_env);
    env_strings.push_back("NOOBHOOK_LOG_PATH=" + GetWinePath(hookLogPath));
    env_strings.push_back("NOOBHOOK_LOCALRCC_LOG_PATH=" + GetWinePath(localRccLogPath));
    env_strings.push_back("NOOBHOOK_INJECTOR_LOG_PATH=" + GetWinePath(injectorLogPath));
    if (!scriptKey.empty())
        env_strings.push_back("NOOBHOOK_SCRIPT_KEY=" + scriptKey);
    if (useQtFreeType)
        env_strings.push_back("QT_QPA_PLATFORM=windows:fontengine=freetype");
    std::vector<char*> env_ptrs;
    for (auto& s : env_strings)
        env_ptrs.push_back(s.data());
    env_ptrs.push_back(nullptr);

    Out("Inject", "Launching via Wine ({}): {}", wine_exe_str, argsStr);
    int status;
    if (wine_is_absolute)
        status = posix_spawn(&pid, wine_exe_str.c_str(), nullptr, nullptr, argv_ptrs.data(), env_ptrs.data());
    else
        status = posix_spawnp(&pid, wine_exe_str.c_str(), nullptr, nullptr, argv_ptrs.data(), env_ptrs.data());

    if (status != 0) {
        Out("Inject", "posix_spawn failed: {}", strerror(status));
        return EngineLaunchResponse::FailedToCreateProcess;
    }
    Out("Inject", "Launched Wine process with PID {}", pid);
    return EngineLaunchResponse::Success;
#else
    // Android and other platforms: PE engines aren't launchable here.
    return EngineLaunchResponse::FailedToCreateProcess;
#endif
}

bool Core::WriteGameServerConfig(const std::filesystem::path &engineDir, const EngineStartParameters &params,
                                 const std::string &placeFetchUrl) {
    int64_t placeId = params.PlaceId.value_or(0);
    int64_t universeId = mEmuDbManager.GetUniverseIdForPlace(placeId).value_or(placeId);
    uint16_t port = params.Port.value_or(53640);

    nlohmann::json settings = {
        {"Type", "Avatar"},
        {"PlaceId", placeId},
        {"CreatorId", 1},
        {"CreatorType", "User"},
        {"GameId", "1"},
        {"MachineAddress", "http://127.0.0.1"},
        {"GsmInterval", 5},
        {"MaxPlayers", 50},
        {"MaxGameInstances", 51},
        {"ApiKey", ""},
        {"PreferredPlayerCapacity", 50},
        {"DataCenterId", "0"},
        {"PlaceVisitAccessKey", ""},
        {"UniverseId", universeId},
        {"PlaceFetchUrl", placeFetchUrl.empty()
            ? "http://www.roblox.com/asset/?id=" + std::to_string(placeId) : placeFetchUrl},
        {"MatchmakingContextId", 1},
        {"PlaceVersion", 1},
        {"BaseUrl", "http://www.roblox.com"},
        {"JobId", "Test"},
        {"script", "print('Initializing NetworkServer.')"},
        {"PreferredPort", port},
    };

    nlohmann::json gameServer = {
        {"Mode", "GameServer"},
        {"GameId", placeId},
        {"Arguments", nlohmann::json::object()},
        {"Settings", settings},
    };

    std::ofstream stream(engineDir / "gameserver.json");
    if (!stream.is_open()) {
        Out("LaunchEngine", "Failed to open gameserver.json for writing in {}", engineDir.string());
        return false;
    }
    stream << gameServer << std::endl;
    return true;
}

bool Core::WriteServerRbxl(int64_t placeId, int version,
                           const StudioServerBootstrap& serverBootstrap,
                           const EngineLaunchProgressCallback& progressCallback,
                           std::string_view studioFingerprint,
                           std::optional<std::filesystem::path> outputPath) {
    std::filesystem::path serverRbxlPath;
    if (outputPath.has_value()) {
        serverRbxlPath = *outputPath;
    } else {
#if defined(_WIN32)
    WCHAR *path = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, NULL, &path)) || path == nullptr) {
        Out("LaunchEngine", "Could not resolve LocalAppData directory for server.rbxl");
        return false;
    }
    std::filesystem::path baseDir(path);
    CoTaskMemFree(path);
#elif (defined(__unix__) || defined(__APPLE__)) && !defined(__ANDROID__)
    const std::string wineUser = ResolveWineUsername();
    if (wineUser.empty()) {
        Out("LaunchEngine", "Could not resolve current username for Wine prefix LocalAppData");
        return false;
    }
    std::filesystem::path baseDir = ResolveWinePrefix(GetUserDataDir(), mRegistry) / "drive_c" / "users" / wineUser / "AppData" / "Local";
#else
    // placeholder so that it doesnt fail to compile
    std::filesystem::path baseDir(std::filesystem::current_path());
    return false;
#endif
    serverRbxlPath = baseDir / "Roblox" / "server.rbxl";
    }
    ReportEngineLaunchProgress(progressCallback,
                               EngineLaunchStage::LoadingStudioServerPlace, 0.15);
    EmuDb* db = mEmuDbManager.GetFirstDbWhereItemExists(ItemType::Asset, placeId);
    if (db == nullptr) {
        Out("Core", "Could not find a database containing place ID {}", placeId);
        return false;
    }

    if (mRegistry != nullptr && mRegistry->GetKeyValue<bool>("disable_rbxl_mutation") == true) {
        std::vector<unsigned char> data;
        SqlDb::Response res = db->RetrieveAssetData(placeId, version, &data);
        if (res != SqlDb::Response::Success || data.empty()) {
            Out("Core", "Failed to read data from place ID {}", placeId);
            return false;
        }

        std::error_code dirEc;
        std::filesystem::create_directories(serverRbxlPath.parent_path(), dirEc);
        if (dirEc) {
            Out("Core", "Failed to create directory \"{}\" for server.rbxl: {}",
                serverRbxlPath.parent_path().string(), dirEc.message());
            return false;
        }

        std::ofstream stream(serverRbxlPath, std::ios::binary);
        if (!stream.is_open()) {
            Out("Core", "Failed to open std::ofstream object for \"{}\"", serverRbxlPath.string());
            return false;
        }
        stream.write(reinterpret_cast<const char*>(data.data()), data.size());
        stream.close();
        ReportEngineLaunchProgress(progressCallback, EngineLaunchStage::StartingEngine, 1.0, data.size());
        return true;
    }
    std::string sourceHash;
    const SqlDb::Response hashResponse =
        db->RetrieveAssetDataHash(placeId, version, &sourceHash);
    if (hashResponse != SqlDb::Response::Success || sourceHash.empty()) {
        Out("Core", "Failed to read data from place ID {}", placeId);
        return false;
    }

    const std::filesystem::path cacheDirectory =
        GetUserDataDir() / NW_PATH_CACHE / "studio-server-places" /
        ("v" + std::to_string(kStudioServerPlaceCacheSchema));
    uint64_t placeBytes = 0;
    std::string error;
    const StudioServerPlacePreparationResponse preparation = PrepareStudioServerPlace(
        sourceHash, serverBootstrap, studioFingerprint, cacheDirectory, serverRbxlPath,
        [&](std::vector<unsigned char> &data, std::string *loadError) {
            const SqlDb::Response response =
                db->RetrieveAssetData(placeId, version, &data);
            if (response != SqlDb::Response::Success || data.empty()) {
                if (loadError != nullptr)
                    *loadError = "could not retrieve place data from the database";
                return false;
            }

            if (!serverBootstrap.Empty()) {
                ReportEngineLaunchProgress(progressCallback,
                    EngineLaunchStage::MutatingStudioServerPlace, 0.30, data.size());
            }
            return true;
        }, &placeBytes, &error,
        [&](uint64_t bytes) {
            ReportEngineLaunchProgress(progressCallback,
                EngineLaunchStage::WritingStudioServerPlace, 0.90, bytes);
        });
    if (preparation == StudioServerPlacePreparationResponse::Failed) {
        Out("LaunchEngine", "Could not prepare Studio's launch-only server place: {}", error);
        return false;
    }

    if (preparation == StudioServerPlacePreparationResponse::CacheHit) {
        Out("LaunchEngine", "Using cached {}-byte launch-only server.rbxl", placeBytes);
    } else if (!serverBootstrap.Empty()) {
        size_t modelBytes = 0;
        for (const StudioServerModel &model : serverBootstrap.Models)
            modelBytes += model.Data.size();
        Out("LaunchEngine", "Mounted {} plugin plans, {} launch-scoped scripts, and "
            "{} embedded binary models ({} bytes) into launch-only server.rbxl",
            serverBootstrap.Plans.size(),
            serverBootstrap.Scripts.size(), serverBootstrap.Models.size(), modelBytes);
    }

    ReportEngineLaunchProgress(progressCallback, EngineLaunchStage::StartingEngine, 1.0,
                                placeBytes);
    return true;
}

std::filesystem::path Core::FindEngineExecutable(const std::filesystem::path &engineDir) {
    static const std::set<std::string> knownExes = {
        "RobloxPlayerBeta.exe",
        "RCCService.exe",
        "RobloxStudioBeta.exe",
        "libroblox.so",
    };
    for (const auto &entry : std::filesystem::directory_iterator(engineDir)) {
        if (knownExes.contains(entry.path().filename().string()))
            return entry.path();
    }
    return {};
}

// Notes about getting Roblox working
// FFlagDebugLocalRccServerConnection is required to be set in order to prevent Id 24 error
// Edit 8/23/26: Thats such an old note!!!!!!!!!!!!
EngineLaunchResponse Core::LaunchAndroidEngine(const std::filesystem::path &engineDir,
                                               const std::filesystem::path &library,
                                               const EngineStartParameters &params) {
#if defined(_WIN32)
    const std::filesystem::path runtime = GetInstallDataDir() / "noobwarrior-android.exe";
    if (!std::filesystem::exists(runtime)) {
        Out("LaunchEngine", "The Android runtime is missing (expected \"{}\")", runtime.string());
        return EngineLaunchResponse::NoValidExecutable;
    }

    std::vector<std::pair<std::string, std::string>> vars;
    vars.emplace_back("NW_EMU_HOST_SUFFIXES", "roblox.com,rbxcdn.com");
    vars.emplace_back("NW_EMU_HTTP_PORT", std::to_string(mRegistry->GetKeyValue<int>("emu.http_port").value_or(8080)));
    vars.emplace_back("NW_EMU_HTTPS_PORT", std::to_string(mRegistry->GetKeyValue<int>("emu.https_port").value_or(53640)));
    vars.emplace_back("NW_EXTRA_CA", (GetUserDataDir() / NW_PATH_SSL / "cert.pem").string());
    vars.emplace_back("NW_USERNAME", mRegistry->GetKeyValue<std::string>("user.name").value_or(""));
    if (mRegistry->GetKeyValue<bool>("android.gles").value_or(false))
        vars.emplace_back("NW_GLES", "1");
    if (params.PlaceId.has_value())
        vars.emplace_back("NW_PLACE_ID", std::to_string(*params.PlaceId));
    if (params.SessionToken.has_value() && !params.SessionToken->empty())
        vars.emplace_back("NW_SESSION_TOKEN", *params.SessionToken);

    std::string block;
    if (LPCH current = GetEnvironmentStringsA()) {
        for (LPCH entry = current; *entry; entry += strlen(entry) + 1) {
            std::string_view text(entry);
            bool overridden = false;
            for (const auto &[name, value] : vars)
                overridden |= text.size() > name.size() && text[name.size()] == '=' &&
                              _strnicmp(text.data(), name.c_str(), name.size()) == 0;
            if (!overridden)
                block.append(text).push_back('\0');
        }
        FreeEnvironmentStringsA(current);
    }
    for (const auto &[name, value] : vars)
        block.append(name).append("=").append(value).push_back('\0');
    block.push_back('\0');

    std::string commandLine = "\"" + runtime.string() + "\" \"" + library.string() + "\" \"" +
                              (engineDir / "root").string() + "\"";
    Out("LaunchEngine", "Launching Android client: {}", commandLine);
    PROCESS_INFORMATION pi {};
    STARTUPINFOA si {};
    si.cb = sizeof(si);
    const std::string workingDir = engineDir.string();
    if (!CreateProcessA(nullptr, commandLine.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS, block.data(), workingDir.c_str(),
                        &si, &pi)) {
        DWORD err = GetLastError();
        Out("LaunchEngine", "Failed to start the Android runtime: {} ({})", err, LastErrorStr(err));
        return EngineLaunchResponse::FailedToCreateProcess;
    }
    CloseHandle(pi.hThread);
    {
        std::lock_guard lock(mAndroidProcessesMutex);
        mAndroidProcesses.push_back({static_cast<int>(pi.dwProcessId), "Android " + params.Engine.Version, pi.hProcess, nullptr});
    }
    return EngineLaunchResponse::Success;
#elif (defined(__APPLE__) && defined(__aarch64__)) || (defined(__linux__) && defined(__x86_64__) && !defined(__ANDROID__))
    const std::filesystem::path runtime = GetInstallDataDir() / "noobwarrior-android";
    if (!std::filesystem::exists(runtime)) {
        Out("LaunchEngine", "The Android runtime is missing (expected \"{}\")", runtime.string());
        return EngineLaunchResponse::NoValidExecutable;
    }
    if (ReadElfArchitecture(library) != kAndroidHostArchitecture) {
        Out("LaunchEngine", "\"{}\" is not an {} library; import an APK with {} libraries to play on this system",
            library.string(), kAndroidAbi, kAndroidAbi);
        return EngineLaunchResponse::NoValidExecutable;
    }

    std::vector<std::pair<std::string, std::string>> vars;
    vars.emplace_back("NW_EMU_HOST_SUFFIXES", "roblox.com,rbxcdn.com");
    vars.emplace_back("NW_EMU_HTTP_PORT", std::to_string(mRegistry->GetKeyValue<int>("emu.http_port").value_or(8080)));
    vars.emplace_back("NW_EMU_HTTPS_PORT", std::to_string(mRegistry->GetKeyValue<int>("emu.https_port").value_or(53640)));
    vars.emplace_back("NW_EXTRA_CA", (GetUserDataDir() / NW_PATH_SSL / "cert.pem").string());
    vars.emplace_back("NW_USERNAME", mRegistry->GetKeyValue<std::string>("user.name").value_or(""));
    if (mRegistry->GetKeyValue<bool>("android.gles").value_or(false))
        vars.emplace_back("NW_GLES", "1");
    if (params.PlaceId.has_value())
        vars.emplace_back("NW_PLACE_ID", std::to_string(*params.PlaceId));
    if (params.SessionToken.has_value() && !params.SessionToken->empty())
        vars.emplace_back("NW_SESSION_TOKEN", *params.SessionToken);

    std::vector<std::string> envStrings;
    for (char **ep = environ; ep && *ep; ep++) {
        std::string_view text(*ep);
        bool overridden = false;
        for (const auto &[name, value] : vars)
            overridden |= text.size() > name.size() && text[name.size()] == '=' && text.starts_with(name);
        if (!overridden)
            envStrings.emplace_back(text);
    }
    for (const auto &[name, value] : vars)
        envStrings.push_back(name + "=" + value);
    std::vector<char *> envPtrs;
    for (auto &s : envStrings)
        envPtrs.push_back(s.data());
    envPtrs.push_back(nullptr);

    std::string runtimeStr = runtime.string(), libraryStr = library.string(), rootStr = (engineDir / "root").string();
    std::vector<char *> argvPtrs = {runtimeStr.data(), libraryStr.data(), rootStr.data(), nullptr};

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addchdir_np(&actions, engineDir.c_str());
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID);

    Out("LaunchEngine", "Launching Android client: \"{}\" \"{}\" \"{}\"", runtimeStr, libraryStr, rootStr);
    pid_t pid = 0;
    const int status = posix_spawn(&pid, runtimeStr.c_str(), &actions, &attr, argvPtrs.data(), envPtrs.data());
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attr);
    if (status != 0) {
        Out("LaunchEngine", "Failed to start the Android runtime: {}", strerror(status));
        return EngineLaunchResponse::FailedToCreateProcess;
    }
    auto exited = std::make_shared<std::atomic<bool>>(false);
    {
        std::lock_guard lock(mAndroidProcessesMutex);
        mAndroidProcesses.push_back({static_cast<int>(pid), "Android " + params.Engine.Version, nullptr, exited});
    }
    std::thread([pid, exited] {
        int code = 0;
        waitpid(pid, &code, 0);
        exited->store(true);
    }).detach();
    return EngineLaunchResponse::Success;
#else
    Out("LaunchEngine", "Android clients require Windows, x86-64 Linux or an Apple silicon Mac");
    return EngineLaunchResponse::FailedToCreateProcess;
#endif
}

void Core::EnterRemoteHost(const std::string &host, uint16_t port, const std::string &sessionToken,
                           std::optional<int64_t> placeId) {
    mServerEmulator->ClearProxyLayers(host == "127.0.0.1" && mServerEmulator->GetActiveTunnelUdpPort(port).has_value());
    mServerEmulator->PushProxyLayer(host, port, sessionToken);
    mServerEmulator->SetJoinedPlaceId(placeId);

    // Federate this client's avatar to the host so its game server builds our character with
    // our own look (the host otherwise only knows its own local appearance). Build the JSON
    // here on the owning thread (registry/Lua aren't thread-safe), then POST it in the
    // background so we don't block the launch on a network round-trip.
    int64_t userId = GetRegistry()->GetKeyValue<int64_t>("user.id").value_or(1000);
    nlohmann::json payload;
    payload["userId"] = userId;
    payload["avatarFetch"] = AvatarAppearance::BuildAvatarFetchJson(this);

    std::thread([core = this, host, port, body = payload.dump()]() {
        cpr::Response r = cpr::Post(
            cpr::Url{"https://" + host + ":" + std::to_string(port) + "/emu/v1/avatar-override"},
            cpr::Header{{"Content-Type", "application/json"}},
            cpr::Body{body},
            cpr::Timeout{std::chrono::seconds(10)},
            cpr::VerifySsl{false}); // remote emulators use self-signed certs
        if (r.error.code != cpr::ErrorCode::OK)
            core->Out("LaunchEngine", "Avatar federation to {}:{} failed: {}", host, port, r.error.message);
        else if (r.status_code >= 400)
            core->Out("LaunchEngine", "Avatar federation to {}:{} got HTTP {}", host, port, (long)r.status_code);
    }).detach();
}

EngineLaunchResponse Core::LaunchEngine(
    EngineStartParameters params,
    const EngineLaunchProgressCallback& progressCallback) {
    const EngineLaunchResponse response = LaunchEngineInner(params, progressCallback);
    // A window opened while the place was prepared would otherwise wait on a launch that never came.
    if (response != EngineLaunchResponse::Success && params.PlaceId.has_value() && mServerEmulator != nullptr)
        mServerEmulator->GetServerConsole()->EndPreparing(*params.PlaceId);
    return response;
}

EngineLaunchResponse Core::LaunchEngineInner(
    EngineStartParameters params,
    const EngineLaunchProgressCallback& progressCallback) {
    if (mServerEmulator != nullptr) {
        if (params.RemoteEmulatorHost.has_value() && params.RemoteEmulatorPort.has_value())
            EnterRemoteHost(*params.RemoteEmulatorHost, *params.RemoteEmulatorPort,
                            params.RemoteEmulatorSessionToken.value_or(""), params.PlaceId);
        else
            mServerEmulator->ClearProxyLayers();
    }

    if (!IsEngineInManifest(params.Engine))
        return EngineLaunchResponse::NotInstalled;

    const std::filesystem::path engineDir = GetEngineDirectory(params.Engine);

    std::filesystem::path exe = FindEngineExecutable(engineDir);
    if (exe.empty()) {
        return EngineLaunchResponse::NoValidExecutable;
    }

    if (exe.filename() == "libroblox.so") {
        // The app never redeems a launch ticket, so it signs in with the session its runtime is given:
        // your login on the primary server, when that's this emulator.
        const bool authEnabled = GetRegistry() != nullptr && GetRegistry()->GetKeyValue<bool>("emu.auth.enabled").value_or(false);
        if (authEnabled && !params.SessionToken.has_value()) {
            const std::string primary = GetRegistry()->GetKeyValue<std::string>("emu.primary_server").value_or("");
            const std::string host = primary.empty() ? std::string() : ServerEmulator::UrlHost(primary);
            uint16_t port = GetRegistry()->GetKeyValue<uint16_t>("emu.https_port").value_or(53640);
            const size_t schemeEnd = primary.find("://");
            const size_t colon = primary.rfind(':');
            if (colon != std::string::npos && schemeEnd != std::string::npos && colon > schemeEnd + 2) {
                try {
                    port = static_cast<uint16_t>(std::stoi(primary.substr(colon + 1)));
                } catch (...) {}
            }
            const std::string token = host.empty() ? std::string() : GetCachedRemoteHostToken(host, port);
            EmuDb *master = GetEmuDbManager() ? GetEmuDbManager()->GetMasterDatabase() : nullptr;
            if (!token.empty() && AuthUtil::ResolveSessionUser(master, token).has_value())
                params.SessionToken = token;
        }
        return LaunchAndroidEngine(engineDir, exe, params);
    }

    ResolveHeadless(params, exe);

    if (params.Engine.Side == EngineSide::Server) {
        // RCCService ignores gameserver.json's script, so a headless one gets the overlay plugin's
        // console bridge inside its place instead, served from /emu/v1/rcc-place.
        std::string placeFetchUrl;
        if (std::optional<ServerPlacePlan> plan = PlanServerPlace(params, engineDir, exe)) {
            if (WriteServerRbxl(plan->PlaceId, 0, plan->Bootstrap, progressCallback, plan->Fingerprint,
                                plan->OutputPath))
                placeFetchUrl = "http://www.roblox.com/emu/v1/rcc-place?placeId=" + std::to_string(plan->PlaceId);
            else
                Out("LaunchEngine", "Could not prepare the place for RCCService's server console; it will stay empty");
        }
        if (!WriteGameServerConfig(engineDir, params, placeFetchUrl))
            return EngineLaunchResponse::Failed;
    }

    if (params.Engine.Side == EngineSide::Studio && params.LaunchSide == EngineSide::Server && params.PlaceId.has_value()) {
        ReportEngineLaunchProgress(progressCallback,
                                   EngineLaunchStage::PreparingStudioServerPlace, 0.05);
        std::optional<ServerPlacePlan> plan = PlanServerPlace(params, engineDir, exe);
        if (!plan.has_value() ||
            !WriteServerRbxl(plan->PlaceId, 0, plan->Bootstrap, progressCallback, plan->Fingerprint))
            return EngineLaunchResponse::FailedToLoadPlace;
        std::string productVersion = Pe::ReadProductVersion(exe);
        if (productVersion.empty())
            productVersion = params.Engine.Version;

        // Flags only a hosting Studio needs go to that process alone. Served by the emulator they
        // would reach the editor too, and every server would share one RbxTransport port.
        const uint16_t port = params.Port.value_or(53640);
        nlohmann::json flags = nlohmann::json::object();
        if (ParseEraVersion(productVersion) >= 700) {
            // Studio 0.749's built-in WebTransport listener, for browser WASM clients. GameJoinHandler
            // sends them to the server's port + kRbxTransportPortOffset.
            flags["FFlagUseRbxTransportServer"] = "True";
            flags["DFFlagRbxTransportListenerWtEnabled"] = "True";
            flags["DFFlagDebugRbxTransportUseTestKey"] = "True";
            flags["DFFlagRbxTransportAllowTokenlessConnection"] = "True";
            const std::string wtPem = GetWebTransportCertPem();
            if (!wtPem.empty()) {
                flags["DFFlagRbxTransportRtcIoSelfSignedCertRotation2"] = "False";
                flags["DFFlagDebugRbxTransportUseCert"] = "True";
                flags["DFStringDebugRbxTransportCertOverride"] = wtPem;
            }
            flags["FIntRbxTransportServerPort"] = std::to_string(port + ServerEmulator::kRbxTransportPortOffset);
        }
        if (*params.Headless)
            flags["FFlagDebugGraphicsPreferNoGraphics"] = "True";

        if (!flags.empty()) {
            const std::filesystem::path flagsFile = GetUserDataDir() / NW_PATH_CACHE / "engine-flags" /
                ("studio-server-" + std::to_string(port) + ".json");
            std::error_code ec;
            std::filesystem::create_directories(flagsFile.parent_path(), ec);
            std::ofstream out(flagsFile, std::ios::binary | std::ios::trunc);
            out << flags.dump();
            out.close();
            if (out) {
                params.FlagsFile = flagsFile;
                // The hook merges the flags in when Studio opens this file, so it has to exist.
                const std::filesystem::path appSettings = engineDir / "ClientSettings" / "ClientAppSettings.json";
                if (!std::filesystem::exists(appSettings, ec)) {
                    std::filesystem::create_directories(appSettings.parent_path(), ec);
                    std::ofstream(appSettings) << "{}\n";
                }
            } else {
                Out("LaunchEngine", "Could not write this server's fast flags to {}", flagsFile.string());
            }
        }
    }

    if (params.Engine.Side == EngineSide::Studio && mServerEmulator != nullptr) {
        std::string ver  = params.Engine.Version.empty() ? Pe::ReadProductVersion(exe) : params.Engine.Version;
        std::string hash = params.Engine.Hash.empty() ? engineDir.filename().string() : params.Engine.Hash;
        mServerEmulator->SetLaunchedStudioVersion(ver, hash);
        Out("LaunchEngine", "Studio client-version pinned to \"{}\" (upload {})", ver, hash);
    }

    // A launched client has no cookie, so in auth mode mint a launch ticket for the local user and
    // pass it to the injector (-t) for PlaceLauncher to redeem. Remote joins are the host's job.
    {
        EngineSide side = params.LaunchSide.value_or(params.Engine.Side);
        bool authEnabled = GetRegistry() != nullptr &&
                           GetRegistry()->GetKeyValue<bool>("emu.auth.enabled").value_or(false);
        if (authEnabled && side == EngineSide::Client && !params.RemoteEmulatorHost.has_value()) {
            EmuDb *master = GetEmuDbManager() ? GetEmuDbManager()->GetMasterDatabase() : nullptr;
            bool haveToken = params.SessionToken.has_value() && !params.SessionToken->empty();
            if (haveToken && params.SessionToken->rfind("fedvoucher.", 0) == 0) {
                // Federated (slave) join to a server on this same machine (loopback): the voucher can't
                // resolve as a local session, so forward it as the launch ticket - the server redeems it
                // federated-side (AuthTicketRedeemHandler) and stamps the real identity.
                params.LaunchTicket = *params.SessionToken;
                Out("LaunchEngine", "Loopback federated join; forwarding voucher as the launch ticket");
            } else {
                // Identity is the account the user logged in as; with no login the client launches as a
                // guest (the local registry identity is not used in auth mode).
                std::optional<AuthUtil::SessionUser> account;
                if (haveToken)
                    account = AuthUtil::ResolveSessionUser(master, *params.SessionToken);

                if (account) {
                    std::string ticket = AuthUtil::MintAuthTicket(master, account->id, params.PlaceId.value_or(0));
                    if (!ticket.empty()) {
                        params.LaunchTicket = ticket;
                        Out("LaunchEngine", "Minted launch ticket for {} (id {})", account->name, account->id);
                    }
                } else {
                    params.LaunchTicket = AuthUtil::EncodeGuestTicket(AuthUtil::MakeGuestUser());
                    Out("LaunchEngine", "No login; launching as guest");
                }
            }
        }
    }

    const EngineLaunchResponse response = LaunchProcessThroughInjector(params.Engine.Architecture, exe, params);
    if (response == EngineLaunchResponse::Success && *params.Headless) {
        ServerConsole *console = mServerEmulator->GetServerConsole();
        const uint64_t session = console->Open(*params.PlaceId, params.Port.value_or(53640), params.Engine);
        console->AddLine(session, "Info", std::format("Starting {} {} for place {} on port {}",
            EngineSideAsString(params.Engine.Side), params.Engine.Version, *params.PlaceId,
            params.Port.value_or(53640)));
    }
    return response;
}

std::vector<ChildProcess> Core::GetRunningChildProcesses() {
    std::vector<ChildProcess> children;
    {
        std::lock_guard lock(mAndroidProcessesMutex);
        std::erase_if(mAndroidProcesses, [](const AndroidProcess &process) {
#if defined(_WIN32)
            if (WaitForSingleObject(process.Handle, 0) != WAIT_OBJECT_0)
                return false;
            CloseHandle(process.Handle);
            return true;
#else
            return process.Exited == nullptr || process.Exited->load();
#endif
        });
        for (const AndroidProcess &process : mAndroidProcesses)
            children.push_back({process.Pid, process.Name});
    }

    if (mServerEmulator == nullptr)
        return children;
    // Hooked engines ping the emulator; ones on this machine are the ones this app started.
    for (const RunningInstance &instance : mServerEmulator->GetRunningInstances()) {
        if (instance.Ip.empty() || !IsLoopbackOrEmpty(instance.Ip))
            continue;
        std::string name = instance.Side == EngineSide::Client ? "Player"
            : instance.Side == EngineSide::Studio ? "Studio"
            : instance.StudioHosted ? "Studio game server" : "RCCService game server";
        if (!instance.Version.empty())
            name += " " + instance.Version;
        if (instance.Side == EngineSide::Server && instance.PlaceId.has_value())
            name += " (place " + std::to_string(*instance.PlaceId) + ")";
        children.push_back({instance.Pid, std::move(name)});
    }
    return children;
}

bool Core::EndChildProcess(int pid) {
    {
        std::lock_guard lock(mAndroidProcessesMutex);
        for (const AndroidProcess &process : mAndroidProcesses) {
            if (process.Pid != pid)
                continue;
#if defined(_WIN32)
            return TerminateProcess(process.Handle, 0) != 0;
#elif !defined(__ANDROID__)
            return kill(process.Pid, SIGTERM) == 0;
#else
            return false;
#endif
        }
    }
    return mServerEmulator != nullptr && mServerEmulator->StopGameServer(pid);
}

bool Core::EndWineProcess(int pid) {
#if (defined(__unix__) || defined(__APPLE__)) && !defined(__ANDROID__)
    std::string wineExe = "wine";
    const std::filesystem::path bundled = GetUserDataDir() / NW_PATH_WINE_ROOT / "bin" / "wine";
    if (std::optional<std::string> custom = CustomWineExe(mRegistry))
        wineExe = *custom;
    else if (std::filesystem::exists(bundled))
        wineExe = bundled.string();
    const std::string prefix = ResolveWinePrefix(GetUserDataDir(), mRegistry).generic_string();
    // Wine can take a moment to start, so this stays off the event loop.
    std::thread([wineExe, prefix, pid] {
        RunProcessAndWait(wineExe, {"taskkill", "/F", "/PID", std::to_string(pid)}, {{"WINEPREFIX", prefix}});
    }).detach();
    return true;
#else
    (void)pid;
    return false;
#endif
}

std::filesystem::path Core::GetRccServerPlacePath(int64_t placeId) {
    return GetUserDataDir() / NW_PATH_CACHE / "rcc-server-places" / (std::to_string(placeId) + ".rbxl");
}

void Core::ResolveHeadless(EngineStartParameters &params, const std::filesystem::path &exe) {
    const bool hostsServer = params.LaunchSide.value_or(params.Engine.Side) == EngineSide::Server &&
        (exe.filename() == "RCCService.exe" || exe.filename() == "RobloxStudioBeta.exe");
    if (!hostsServer || !params.PlaceId.has_value() || mServerEmulator == nullptr)
        params.Headless = false;
    else if (!params.Headless.has_value())
        params.Headless = mRegistry == nullptr ||
            mRegistry->GetKeyValue<bool>("emu.servers.headless").value_or(true);
}

std::optional<Core::ServerPlacePlan> Core::PlanServerPlace(const EngineStartParameters &params,
                                                           const std::filesystem::path &engineDir,
                                                           const std::filesystem::path &exe) {
    if (!params.PlaceId.has_value() || params.LaunchSide.value_or(params.Engine.Side) != EngineSide::Server)
        return std::nullopt;

    std::string productVersion = Pe::ReadProductVersion(exe);
    if (productVersion.empty())
        productVersion = params.Engine.Version;

    ServerPlacePlan plan;
    plan.PlaceId = *params.PlaceId;
    plan.Fingerprint = engineDir.filename().string() + "|" + productVersion;

    if (params.Engine.Side == EngineSide::Studio) {
        // Studio's StartServer task reads this launch-only place copy. Embedding the
        // bootstrap here keeps scripts out of the separate edit-mode DataModel.
        const int64_t universeId = mEmuDbManager.GetUniverseIdForPlace(plan.PlaceId).value_or(plan.PlaceId);
        plan.Bootstrap = mPluginManager.BuildStudioServerBootstrap(plan.PlaceId, universeId,
                                                                   params.Headless.value_or(false));
        // The overlay plugin's console bridge runs the status window's commands with loadstring.
        plan.Bootstrap.EnableLoadString = params.Headless.value_or(false);
        return plan;
    }

    if (params.Engine.Side != EngineSide::Server || !params.Headless.value_or(false))
        return std::nullopt;
    Plugin *overlay = mPluginManager.GetPluginFromIdentifier("overlay@noobwarrior.org");
    std::vector<unsigned char> bridge;
    if (overlay == nullptr ||
        !overlay->ReadFile("server-console/ServerScriptService/NoobWarriorServerConsole.server.lua", &bridge)) {
        Out("LaunchEngine", "The overlay plugin's server console script is missing, so this server's status window will stay empty");
        return std::nullopt;
    }
    plan.Bootstrap.Scripts.push_back({
        "__noobWarriorServerConsole",
        "Script",
        std::string(bridge.begin(), bridge.end()),
        "ServerScriptService",
        false,
    });
    plan.Bootstrap.EnableLoadString = true;
    plan.OutputPath = GetRccServerPlacePath(plan.PlaceId);
    return plan;
}

void Core::PrepareServerPlaceAsync(EngineStartParameters params, std::function<void()> done, bool remote) {
    // Anything that goes wrong here is left for LaunchEngine, which reports it the usual way.
    if (!IsEngineInManifest(params.Engine) ||
        (mRegistry != nullptr && mRegistry->GetKeyValue<bool>("disable_rbxl_mutation") == true)) {
        done();
        return;
    }
    const std::filesystem::path engineDir = GetEngineDirectory(params.Engine);
    const std::filesystem::path exe = FindEngineExecutable(engineDir);
    if (exe.empty()) {
        done();
        return;
    }
    ResolveHeadless(params, exe);
    std::optional<ServerPlacePlan> plan = PlanServerPlace(params, engineDir, exe);
    EmuDb *db = plan.has_value() ? mEmuDbManager.GetFirstDbWhereItemExists(ItemType::Asset, plan->PlaceId) : nullptr;
    std::string sourceHash;
    if (db == nullptr || db->RetrieveAssetDataHash(plan->PlaceId, 0, &sourceHash) != SqlDb::Response::Success ||
        sourceHash.empty()) {
        done();
        return;
    }

    const std::filesystem::path cacheDirectory = GetUserDataDir() / NW_PATH_CACHE / "studio-server-places" /
        ("v" + std::to_string(kStudioServerPlaceCacheSchema));
    const std::string cacheKey = ComputeStudioServerPlaceCacheKey(sourceHash, plan->Bootstrap, plan->Fingerprint);
    std::error_code ec;
    std::vector<unsigned char> data;
    if (cacheKey.empty() || std::filesystem::exists(StudioServerPlaceCacheEntry(cacheDirectory, cacheKey), ec) ||
        db->RetrieveAssetData(plan->PlaceId, 0, &data) != SqlDb::Response::Success || data.empty()) {
        done();
        return;
    }

    // The database and the plugins belong to this thread, so only the bytes go to the worker.
    Out("LaunchEngine", "Preparing place {} for its game server in the background ({} bytes)", plan->PlaceId, data.size());
    mPreparingPlaces.push_back({plan->PlaceId, std::time(nullptr), remote});
    if (params.Headless.value_or(false) && mServerEmulator != nullptr) {
        ServerConsole *console = mServerEmulator->GetServerConsole();
        const uint64_t session = console->OpenPreparing(plan->PlaceId, params.Port.value_or(53640), params.Engine);
        console->AddLine(session, "Info", "Preparing the place for this server. A large place can take a minute or two.");
    }
    std::thread([this, sourceHash, cacheDirectory, cacheKey, plan = std::move(*plan), data = std::move(data),
                 done = std::move(done)]() mutable {
        const std::filesystem::path scratch = cacheDirectory / ("prepare-" + cacheKey + ".rbxl");
        std::string error;
        const StudioServerPlacePreparationResponse response = PrepareStudioServerPlace(
            sourceHash, plan.Bootstrap, plan.Fingerprint, cacheDirectory, scratch,
            [&data](std::vector<unsigned char> &place, std::string *) {
                place = std::move(data);
                return true;
            }, nullptr, &error);
        std::error_code removeError;
        std::filesystem::remove(scratch, removeError);
        RunOnEventLoop([this, response, error, placeId = plan.PlaceId, done = std::move(done)]() {
            std::erase_if(mPreparingPlaces, [placeId](const PreparingServerPlace &entry) { return entry.PlaceId == placeId; });
            if (response == StudioServerPlacePreparationResponse::Failed)
                Out("LaunchEngine", "Could not prepare place {} in the background: {}", placeId, error);
            done();
        });
    }).detach();
}

std::vector<PreparingServerPlace> Core::GetPreparingServerPlaces() {
    return mPreparingPlaces;
}

bool Core::IsPreparingServerPlace(int64_t placeId) {
    return std::any_of(mPreparingPlaces.begin(), mPreparingPlaces.end(),
        [placeId](const PreparingServerPlace &entry) { return entry.PlaceId == placeId; });
}
