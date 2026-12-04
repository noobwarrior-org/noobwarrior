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
// File: Handler.h
// Started by: Hattozo
// Started on: 6/19/2025
// Description:
#pragma once

#include <evhttp.h>
#include <string>
#include <map>

namespace NoobWarrior {
class Core;

class ScopedHeaders {
public:
    explicit ScopedHeaders(evkeyvalq *headers) : mHeaders(headers) {}
    ~ScopedHeaders() { evhttp_clear_headers(mHeaders); }
    ScopedHeaders(const ScopedHeaders &) = delete;
    ScopedHeaders &operator=(const ScopedHeaders &) = delete;

private:
    evkeyvalq *mHeaders;
};

class Handler {
    friend class HttpServer;
public:
    static std::map<std::string, std::string> GetPostFormParameters(evhttp_request *req);
    // Parses only the query part. evhttp_parse_query rejects a whole URI with braces in it, and the Android app sends them.
    static int ParseQuery(const char *uri, evkeyvalq *out);
    virtual ~Handler() = default;

    virtual void OnRequest(evhttp_request *req, void *userdata) = 0;
protected:
    Core *mCore { nullptr };
};
}