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
// File: VoiceCoreClient.cpp
// Started by: Hattozo
// Started on: 12/1/2026
// Description: Voice policy and TURN credentials fetched from the host's Core emulator.

#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <winhttp.h>

#include <cstdio>
#include <cstdlib>
#include <memory>

#include <nlohmann/json.hpp>

#include "LocalRccShared.h"
#include "VoiceCoreClient.h"

using LocalRccShared::Log;

namespace VoiceCoreClient {
namespace {
struct InternetHandleCloser {
    void operator()(void *handle) const { WinHttpCloseHandle(handle); }
};
using InternetHandle = std::unique_ptr<void, InternetHandleCloser>;

std::optional<long long> ReadPositiveEnvironmentInteger(const char *name) {
    char text[32] {};
    const DWORD length = GetEnvironmentVariableA(name, text, sizeof(text));
    if (length == 0 || length >= sizeof(text))
        return std::nullopt;
    char *end = nullptr;
    const long long value = std::strtoll(text, &end, 10);
    if (!end || *end != '\0' || value <= 0)
        return std::nullopt;
    return value;
}

std::optional<nlohmann::json> FetchJson(const wchar_t *path, const std::wstring &headers = {}) {
    INTERNET_PORT port = 8080;
    if (const auto configured = ReadPositiveEnvironmentInteger("NOOBHOOK_HTTP_PORT");
        configured && *configured <= 65535) {
        port = static_cast<INTERNET_PORT>(*configured);
    }

    InternetHandle internet(WinHttpOpen(L"noobWarrior LocalRCC voice/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!internet)
        return std::nullopt;
    WinHttpSetTimeouts(internet.get(), 1500, 1500, 1500, 2000);
    InternetHandle connection(WinHttpConnect(internet.get(), L"127.0.0.1", port, 0));
    if (!connection)
        return std::nullopt;
    InternetHandle request(WinHttpOpenRequest(connection.get(), L"GET", path, nullptr,
                                              WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0));
    if (!request)
        return std::nullopt;

    if (!headers.empty() &&
        !WinHttpAddRequestHeaders(request.get(), headers.c_str(), static_cast<DWORD>(-1L),
                                  WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE)) {
        return std::nullopt;
    }
    if (!WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.get(), nullptr)) {
        return std::nullopt;
    }

    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    if (!WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize,
                             WINHTTP_NO_HEADER_INDEX) || status != 200) {
        return std::nullopt;
    }

    constexpr size_t kMaxResponseBytes = 16384;
    std::string response;
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.get(), &available))
            return std::nullopt;
        if (available == 0)
            break;
        if (available > kMaxResponseBytes || response.size() > kMaxResponseBytes - available)
            return std::nullopt;
        const size_t offset = response.size();
        response.resize(offset + available);
        DWORD read = 0;
        if (!WinHttpReadData(request.get(), response.data() + offset, available, &read))
            return std::nullopt;
        response.resize(offset + read);
    }

    nlohmann::json document = nlohmann::json::parse(response, nullptr, false);
    if (document.is_discarded() || !document.is_object())
        return std::nullopt;
    return document;
}

std::optional<TurnCredentials> FetchCoreTurnAuth() {
    const std::optional<nlohmann::json> document = FetchJson(L"/emu/v1/voice/turn-auth");
    if (!document) {
        Log("voice", "Core TURN auth request (/emu/v1/voice/turn-auth) failed or returned non-200");
        return std::nullopt;
    }

    const auto uris = document->find("uris");
    if (uris == document->end() || !uris->is_array() || uris->empty()) {
        Log("voice", "Core TURN auth response has no uris array");
        return std::nullopt;
    }

    TurnCredentials credentials;
    auto pushUri = [&](const std::string &text) {
        if ((text.starts_with("turn:") || text.starts_with("turns:")) && text.size() <= 1024 &&
            credentials.Uris.size() < 4) {
            credentials.Uris.push_back(text);
        }
    };
    for (const nlohmann::json &uri : *uris) {
        if (uri.is_string()) {
            pushUri(uri.get_ref<const std::string &>());
        } else if (uri.is_array()) {
            for (const nlohmann::json &nested : uri) {
                if (nested.is_string())
                    pushUri(nested.get_ref<const std::string &>());
            }
        }
    }
    if (credentials.Uris.empty()) {
        Log("voice", "Core TURN auth response had no usable turn:/turns: URIs");
        return std::nullopt;
    }
    credentials.Username = document->value("username", "");
    credentials.Password = document->value("password", "");
    credentials.TtlSeconds = document->value("ttl", 3600);
    if (credentials.Username.empty() || credentials.Password.empty() ||
        credentials.TtlSeconds < 60 || credentials.TtlSeconds > 86400) {
        Log("voice", "Core TURN auth response had invalid credentials or ttl=%d", credentials.TtlSeconds);
        return std::nullopt;
    }

    Log("voice", "Fetched TURN auth from local Core primaryUri=%s uriCount=%zu ttl=%d",
        credentials.Uris.front().c_str(), credentials.Uris.size(), credentials.TtlSeconds);
    return credentials;
}

std::string FindLanIpv4Address() {
    ULONG bufferSize = 16 * 1024;
    std::vector<unsigned char> buffer(bufferSize);
    constexpr ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
        GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_INCLUDE_GATEWAYS;
    auto *adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buffer.data());
    ULONG result = GetAdaptersAddresses(AF_INET, flags, nullptr, adapters, &bufferSize);
    if (result == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(bufferSize);
        adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buffer.data());
        result = GetAdaptersAddresses(AF_INET, flags, nullptr, adapters, &bufferSize);
    }
    if (result != NO_ERROR)
        return {};

    for (const bool requireGateway : {true, false}) {
        for (auto *adapter = adapters; adapter; adapter = adapter->Next) {
            if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK ||
                adapter->IfType == IF_TYPE_TUNNEL || (requireGateway && !adapter->FirstGatewayAddress)) {
                continue;
            }
            for (auto *unicast = adapter->FirstUnicastAddress; unicast; unicast = unicast->Next) {
                if (!unicast->Address.lpSockaddr || unicast->Address.lpSockaddr->sa_family != AF_INET)
                    continue;
                const auto *address = reinterpret_cast<const sockaddr_in *>(unicast->Address.lpSockaddr);
                const auto *octets = reinterpret_cast<const unsigned char *>(&address->sin_addr.S_un.S_addr);
                if (octets[0] == 0 || octets[0] == 127 || octets[0] >= 224 ||
                    (octets[0] == 169 && octets[1] == 254)) {
                    continue;
                }
                char text[16] {};
                std::snprintf(text, sizeof(text), "%u.%u.%u.%u", octets[0], octets[1], octets[2], octets[3]);
                return text;
            }
        }
    }
    return {};
}
}

std::optional<UniverseVoiceSettings> FetchUniverseVoiceSettings() {
    const std::optional<long long> placeId = ReadPositiveEnvironmentInteger("NOOBHOOK_PLACEID");
    if (!placeId)
        return std::nullopt;

    const std::wstring headers = L"Roblox-Place-Id: " + std::to_wstring(*placeId) + L"\r\n";
    const std::optional<nlohmann::json> document = FetchJson(L"/v2/rccsettings/universe", headers);
    if (!document)
        return std::nullopt;

    const auto universe = document->find("isUniverseEnabledForVoice");
    const auto place = document->find("isPlaceEnabledForVoice");
    if (universe == document->end() || !universe->is_boolean() ||
        place == document->end() || !place->is_boolean()) {
        return std::nullopt;
    }

    UniverseVoiceSettings settings {universe->get<bool>(), place->get<bool>()};
    Log("voice", "Fetched universe voice settings placeId=%lld universe=%u place=%u", *placeId,
        static_cast<unsigned>(settings.UniverseEnabled), static_cast<unsigned>(settings.PlaceEnabled));
    return settings;
}

std::optional<TurnCredentials> ResolveTurnCredentials() {
    if (std::optional<TurnCredentials> credentials = FetchCoreTurnAuth())
        return credentials;

    const std::string host = FindLanIpv4Address();
    if (host.empty()) {
        Log("voice", "Core TURN auth is unavailable and no usable non-loopback IPv4 interface exists");
        return std::nullopt;
    }
    Log("voice", "Using LAN TURN fallback because Core auth was unavailable");
    TurnCredentials credentials;
    credentials.Uris.push_back("turn:" + host + ":3478?transport=udp");
    credentials.Username = "local-turn";
    credentials.Password = "local-pass";
    return credentials;
}
}
