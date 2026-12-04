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
// File: AccessManagementHandler.cpp
// Started by: Hattozo
// Started on: 12/3/2026
// Description: Grants every feature asked of the access-management API. Studio
//              0.749's game server uses it for chat and age checks. Callers
//              match answers by feature name, so the names are echoed back.
#include <NoobWarrior/HttpServer/Emulator/AccessManagementHandler.h>

#include <event2/buffer.h>
#include <event2/http.h>
#include <event2/keyvalq_struct.h>
#include <nlohmann/json.hpp>

#include <string>
#include <string_view>

using namespace NoobWarrior;

AccessManagementHandler::AccessManagementHandler() {}

void AccessManagementHandler::OnRequest(evhttp_request *req, void *) {
    nlohmann::json features = nlohmann::json::array();
    const char *query = evhttp_uri_get_query(evhttp_request_get_evhttp_uri(req));
    evkeyvalq params {};
    if (query != nullptr && evhttp_parse_query_str(query, &params) == 0) {
        for (const char *key : {"featureNames", "featureName"}) {
            const char *value = evhttp_find_header(&params, key);
            std::string_view names = value != nullptr ? value : "";
            while (!names.empty()) {
                const size_t comma = names.find(',');
                if (std::string_view name = names.substr(0, comma); !name.empty())
                    features.push_back({{"featureName", std::string(name)}, {"access", "Granted"}});
                names = comma == std::string_view::npos ? std::string_view {} : names.substr(comma + 1);
            }
        }
        evhttp_clear_headers(&params);
    }

    nlohmann::json body {{"access", "Granted"}, {"features", features}};
    if (!features.empty())
        body["featureName"] = features.front()["featureName"];
    const std::string text = body.dump();
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
    evbuffer *reply = evbuffer_new();
    evbuffer_add(reply, text.data(), text.size());
    evhttp_send_reply(req, 200, nullptr, reply);
    evbuffer_free(reply);
}
