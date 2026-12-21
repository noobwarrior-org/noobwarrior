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
// File: McpServer.cpp
// Started by: Hattozo
// Started on: 12/16/2026
// Description: Streamable HTTP Model Context Protocol (MCP) server for Core and SDK tools.
#include <NoobWarrior/Mcp/McpServer.h>
#include <NoobWarrior/Console/ShellSession.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/Lua/LuaState.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/PluginManager.h>
#include <NoobWarrior/Registry.h>
#include <NoobWarrior/SqlDb/SqlDb.h>

#include "../algorithm/base64.h"

#include <event2/buffer.h>
#include <event2/http.h>
#include <event2/keyvalq_struct.h>

#include <thread>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netinet/in.h>
#include <sys/socket.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <charconv>
#include <filesystem>

using namespace NoobWarrior;
using json = nlohmann::json;

namespace {
constexpr const char *kProtocolVersion = "2026-07-28";
constexpr int kErrorHeaderMismatch = -32020;
constexpr int kErrorUnsupportedProtocolVersion = -32022;
constexpr size_t kMaxRequestBodyBytes = 4 * 1024 * 1024;

constexpr std::string_view kInfoPragmas[] = {
    "table_info", "table_xinfo", "table_list", "index_list", "index_info", "index_xinfo",
    "foreign_key_list", "foreign_key_check", "integrity_check", "quick_check",
    "database_list", "collation_list", "function_list", "module_list", "pragma_list",
    "compile_options"
};

constexpr std::string_view kValuePragmas[] = {
    "user_version", "application_id", "schema_version", "data_version", "page_count",
    "page_size", "freelist_count", "encoding", "journal_mode", "foreign_keys", "auto_vacuum",
    "cache_size", "synchronous", "max_page_count"
};

int ReadOnlySqlAuthorizer(void *, int action, const char *arg1, const char *arg2, const char *, const char *) {
    switch (action) {
    case SQLITE_SELECT:
    case SQLITE_READ:
    case SQLITE_FUNCTION:
    case SQLITE_RECURSIVE:
        return SQLITE_OK;
    case SQLITE_PRAGMA: {
        if (arg1 == nullptr)
            return SQLITE_DENY;
        std::string name(arg1);
        std::transform(name.begin(), name.end(), name.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (std::ranges::find(kInfoPragmas, name) != std::end(kInfoPragmas))
            return SQLITE_OK;
        if (arg2 == nullptr && std::ranges::find(kValuePragmas, name) != std::end(kValuePragmas))
            return SQLITE_OK;
        return SQLITE_DENY;
    }
    default:
        return SQLITE_DENY;
    }
}

json MakeRpcResult(const json &id, json result) {
    return json {
        { "jsonrpc", "2.0" },
        { "id", id },
        { "result", std::move(result) }
    };
}

json MakeRpcError(const json &id, int code, const std::string &message,
                  std::optional<json> data = std::nullopt) {
    json err = {
        { "code", code },
        { "message", message }
    };
    if (data.has_value())
        err["data"] = std::move(*data);
    return json {
        { "jsonrpc", "2.0" },
        { "id", id },
        { "error", std::move(err) }
    };
}

void AddCorsHeaders(evhttp_request *req, std::string_view allowedOrigin) {
    evkeyvalq *out = evhttp_request_get_output_headers(req);
    if (!allowedOrigin.empty()) {
        std::string originStr(allowedOrigin);
        evhttp_add_header(out, "Access-Control-Allow-Origin", originStr.c_str());
        evhttp_add_header(out, "Vary", "Origin");
    }
    evhttp_add_header(out, "Access-Control-Allow-Methods", "POST, OPTIONS");
    evhttp_add_header(out, "Access-Control-Allow-Headers",
                      "Content-Type, Accept, Authorization, MCP-Protocol-Version, Mcp-Method, Mcp-Name");
    evhttp_add_header(out, "Access-Control-Expose-Headers", "MCP-Protocol-Version");
}

void SendTextResponse(evhttp_request *req, int code, const char *reason,
                      const char *contentType, std::string_view body,
                      std::string_view allowedOrigin = {}) {
    AddCorsHeaders(req, allowedOrigin);
    evhttp_add_header(evhttp_request_get_output_headers(req), "MCP-Protocol-Version", kProtocolVersion);
    if (contentType != nullptr && contentType[0] != '\0')
        evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", contentType);
    evbuffer *buf = evbuffer_new();
    if (!body.empty())
        evbuffer_add(buf, body.data(), body.size());
    evhttp_send_reply(req, code, reason, buf);
    evbuffer_free(buf);
}

const char *HttpReason(int code) {
    switch (code) {
    case 200: return "OK";
    case 202: return "Accepted";
    case 204: return "No Content";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    default: return "Error";
    }
}

std::optional<size_t> ParseIndex(const std::string &s) {
    size_t value {};
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (ec != std::errc() || ptr != s.data() + s.size())
        return std::nullopt;
    return value;
}

EmuDb *ResolveMountedDb(EmuDbManager *mgr, const json &selector) {
    if (mgr == nullptr)
        return nullptr;
    std::vector<EmuDb*> dbs = mgr->GetMountedDatabases();
    if (selector.is_number_integer()) {
        int64_t idx = selector.get<int64_t>();
        if (idx >= 0 && static_cast<size_t>(idx) < dbs.size())
            return dbs[static_cast<size_t>(idx)];
        return nullptr;
    }
    if (!selector.is_string())
        return nullptr;
    const std::string which = selector.get<std::string>();
    if (std::optional<size_t> idx = ParseIndex(which); idx.has_value() && *idx < dbs.size())
        return dbs[*idx];
    for (EmuDb *db : dbs) {
        std::string file = db->GetFileName();
        if (file == which || file == which + ".nwdb" || db->GetFilePath().string() == which)
            return db;
    }
    return nullptr;
}

json BuildServerStatusJson(Core *core) {
    Registry *reg = core->GetRegistry();
    EmuDbManager *mgr = core->GetEmuDbManager();
    EmuDb *master = mgr != nullptr ? mgr->GetMasterDatabase() : nullptr;

    json children = json::array();
    for (const ChildProcess &child : core->GetRunningChildProcesses()) {
        children.push_back({
            { "pid", child.Pid },
            { "name", child.Name }
        });
    }

    json preparing = json::array();
    for (const PreparingServerPlace &place : core->GetPreparingServerPlaces()) {
        preparing.push_back({
            { "place_id", place.PlaceId },
            { "started_at", place.StartedAt },
            { "remote", place.Remote }
        });
    }

    json status = {
        { "running", core->IsServerEmulatorRunning() },
        { "http_port", reg != nullptr ? reg->GetKeyValue<uint16_t>("emu.http_port").value_or(8080) : 8080 },
        { "https_port", reg != nullptr ? reg->GetKeyValue<uint16_t>("emu.https_port").value_or(53640) : 53640 },
        { "mounted_databases", mgr != nullptr ? mgr->GetMountedDatabases().size() : 0 },
        { "master_database", master != nullptr ? json(master->GetFileName()) : json(nullptr) },
        { "child_processes", std::move(children) },
        { "preparing_places", std::move(preparing) }
    };
    if (master != nullptr && reg != nullptr) {
        status["accounts_count"] = AuthUtil::ListLocalAccounts(master).size();
        status["registration_mode"] = AuthUtil::RegistrationMode(reg);
    }
    return status;
}

json BuildDatabasesJson(Core *core) {
    EmuDbManager *mgr = core->GetEmuDbManager();
    json mounted = json::array();
    if (mgr != nullptr) {
        std::vector<EmuDb*> dbs = mgr->GetMountedDatabases();
        EmuDb *master = mgr->GetMasterDatabase();
        for (size_t i = 0; i < dbs.size(); ++i) {
            EmuDb *db = dbs[i];
            const EmuDbManager::MountInfo *info = mgr->GetMountInfo(db);
            mounted.push_back({
                { "index", i },
                { "file_name", db->GetFileName() },
                { "file_path", db->GetFilePath().string() },
                { "title", db->GetTitle() },
                { "is_master", db == master },
                { "read_only", db->IsReadOnly() },
                { "locked", mgr->IsLocked(db) },
                { "held", mgr->IsHeld(db) },
                { "owner_plugin", info != nullptr ? info->OwnerPluginId : "" }
            });
        }
    }

    json available = json::array();
    if (mgr != nullptr) {
        for (const std::filesystem::path &p : mgr->GetAvailableDatabaseFiles())
            available.push_back(p.string());
    }

    return json {
        { "mounted", std::move(mounted) },
        { "available", std::move(available) }
    };
}

json BuildPluginsJson(Core *core) {
    PluginManager *pm = core->GetPluginManager();
    json list = json::array();
    if (pm != nullptr) {
        for (Plugin *plugin : pm->GetMountedPlugins()) {
            const Plugin::Properties props = plugin->GetProperties();
            list.push_back({
                { "identifier", props.Identifier },
                { "title", props.Title },
                { "version", props.Version },
                { "description", props.Description },
                { "file_name", props.FileName },
                { "privileged", props.IsPrivileged }
            });
        }
    }
    return list;
}

json BuildToolCallPayload(const McpToolResult &res) {
    json content = json::array();
    if (!res.Text.empty() || res.Images.empty()) {
        content.push_back({
            { "type", "text" },
            { "text", res.Text }
        });
    }
    for (const McpImageContent &img : res.Images) {
        content.push_back({
            { "type", "image" },
            { "data", img.Data },
            { "mimeType", img.MimeType.empty() ? "image/png" : img.MimeType }
        });
    }
    json payload = {
        { "content", std::move(content) },
        { "isError", res.IsError }
    };
    if (res.StructuredContent.has_value())
        payload["structuredContent"] = *res.StructuredContent;
    return payload;
}

std::string FailReasonText(SqlDb::FailReason reason) {
    switch (reason) {
    case SqlDb::FailReason::None: return "none";
    case SqlDb::FailReason::CantOpen: return "the file can't be opened";
    case SqlDb::FailReason::TransactionFailed: return "a transaction failed";
    case SqlDb::FailReason::MigrationFailed: return "its schema couldn't be upgraded";
    case SqlDb::FailReason::ReadOnlyOutOfDate: return "it's read-only and its schema is out of date";
    default: return "unknown error";
    }
}
}

McpToolResult McpToolResult::OkImageBytes(const std::vector<unsigned char> &bytes, std::string mimeType,
                                          std::string text, std::optional<nlohmann::json> structured) {
    std::string b64 = bytes.empty()
                          ? std::string()
                          : base64_encode(bytes.data(), static_cast<unsigned int>(bytes.size()));
    return OkImage(std::move(b64), std::move(mimeType), std::move(text), std::move(structured));
}

McpServer::McpServer(Core *core) : mCore(core), mAlive(std::make_shared<std::atomic<bool>>(true)) {
    RegisterCoreToolsAndResources();
}

McpServer::~McpServer() {
    if (mAlive)
        mAlive->store(false, std::memory_order_release);
    Stop();
    mTools.clear();
    mResources.clear();
    mShellSession.reset();
}

bool McpServer::Start(const std::string &address, uint16_t port) {
    if (mRunning)
        return true;
    if (mCore == nullptr || mCore->GetEventBase() == nullptr)
        return false;
    if (mToken.empty() && !IsLoopbackAddress(address)) {
        mCore->Out("McpServer", "Refusing to listen on non-loopback address {} without a bearer token (set mcp.token).", address);
        return false;
    }

    mServer = evhttp_new(mCore->GetEventBase());
    if (mServer == nullptr) {
        mCore->Out("McpServer", "Failed to create evhttp instance.");
        return false;
    }

    evhttp_set_allowed_methods(mServer,
                               EVHTTP_REQ_GET | EVHTTP_REQ_POST | EVHTTP_REQ_DELETE | EVHTTP_REQ_OPTIONS);
    evhttp_set_max_body_size(mServer, kMaxRequestBodyBytes);
    evhttp_set_gencb(mServer, &McpServer::OnHttpRequest, this);

    evhttp_bound_socket *handle = evhttp_bind_socket_with_handle(mServer, address.c_str(), port);
    if (handle == nullptr) {
        mCore->Out("McpServer", "Failed to bind HTTP MCP server to {}:{}", address, port);
        evhttp_free(mServer);
        mServer = nullptr;
        return false;
    }

    mBoundPort = port;
    evutil_socket_t fd = evhttp_bound_socket_get_fd(handle);
    if (fd >= 0) {
        sockaddr_storage ss {};
        socklen_t len = sizeof(ss);
        if (getsockname(fd, reinterpret_cast<sockaddr *>(&ss), &len) == 0) {
            if (ss.ss_family == AF_INET)
                mBoundPort = ntohs(reinterpret_cast<sockaddr_in *>(&ss)->sin_port);
            else if (ss.ss_family == AF_INET6)
                mBoundPort = ntohs(reinterpret_cast<sockaddr_in6 *>(&ss)->sin6_port);
        }
    }

    mAddress = address;
    mRunning = true;
    mCore->Out("McpServer", "Started HTTP MCP server on http://{}:{}/mcp", mAddress, mBoundPort);
    return true;
}

void McpServer::Stop() {
    if (!mRunning)
        return;
    mRunning = false;
    for (const auto &pending : mPendingHttpRequests) {
        if (pending->Connection != nullptr)
            evhttp_connection_set_closecb(pending->Connection, nullptr, nullptr);
        pending->ClientConnected = false;
    }
    mPendingHttpRequests.clear();
    mCore->Out("McpServer", "Stopping HTTP MCP server...");
    if (mServer != nullptr) {
        evhttp_free(mServer);
        mServer = nullptr;
    }
    mBoundPort = 0;
}

void McpServer::RegisterTool(McpToolDef tool) {
    if (tool.Name.empty() || (!tool.Handler && !tool.AsyncHandler))
        return;
    std::string name = tool.Name;
    mTools[std::move(name)] = std::move(tool);
}

void McpServer::UnregisterTool(const std::string &name) {
    mTools.erase(name);
}

bool McpServer::HasTool(const std::string &name) const {
    return mTools.contains(name);
}

const void *McpServer::GetToolOwner(const std::string &name) const {
    auto it = mTools.find(name);
    return it != mTools.end() ? it->second.Owner : nullptr;
}

void McpServer::RegisterResource(McpResourceDef resource) {
    if (resource.Uri.empty() || !resource.Handler)
        return;
    std::string uri = resource.Uri;
    mResources[std::move(uri)] = std::move(resource);
}

void McpServer::UnregisterResource(const std::string &uri) {
    mResources.erase(uri);
}

bool McpServer::HasResource(const std::string &uri) const {
    return mResources.contains(uri);
}

const void *McpServer::GetResourceOwner(const std::string &uri) const {
    auto it = mResources.find(uri);
    return it != mResources.end() ? it->second.Owner : nullptr;
}

size_t McpServer::UnregisterByOwner(const void *owner) {
    if (owner == nullptr)
        return 0;
    size_t removed = 0;
    for (auto it = mTools.begin(); it != mTools.end();) {
        if (it->second.Owner == owner) {
            it = mTools.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }
    for (auto it = mResources.begin(); it != mResources.end();) {
        if (it->second.Owner == owner) {
            it = mResources.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }
    return removed;
}

bool McpServer::IsAllowedOrigin(std::string_view origin) {
    if (origin.empty())
        return true;
    std::string_view rest = origin;
    if (rest.starts_with("http://"))
        rest.remove_prefix(7);
    else if (rest.starts_with("https://"))
        rest.remove_prefix(8);
    else
        return false;

    if (rest.find('/') != std::string_view::npos || rest.find('@') != std::string_view::npos)
        return false;

    std::string_view host = rest;
    if (rest.starts_with('[')) {
        size_t close = rest.find(']');
        if (close == std::string_view::npos)
            return false;
        host = rest.substr(0, close + 1);
        std::string_view after = rest.substr(close + 1);
        if (!after.empty()) {
            if (after[0] != ':' || after.size() == 1)
                return false;
            for (char c : after.substr(1)) {
                if (!std::isdigit(static_cast<unsigned char>(c)))
                    return false;
            }
        }
    } else if (size_t colon = rest.find(':'); colon != std::string_view::npos) {
        host = rest.substr(0, colon);
        std::string_view port = rest.substr(colon + 1);
        if (port.empty())
            return false;
        for (char c : port) {
            if (!std::isdigit(static_cast<unsigned char>(c)))
                return false;
        }
    }

    return host == "localhost" || host == "127.0.0.1" || host == "[::1]";
}

std::string McpServer::StripAnsi(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        if (text[i] == '\x1b' && i + 1 < text.size() && text[i + 1] == '[') {
            i += 2;
            while (i < text.size() && (text[i] < 0x40 || text[i] > 0x7e))
                ++i;
            if (i < text.size())
                ++i;
            continue;
        }
        out.push_back(text[i++]);
    }
    return out;
}

bool McpServer::IsReadOnlySql(SqlDb *db, const std::string &sql, std::string *reason) {
    auto fail = [&](std::string msg) {
        if (reason != nullptr)
            *reason = std::move(msg);
        return false;
    };
    if (db == nullptr || db->Get() == nullptr)
        return fail("Database is not open.");

    sqlite3 *handle = db->Get();
    sqlite3_set_authorizer(handle, &ReadOnlySqlAuthorizer, nullptr);
    sqlite3_stmt *stmt = nullptr;
    const char *tail = nullptr;
    int rc = sqlite3_prepare_v2(handle, sql.c_str(), static_cast<int>(sql.size()), &stmt, &tail);
    std::string err = rc != SQLITE_OK ? sqlite3_errmsg(handle) : std::string();
    const bool readOnly = rc == SQLITE_OK && stmt != nullptr && sqlite3_stmt_readonly(stmt) != 0;
    sqlite3_finalize(stmt);

    bool stacked = false;
    if (readOnly && tail != nullptr) {
        const char *end = sql.c_str() + sql.size();
        while (tail != nullptr && tail < end) {
            sqlite3_stmt *next = nullptr;
            const char *nextTail = nullptr;
            int nextRc = sqlite3_prepare_v2(handle, tail, static_cast<int>(end - tail), &next, &nextTail);
            const bool hasStatement = next != nullptr;
            sqlite3_finalize(next);
            if (nextRc != SQLITE_OK || hasStatement) {
                stacked = true;
                break;
            }
            if (nextTail == tail)
                break;
            tail = nextTail;
        }
    }
    sqlite3_set_authorizer(handle, nullptr, nullptr);

    if (rc != SQLITE_OK)
        return fail("SQL rejected while read_only=true: " + err);
    if (stmt == nullptr)
        return fail("No SQL statement to run.");
    if (!readOnly)
        return fail("Rejected non-read-only SQL while read_only=true.");
    if (stacked)
        return fail("Only a single statement is allowed while read_only=true.");
    return true;
}

bool McpServer::IsLoopbackAddress(std::string_view address) {
    if (address == "localhost" || address == "::1" || address == "[::1]")
        return true;
    if (!address.starts_with("127."))
        return false;
    int dots = 0;
    for (char c : address.substr(4)) {
        if (c == '.')
            ++dots;
        else if (!std::isdigit(static_cast<unsigned char>(c)))
            return false;
    }
    return dots == 2;
}

json McpServer::SqlRowsToJson(const SqlRows &rows) {
    json out = json::array();
    for (const SqlRow &row : rows) {
        json obj = json::object();
        for (const auto &[colName, val] : row) {
            std::visit([&](const auto &v) {
                using T = std::decay_t<decltype(v)>;
                if constexpr (std::is_same_v<T, std::monostate>) {
                    obj[colName] = nullptr;
                } else if constexpr (std::is_same_v<T, std::vector<unsigned char>>) {
                    obj[colName] = json {
                        { "_blob_bytes", v.size() }
                    };
                } else {
                    obj[colName] = v;
                }
            }, val);
        }
        out.push_back(std::move(obj));
    }
    return out;
}

ShellSession *McpServer::EnsureShellSession() {
    if (!mShellSession || !mShellSession->IsRunning())
        mShellSession = std::make_unique<ShellSession>(mCore, std::nullopt);
    return mShellSession.get();
}

std::optional<json> McpServer::HandleJsonRpc(const json &message, int *outHttpStatus) {
    auto setStatus = [&](int code) {
        if (outHttpStatus != nullptr)
            *outHttpStatus = code;
    };
    setStatus(200);

    if (!message.is_object()) {
        setStatus(400);
        return MakeRpcError(nullptr, -32600, "Invalid Request: expected JSON object.");
    }

    const bool hasId = message.contains("id") && !message["id"].is_null();
    const json id = hasId ? message["id"] : json(nullptr);

    if (!message.contains("method") || !message["method"].is_string()) {
        if (!hasId) {
            setStatus(202);
            return std::nullopt;
        }
        setStatus(400);
        return MakeRpcError(id, -32600, "Invalid Request: missing method.");
    }

    const std::string method = message["method"].get<std::string>();
    if (!hasId) {
        setStatus(202);
        return std::nullopt;
    }
    const json params = message.contains("params") && message["params"].is_object()
                            ? message["params"]
                            : json::object();

    // Validate per-request _meta["io.modelcontextprotocol/protocolVersion"] when provided.
    if (params.contains("_meta") && params["_meta"].is_object() &&
        params["_meta"].contains("io.modelcontextprotocol/protocolVersion")) {
        const json &verVal = params["_meta"]["io.modelcontextprotocol/protocolVersion"];
        if (!verVal.is_string() || verVal.get<std::string>() != kProtocolVersion) {
            setStatus(400);
            return MakeRpcError(
                id,
                kErrorUnsupportedProtocolVersion,
                "Unsupported protocol version",
                json {
                    { "supported", json::array({ kProtocolVersion }) },
                    { "requested", verVal }
                });
        }
    }

    if (method == "server/discover") {
        return MakeRpcResult(id, {
            { "resultType", "complete" },
            { "supportedVersions", json::array({ kProtocolVersion }) },
            { "capabilities", {
                { "tools", json::object() },
                { "resources", json::object() }
            } },
            { "_meta", {
                { "io.modelcontextprotocol/serverInfo", {
                    { "name", "noobWarrior" },
                    { "version", NOOBWARRIOR_VERSION }
                } }
            } },
            { "instructions", "noobWarrior Core and SDK stateless HTTP MCP server." },
            { "ttlMs", 60000 },
            { "cacheScope", "private" }
        });
    }

    if (method == "ping")
        return MakeRpcResult(id, json::object());

    if (method == "tools/list") {
        json tools = json::array();
        for (const auto &[name, def] : mTools) {
            json entry = {
                { "name", def.Name },
                { "description", def.Description },
                { "inputSchema", def.InputSchema.is_object()
                                     ? def.InputSchema
                                     : json { { "type", "object" }, { "properties", json::object() } } },
                { "annotations", {
                    { "readOnlyHint", def.Annotations.ReadOnlyHint },
                    { "destructiveHint", def.Annotations.DestructiveHint },
                    { "idempotentHint", def.Annotations.IdempotentHint },
                    { "openWorldHint", def.Annotations.OpenWorldHint }
                } }
            };
            tools.push_back(std::move(entry));
        }
        return MakeRpcResult(id, { { "tools", std::move(tools) } });
    }

    if (method == "tools/call") {
        if (!params.contains("name") || !params["name"].is_string())
            return MakeRpcError(id, -32602, "Invalid params: missing tool name.");

        const std::string toolName = params["name"].get<std::string>();
        auto it = mTools.find(toolName);
        if (it == mTools.end())
            return MakeRpcError(id, -32602, "Unknown tool: " + toolName);

        const json args = params.contains("arguments") && params["arguments"].is_object()
                              ? params["arguments"]
                              : json::object();

        McpToolResult res;
        if (it->second.AsyncHandler) {
            struct SyncReplyState {
                bool Closed { false };
                std::optional<McpToolResult> Result;
            };
            auto state = std::make_shared<SyncReplyState>();
            const McpAsyncToolHandler asyncHandler = it->second.AsyncHandler;
            try {
                asyncHandler(args, [state](McpToolResult r) {
                    if (state->Closed || state->Result.has_value())
                        return;
                    state->Result = std::move(r);
                });
            } catch (const std::exception &e) {
                if (!state->Result.has_value())
                    state->Result = McpToolResult::Error(std::string("Tool threw exception: ") + e.what());
            }
            state->Closed = true;
            if (state->Result.has_value())
                res = std::move(*state->Result);
            else
                res = McpToolResult::Error("Async tool '" + toolName + "' did not complete synchronously; use HTTP transport or HandleJsonRpcAsync.");
        } else {
            const auto handler = it->second.Handler;
            try {
                res = handler(args);
            } catch (const std::exception &e) {
                res = McpToolResult::Error(std::string("Tool threw exception: ") + e.what());
            }
        }

        return MakeRpcResult(id, BuildToolCallPayload(res));
    }

    if (method == "resources/list") {
        json resources = json::array();
        for (const auto &[uri, def] : mResources) {
            resources.push_back({
                { "uri", def.Uri },
                { "name", def.Name },
                { "description", def.Description },
                { "mimeType", def.MimeType }
            });
        }
        return MakeRpcResult(id, { { "resources", std::move(resources) } });
    }

    if (method == "resources/read") {
        if (!params.contains("uri") || !params["uri"].is_string())
            return MakeRpcError(id, -32602, "Invalid params: missing resource uri.");

        const std::string uri = params["uri"].get<std::string>();
        auto it = mResources.find(uri);
        if (it == mResources.end())
            return MakeRpcError(id, -32002, "Resource not found: " + uri);

        std::optional<std::string> content;
        const auto resourceHandler = it->second.Handler;
        const std::string mimeType = it->second.MimeType;
        try {
            content = resourceHandler();
        } catch (const std::exception &e) {
            return MakeRpcError(id, -32603, std::string("Resource handler failed: ") + e.what());
        }
        if (!content.has_value())
            return MakeRpcError(id, -32002, "Resource unavailable: " + uri);

        return MakeRpcResult(id, {
            { "contents", json::array({
                {
                    { "uri", uri },
                    { "mimeType", mimeType },
                    { "text", *content }
                }
            }) }
        });
    }

    return MakeRpcError(id, -32601, "Method not found: " + method);
}

void McpServer::HandleJsonRpcAsync(const json &message,
                                   std::function<void(std::optional<json>, int)> done) {
    if (!done)
        return;

    if (message.is_object() &&
        message.contains("id") && !message["id"].is_null() &&
        message.contains("method") && message["method"].is_string() &&
        message["method"].get<std::string>() == "tools/call") {
        const json id = message["id"];
        const json params = message.contains("params") && message["params"].is_object()
                                ? message["params"]
                                : json::object();

        // Check _meta protocol version before dispatching to an async handler.
        bool versionOk = true;
        if (params.contains("_meta") && params["_meta"].is_object() &&
            params["_meta"].contains("io.modelcontextprotocol/protocolVersion")) {
            const json &verVal = params["_meta"]["io.modelcontextprotocol/protocolVersion"];
            if (!verVal.is_string() || verVal.get<std::string>() != kProtocolVersion)
                versionOk = false;
        }

        if (versionOk && params.contains("name") && params["name"].is_string()) {
            const std::string toolName = params["name"].get<std::string>();
            auto it = mTools.find(toolName);
            if (it != mTools.end() && it->second.AsyncHandler) {
                const json args = params.contains("arguments") && params["arguments"].is_object()
                                      ? params["arguments"]
                                      : json::object();
                auto replied = std::make_shared<std::atomic<bool>>(false);
                auto donePtr = std::make_shared<std::function<void(std::optional<json>, int)>>(std::move(done));
                auto alive = mAlive;
                const std::thread::id callerThread = std::this_thread::get_id();
                Core *core = mCore;

                McpToolReplyFn reply = [replied, donePtr, alive, callerThread, core, id](McpToolResult res) {
                    if (replied->exchange(true))
                        return;
                    if (alive && !alive->load(std::memory_order_acquire))
                        return;
                    json rpcResp = MakeRpcResult(id, BuildToolCallPayload(res));
                    if (std::this_thread::get_id() == callerThread || core == nullptr) {
                        (*donePtr)(std::move(rpcResp), 200);
                    } else {
                        core->RunOnEventLoop([alive, donePtr, rpcResp = std::move(rpcResp)]() mutable {
                            if (alive && !alive->load(std::memory_order_acquire))
                                return;
                            (*donePtr)(std::move(rpcResp), 200);
                        });
                    }
                };

                const McpAsyncToolHandler asyncHandler = it->second.AsyncHandler;
                try {
                    asyncHandler(args, reply);
                } catch (const std::exception &e) {
                    reply(McpToolResult::Error(std::string("Tool threw exception: ") + e.what()));
                }
                return;
            }
        }
    }

    int statusCode = 200;
    std::optional<json> resp = HandleJsonRpc(message, &statusCode);
    done(std::move(resp), statusCode);
}

bool McpServer::CheckAuth(evhttp_request *req) const {
    if (mToken.empty())
        return IsLoopbackAddress(mAddress);
    const char *auth = evhttp_find_header(evhttp_request_get_input_headers(req), "Authorization");
    if (auth == nullptr)
        return false;
    std::string_view header(auth);
    constexpr std::string_view kPrefix = "Bearer ";
    if (!header.starts_with(kPrefix))
        return false;
    std::string_view provided = header.substr(kPrefix.size());
    if (provided.size() != mToken.size())
        return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < mToken.size(); ++i)
        diff |= static_cast<unsigned char>(provided[i] ^ mToken[i]);
    return diff == 0;
}

void McpServer::OnHttpRequest(evhttp_request *req, void *arg) {
    static_cast<McpServer *>(arg)->HandleHttpRequest(req);
}

void McpServer::OnHttpClientDisconnect(evhttp_connection *, void *arg) {
    auto *pending = static_cast<PendingHttpRequest *>(arg);
    pending->ClientConnected = false;
    pending->Connection = nullptr;
}

void McpServer::FinishPendingHttpRequest(const std::shared_ptr<PendingHttpRequest> &pending,
                                         const std::optional<json> &resp, int statusCode) {
    mPendingHttpRequests.erase(pending);
    if (pending->Replied)
        return;
    pending->Replied = true;
    if (!mRunning || !pending->ClientConnected || pending->Request == nullptr)
        return;
    if (pending->Connection != nullptr)
        evhttp_connection_set_closecb(pending->Connection, nullptr, nullptr);
    if (!resp.has_value()) {
        SendTextResponse(pending->Request, 202, "Accepted", nullptr, "", pending->Origin);
        return;
    }
    SendTextResponse(pending->Request, statusCode, HttpReason(statusCode), "application/json",
                     resp->dump(-1, ' ', false, json::error_handler_t::replace), pending->Origin);
}

void McpServer::HandleHttpRequest(evhttp_request *req) {
    evkeyvalq *inHeaders = evhttp_request_get_input_headers(req);
    const char *rawOrigin = evhttp_find_header(inHeaders, "Origin");
    std::string_view origin = rawOrigin != nullptr ? std::string_view(rawOrigin) : std::string_view();
    if (!origin.empty() && !IsAllowedOrigin(origin)) {
        SendTextResponse(req, 403, "Forbidden", "application/json",
                         R"({"error":"Origin not allowed"})");
        return;
    }

    const evhttp_cmd_type method = evhttp_request_get_command(req);
    if (method == EVHTTP_REQ_OPTIONS) {
        SendTextResponse(req, 204, "No Content", nullptr, "", origin);
        return;
    }

    const evhttp_uri *uri = evhttp_request_get_evhttp_uri(req);
    const char *rawPath = uri != nullptr ? evhttp_uri_get_path(uri) : nullptr;
    std::string_view path = rawPath != nullptr ? std::string_view(rawPath) : std::string_view();
    if (path != "/mcp" && path != "/mcp/") {
        SendTextResponse(req, 404, "Not Found", "application/json",
                         R"({"error":"Not found. MCP endpoint is /mcp"})", origin);
        return;
    }

    if (!CheckAuth(req)) {
        evhttp_add_header(evhttp_request_get_output_headers(req), "WWW-Authenticate", "Bearer");
        SendTextResponse(req, 401, "Unauthorized", "application/json",
                         R"({"error":"Unauthorized"})", origin);
        return;
    }

    // MCP 2026-07-28 Streamable HTTP uses a single stateless POST endpoint.
    if (method != EVHTTP_REQ_POST) {
        evhttp_add_header(evhttp_request_get_output_headers(req), "Allow", "POST, OPTIONS");
        SendTextResponse(req, 405, "Method Not Allowed", "application/json",
                         R"({"error":"Method not allowed; MCP 2026-07-28 uses POST /mcp"})", origin);
        return;
    }

    evbuffer *in = evhttp_request_get_input_buffer(req);
    const size_t len = evbuffer_get_length(in);
    std::string body(len, '\0');
    if (len > 0)
        evbuffer_copyout(in, body.data(), len);

    json parsed;
    try {
        parsed = json::parse(body);
    } catch (const std::exception &e) {
        json err = MakeRpcError(nullptr, -32700, std::string("Parse error: ") + e.what());
        SendTextResponse(req, 400, "Bad Request", "application/json", err.dump(), origin);
        return;
    }

    if (!parsed.is_object()) {
        json err = MakeRpcError(nullptr, -32600, "Invalid Request: expected a single JSON-RPC object.");
        SendTextResponse(req, 400, "Bad Request", "application/json", err.dump(), origin);
        return;
    }

    const json id = (parsed.contains("id") && !parsed["id"].is_null()) ? parsed["id"] : json(nullptr);
    const std::string rpcMethod = (parsed.contains("method") && parsed["method"].is_string())
                                      ? parsed["method"].get<std::string>()
                                      : std::string();
    const json params = (parsed.contains("params") && parsed["params"].is_object())
                            ? parsed["params"]
                            : json::object();

    // MCP 2026-07-28 header validation: MCP-Protocol-Version is mandatory on POST.
    const char *rawProtoVer = evhttp_find_header(inHeaders, "MCP-Protocol-Version");
    if (rawProtoVer == nullptr || rawProtoVer[0] == '\0') {
        json err = MakeRpcError(id, kErrorHeaderMismatch,
                                "Missing required MCP-Protocol-Version header.");
        SendTextResponse(req, 400, "Bad Request", "application/json", err.dump(), origin);
        return;
    }
    const std::string protoVer(rawProtoVer);

    // Must match params._meta["io.modelcontextprotocol/protocolVersion"] when present.
    if (params.contains("_meta") && params["_meta"].is_object() &&
        params["_meta"].contains("io.modelcontextprotocol/protocolVersion")) {
        const json &metaVer = params["_meta"]["io.modelcontextprotocol/protocolVersion"];
        if (!metaVer.is_string() || metaVer.get<std::string>() != protoVer) {
            json err = MakeRpcError(id, kErrorHeaderMismatch,
                                    "MCP-Protocol-Version header does not match _meta protocolVersion.");
            SendTextResponse(req, 400, "Bad Request", "application/json", err.dump(), origin);
            return;
        }
    }

    // Reject unsupported protocol versions with -32022.
    if (protoVer != kProtocolVersion) {
        json err = MakeRpcError(id, kErrorUnsupportedProtocolVersion,
                                "Unsupported protocol version",
                                json {
                                    { "supported", json::array({ kProtocolVersion }) },
                                    { "requested", protoVer }
                                });
        SendTextResponse(req, 400, "Bad Request", "application/json", err.dump(), origin);
        return;
    }

    // Validate Mcp-Method header mirroring when supplied.
    if (const char *rawMcpMethod = evhttp_find_header(inHeaders, "Mcp-Method"); rawMcpMethod != nullptr) {
        if (std::string_view(rawMcpMethod) != rpcMethod) {
            json err = MakeRpcError(id, kErrorHeaderMismatch,
                                    "Mcp-Method header does not match JSON-RPC method.");
            SendTextResponse(req, 400, "Bad Request", "application/json", err.dump(), origin);
            return;
        }
    }

    // Validate Mcp-Name header mirroring when supplied.
    if (const char *rawMcpName = evhttp_find_header(inHeaders, "Mcp-Name"); rawMcpName != nullptr) {
        std::string expectedName;
        if (rpcMethod == "tools/call" && params.contains("name") && params["name"].is_string())
            expectedName = params["name"].get<std::string>();
        else if (rpcMethod == "resources/read" && params.contains("uri") && params["uri"].is_string())
            expectedName = params["uri"].get<std::string>();

        if (expectedName.empty() || std::string_view(rawMcpName) != expectedName) {
            json err = MakeRpcError(id, kErrorHeaderMismatch,
                                    "Mcp-Name header does not match JSON-RPC target name.");
            SendTextResponse(req, 400, "Bad Request", "application/json", err.dump(), origin);
            return;
        }
    }

    auto pending = std::make_shared<PendingHttpRequest>();
    pending->Request = req;
    pending->Connection = evhttp_request_get_connection(req);
    pending->Origin = std::string(origin);
    if (pending->Connection != nullptr)
        evhttp_connection_set_closecb(pending->Connection, &McpServer::OnHttpClientDisconnect, pending.get());
    mPendingHttpRequests.insert(pending);

    HandleJsonRpcAsync(parsed, [this, pending](std::optional<json> resp, int statusCode) {
        FinishPendingHttpRequest(pending, resp, statusCode);
    });
}

void McpServer::RegisterCoreToolsAndResources() {
    RegisterResource({
        "nw://server/status",
        "Server Status",
        "Current state of the noobWarrior server emulator, mounted databases, and child processes.",
        "application/json",
        [this]() -> std::optional<std::string> {
            return BuildServerStatusJson(mCore).dump(2);
        }
    });

    RegisterResource({
        "nw://databases",
        "Databases",
        "Mounted and available .nwdb databases managed by Core.",
        "application/json",
        [this]() -> std::optional<std::string> {
            return BuildDatabasesJson(mCore).dump(2);
        }
    });

    RegisterResource({
        "nw://plugins",
        "Plugins",
        "Currently mounted noobWarrior plugins.",
        "application/json",
        [this]() -> std::optional<std::string> {
            return BuildPluginsJson(mCore).dump(2);
        }
    });

    RegisterTool({
        "server_status",
        "Returns the noobWarrior server emulator status, ports, mounted databases, and running processes.",
        { { "type", "object" }, { "properties", json::object() } },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this](const json &) {
            return McpToolResult::OkJson(BuildServerStatusJson(mCore));
        }
    });

    RegisterTool({
        "server_control",
        "Starts, stops, or restarts the noobWarrior server emulator.",
        {
            { "type", "object" },
            { "properties", {
                { "action", {
                    { "type", "string" },
                    { "enum", json::array({ "start", "stop", "restart" }) },
                    { "description", "Lifecycle action to perform on the server emulator." }
                } }
            } },
            { "required", json::array({ "action" }) }
        },
        { .DestructiveHint = true },
        [this](const json &args) {
            if (!args.contains("action") || !args["action"].is_string())
                return McpToolResult::Error("Missing required string parameter 'action'.");
            const std::string action = args["action"].get<std::string>();
            if (action == "start") {
                if (!mCore->IsServerEmulatorRunning())
                    mCore->StartServerEmulator();
            } else if (action == "stop") {
                mCore->StopServerEmulator();
            } else if (action == "restart") {
                mCore->RestartServerEmulator();
            } else {
                return McpToolResult::Error("Unknown action: " + action);
            }
            return McpToolResult::OkJson({
                { "action", action },
                { "running", mCore->IsServerEmulatorRunning() }
            });
        }
    });

    RegisterTool({
        "db_list",
        "Lists mounted databases and unmounted .nwdb files available on disk.",
        { { "type", "object" }, { "properties", json::object() } },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this](const json &) {
            return McpToolResult::OkJson(BuildDatabasesJson(mCore));
        }
    });

    RegisterTool({
        "db_mount",
        "Mounts a database by name or file path at an optional priority index (0 = master).",
        {
            { "type", "object" },
            { "properties", {
                { "target", { { "type", "string" }, { "description", "Database file name or path." } } },
                { "index", { { "type", "integer" }, { "description", "Optional mount priority index." } } }
            } },
            { "required", json::array({ "target" }) }
        },
        {},
        [this](const json &args) {
            if (!args.contains("target") || !args["target"].is_string())
                return McpToolResult::Error("Missing required string parameter 'target'.");
            EmuDbManager *mgr = mCore->GetEmuDbManager();
            if (mgr == nullptr)
                return McpToolResult::Error("Database manager is not initialized.");
            const std::string target = args["target"].get<std::string>();
            unsigned int index = static_cast<unsigned int>(mgr->GetMountedDatabases().size());
            if (args.contains("index") && args["index"].is_number_integer())
                index = static_cast<unsigned int>(std::max<int64_t>(0, args["index"].get<int64_t>()));

            std::filesystem::path path(target);
            SqlDb::FailReason res = path.has_parent_path()
                                        ? mgr->Mount(path, index)
                                        : mgr->Mount(target, index);
            if (res != SqlDb::FailReason::None)
                return McpToolResult::Error("Failed to mount database: " + FailReasonText(res));
            mgr->SaveMountsToRegistry();
            return McpToolResult::OkJson(BuildDatabasesJson(mCore));
        }
    });

    RegisterTool({
        "db_unmount",
        "Unmounts a mounted database by index or file name.",
        {
            { "type", "object" },
            { "properties", {
                { "db", { { "description", "Mounted database index (integer) or file name (string)." } } }
            } },
            { "required", json::array({ "db" }) }
        },
        { .DestructiveHint = true },
        [this](const json &args) {
            if (!args.contains("db"))
                return McpToolResult::Error("Missing required parameter 'db'.");
            EmuDbManager *mgr = mCore->GetEmuDbManager();
            if (mgr == nullptr)
                return McpToolResult::Error("Database manager is not initialized.");
            EmuDb *db = ResolveMountedDb(mgr, args["db"]);
            if (db == nullptr)
                return McpToolResult::Error("Mounted database not found.");
            if (mgr->IsLocked(db))
                return McpToolResult::Error("Database is locked by a plugin and cannot be unmounted.");
            if (!mgr->Unmount(db))
                return McpToolResult::Error("Database could not be unmounted (it may be locked or held by the SDK).");
            delete db;
            mgr->SaveMountsToRegistry();
            return McpToolResult::OkJson(BuildDatabasesJson(mCore));
        }
    });

    RegisterTool({
        "db_query",
        "Runs a single SQL statement against a mounted database. Defaults to read_only=true (queries and informational PRAGMAs only).",
        {
            { "type", "object" },
            { "properties", {
                { "db", { { "description", "Mounted database index (default 0 / master) or file name." } } },
                { "sql", { { "type", "string" }, { "description", "SQL statement to execute." } } },
                { "read_only", { { "type", "boolean" }, { "default", true }, { "description", "If true, rejects mutating SQL statements." } } }
            } },
            { "required", json::array({ "sql" }) }
        },
        { .DestructiveHint = true },
        [this](const json &args) {
            if (!args.contains("sql") || !args["sql"].is_string())
                return McpToolResult::Error("Missing required string parameter 'sql'.");
            const std::string sql = args["sql"].get<std::string>();
            const bool readOnly = args.value("read_only", true);

            EmuDbManager *mgr = mCore->GetEmuDbManager();
            if (mgr == nullptr)
                return McpToolResult::Error("Database manager is not initialized.");
            EmuDb *db = args.contains("db")
                            ? ResolveMountedDb(mgr, args["db"])
                            : mgr->GetMasterDatabase();
            if (db == nullptr)
                return McpToolResult::Error("Target mounted database not found.");
            if (std::string reason; readOnly && !IsReadOnlySql(db, sql, &reason))
                return McpToolResult::Error(reason);

            bool failed = false;
            SqlRows rows = db->Query(sql, &failed);
            if (failed)
                return McpToolResult::Error("SQL error: " + db->GetLastErrorMsg());
            return McpToolResult::OkJson({
                { "database", db->GetFileName() },
                { "row_count", rows.size() },
                { "rows", SqlRowsToJson(rows) }
            });
        }
    });

    RegisterTool({
        "registry_get",
        "Reads a scalar configuration value from the noobWarrior Registry by dotted key.",
        {
            { "type", "object" },
            { "properties", {
                { "key", { { "type", "string" }, { "description", "Dotted registry key (e.g. 'emu.http_port')." } } }
            } },
            { "required", json::array({ "key" }) }
        },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this](const json &args) {
            if (!args.contains("key") || !args["key"].is_string())
                return McpToolResult::Error("Missing required string parameter 'key'.");
            Registry *reg = mCore->GetRegistry();
            if (reg == nullptr)
                return McpToolResult::Error("Registry is not initialized.");
            const std::string key = args["key"].get<std::string>();
            if (LuaState::IsSecretRegistryKey(key))
                return McpToolResult::Error("Refusing to read secret registry key: " + key);
            json value = nullptr;
            if (auto b = reg->GetKeyValue<bool>(key); b.has_value()) {
                value = *b;
            } else if (auto d = reg->GetKeyValue<double>(key); d.has_value()) {
                double whole = 0.0;
                if (std::modf(*d, &whole) == 0.0 && std::abs(*d) < 9007199254740992.0)
                    value = static_cast<int64_t>(*d);
                else
                    value = *d;
            } else if (auto s = reg->GetKeyValue<std::string>(key); s.has_value()) {
                value = *s;
            }
            return McpToolResult::OkJson({ { "key", key }, { "value", value } });
        }
    });

    RegisterTool({
        "shell_run",
        "Runs a command in a Core noobWarrior ShellSession (escape hatch for account, studio, lua, and plugin commands).",
        {
            { "type", "object" },
            { "properties", {
                { "command", { { "type", "string" }, { "description", "Shell command line(s) to run." } } }
            } },
            { "required", json::array({ "command" }) }
        },
        { .DestructiveHint = true },
        [this](const json &args) {
            if (!args.contains("command") || !args["command"].is_string())
                return McpToolResult::Error("Missing required string parameter 'command'.");
            ShellSession *session = EnsureShellSession();
            auto [ok, rawOutput] = session->Run(args["command"].get<std::string>());
            std::string clean = StripAnsi(rawOutput);
            return McpToolResult {
                !ok,
                clean.empty() ? (ok ? "OK" : "Command failed.") : clean,
                json {
                    { "ok", ok },
                    { "output", clean },
                    { "in_mode", session->InMode() }
                },
                {}
            };
        }
    });

    RegisterExtendedCoreTools();
}
