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

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct evhttp;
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

struct McpToolResult {
    bool IsError { false };
    std::string Text;
    std::optional<nlohmann::json> StructuredContent;

    static McpToolResult Ok(std::string text, std::optional<nlohmann::json> structured = std::nullopt) {
        return { false, std::move(text), std::move(structured) };
    }
    static McpToolResult OkJson(const nlohmann::json &data) {
        return { false, data.dump(2), data };
    }
    static McpToolResult Error(std::string message) {
        return { true, std::move(message), std::nullopt };
    }
};

struct McpToolDef {
    std::string Name;
    std::string Description;
    nlohmann::json InputSchema;
    McpToolAnnotations Annotations;
    std::function<McpToolResult(const nlohmann::json &args)> Handler;
};

struct McpResourceDef {
    std::string Uri;
    std::string Name;
    std::string Description;
    std::string MimeType { "application/json" };
    std::function<std::optional<std::string>()> Handler;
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

    void RegisterResource(McpResourceDef resource);
    void UnregisterResource(const std::string &uri);
    bool HasResource(const std::string &uri) const;

    // Dispatches a single JSON-RPC 2.0 message per MCP 2026-07-28.
    // Returns std::nullopt for notifications.
    std::optional<nlohmann::json> HandleJsonRpc(const nlohmann::json &message,
                                                int *outHttpStatus = nullptr);

    static bool IsAllowedOrigin(std::string_view origin);
    static std::string StripAnsi(std::string_view text);
    static bool IsReadOnlySql(SqlDb *db, const std::string &sql, std::string *reason = nullptr);
    static bool IsLoopbackAddress(std::string_view address);
    static nlohmann::json SqlRowsToJson(const SqlRows &rows);

private:
    static void OnHttpRequest(evhttp_request *req, void *arg);
    void HandleHttpRequest(evhttp_request *req);
    bool CheckAuth(evhttp_request *req) const;
    void RegisterCoreToolsAndResources();
    ShellSession *EnsureShellSession();

    Core *mCore { nullptr };
    evhttp *mServer { nullptr };
    bool mRunning { false };
    std::string mAddress;
    uint16_t mBoundPort { 0 };
    std::string mToken;

    std::map<std::string, McpToolDef> mTools;
    std::map<std::string, McpResourceDef> mResources;
    std::unique_ptr<ShellSession> mShellSession;
};
}
