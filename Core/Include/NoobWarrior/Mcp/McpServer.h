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
// File: McpServer.h
// Started by: Hattozo
// Started on: 12/16/2026
// Description: Streamable HTTP Model Context Protocol (MCP) server for Core and SDK tools.
#pragma once

#include <NoobWarrior/SqlDb/Common.h>

#include <nlohmann/json.hpp>

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

struct evhttp;
struct evhttp_connection;
struct evhttp_request;

namespace NoobWarrior {
class Core;
class ShellSession;
class SqlDb;

struct McpToolAnnotations {
    bool ReadOnlyHint { false };
    bool DestructiveHint { false };
    bool IdempotentHint { false };
    bool OpenWorldHint { false };
};

struct McpImageContent {
    std::string Data; // base64-encoded image bytes
    std::string MimeType { "image/png" };
};

struct McpToolResult {
    bool IsError { false };
    std::string Text;
    std::optional<nlohmann::json> StructuredContent;
    std::vector<McpImageContent> Images;

    static McpToolResult Ok(std::string text, std::optional<nlohmann::json> structured = std::nullopt) {
        return { false, std::move(text), std::move(structured), {} };
    }
    static McpToolResult OkJson(const nlohmann::json &data) {
        return { false, data.dump(2), data, {} };
    }
    static McpToolResult OkImage(std::string base64Data, std::string mimeType = "image/png",
                                 std::string text = {}, std::optional<nlohmann::json> structured = std::nullopt) {
        return { false, std::move(text), std::move(structured),
                 { McpImageContent { std::move(base64Data), std::move(mimeType) } } };
    }
    static McpToolResult OkImageBytes(const std::vector<unsigned char> &bytes, std::string mimeType = "image/png",
                                      std::string text = {}, std::optional<nlohmann::json> structured = std::nullopt);
    static McpToolResult Error(std::string message) {
        return { true, std::move(message), std::nullopt, {} };
    }
};

using McpToolReplyFn = std::function<void(McpToolResult)>;
using McpAsyncToolHandler = std::function<void(const nlohmann::json &args, McpToolReplyFn reply)>;

struct McpToolDef {
    std::string Name;
    std::string Description;
    nlohmann::json InputSchema;
    McpToolAnnotations Annotations;
    std::function<McpToolResult(const nlohmann::json &args)> Handler;
    McpAsyncToolHandler AsyncHandler {};
    const void *Owner { nullptr };
};

struct McpResourceDef {
    std::string Uri;
    std::string Name;
    std::string Description;
    std::string MimeType { "application/json" };
    std::function<std::optional<std::string>()> Handler;
    const void *Owner { nullptr };
};

class McpServer {
public:
    explicit McpServer(Core *core);
    ~McpServer();

    bool Start(const std::string &address = "127.0.0.1", uint16_t port = 9090);
    void Stop();

    bool IsRunning() const { return mRunning; }
    uint16_t GetBoundPort() const { return mBoundPort; }
    const std::string &GetAddress() const { return mAddress; }
    size_t GetToolCount() const { return mTools.size(); }
    size_t GetResourceCount() const { return mResources.size(); }

    void SetToken(const std::string &token) { mToken = token; }
    const std::string &GetToken() const { return mToken; }

    void RegisterTool(McpToolDef tool);
    void UnregisterTool(const std::string &name);
    bool HasTool(const std::string &name) const;
    const void *GetToolOwner(const std::string &name) const;

    void RegisterResource(McpResourceDef resource);
    void UnregisterResource(const std::string &uri);
    bool HasResource(const std::string &uri) const;
    const void *GetResourceOwner(const std::string &uri) const;

    // Removes every tool and resource registered with the given non-null owner pointer.
    size_t UnregisterByOwner(const void *owner);

    // Dispatches a single JSON-RPC 2.0 message per MCP 2026-07-28.
    // Returns std::nullopt for notifications.
    std::optional<nlohmann::json> HandleJsonRpc(const nlohmann::json &message,
                                                int *outHttpStatus = nullptr);

    // Dispatches a JSON-RPC 2.0 message that may complete asynchronously (e.g. tools with AsyncHandler).
    // Invokes `done` on the event-loop thread with the JSON-RPC response (or nullopt for notifications)
    // and HTTP status code.
    void HandleJsonRpcAsync(const nlohmann::json &message,
                            std::function<void(std::optional<nlohmann::json>, int)> done);

    static bool IsAllowedOrigin(std::string_view origin);
    static std::string StripAnsi(std::string_view text);
    static bool IsReadOnlySql(SqlDb *db, const std::string &sql, std::string *reason = nullptr);
    static bool IsLoopbackAddress(std::string_view address);
    static nlohmann::json SqlRowsToJson(const SqlRows &rows);

private:
    struct PendingHttpRequest {
        evhttp_request *Request { nullptr };
        evhttp_connection *Connection { nullptr };
        std::string Origin;
        bool ClientConnected { true };
        bool Replied { false };
    };

    static void OnHttpRequest(evhttp_request *req, void *arg);
    static void OnHttpClientDisconnect(evhttp_connection *conn, void *arg);
    void HandleHttpRequest(evhttp_request *req);
    void FinishPendingHttpRequest(const std::shared_ptr<PendingHttpRequest> &pending,
                                  const std::optional<nlohmann::json> &resp, int statusCode);
    bool CheckAuth(evhttp_request *req) const;
    void RegisterCoreToolsAndResources();
    void RegisterExtendedCoreTools();
    ShellSession *EnsureShellSession();

    Core *mCore { nullptr };
    evhttp *mServer { nullptr };
    bool mRunning { false };
    std::string mAddress;
    uint16_t mBoundPort { 0 };
    std::string mToken;

    std::map<std::string, McpToolDef> mTools;
    std::map<std::string, McpResourceDef> mResources;
    std::set<std::shared_ptr<PendingHttpRequest>> mPendingHttpRequests;
    std::shared_ptr<std::atomic<bool>> mAlive;
    std::unique_ptr<ShellSession> mShellSession;
};
}
