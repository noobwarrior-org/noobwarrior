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
// File: OmniSearchHandler.cpp
// Started by: Hattozo
// Started on: 12/3/2026
// Description: The app's game search, over the same games the home feed shows (ours and the
//              primary server's). Each game is its own result group with one entry, which is how
//              the app reads them.
#include <NoobWarrior/HttpServer/Emulator/OmniSearchHandler.h>
#include <NoobWarrior/HttpServer/Emulator/OmniRecHandler.h>

#include <event2/buffer.h>
#include <event2/http.h>
#include <event2/keyvalq_struct.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <string>

using namespace NoobWarrior;

namespace {
std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}
}

void OmniSearchHandler::OnRequest(evhttp_request *req, void *) {
    std::string query, vertical;
    evkeyvalq params;
    if (ParseQuery(evhttp_request_get_uri(req), &params) == 0) {
        // The game search sends SearchQuery, the user search searchQuery.
        for (const char *key : {"searchQuery", "SearchQuery"})
            if (const char *q = evhttp_find_header(&params, key))
                query = Lower(q);
        for (const char *key : {"verticalType", "VerticalType"})
            if (const char *v = evhttp_find_header(&params, key))
                vertical = Lower(v);
        evhttp_clear_headers(&params);
    }

    nlohmann::json results = nlohmann::json::array();
    if (vertical.empty() || vertical == "game") {
        for (AppGame &game : ListAppGames(mCore)) {
            const std::string name = Lower(game.Card.value("name", ""));
            const std::string creator = Lower(game.Card.value("creatorName", ""));
            if (!query.empty() && name.find(query) == std::string::npos && creator.find(query) == std::string::npos)
                continue;
            game.Card["contentType"] = "Game";
            game.Card["contentId"] = game.Card["universeId"];
            game.Card["emphasis"] = false;
            results.push_back({
                {"contentGroupType", "Game"},
                {"contents", nlohmann::json::array({std::move(game.Card)})},
                {"topicId", "games"},
            });
        }
    }

    const nlohmann::json body {
        {"searchResults", std::move(results)},
        {"nextPageToken", ""},
        {"filters", nullptr},
        {"sorts", nullptr},
    };
    const std::string text = body.dump();
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
    evbuffer *buf = evbuffer_new();
    evbuffer_add(buf, text.data(), text.size());
    evhttp_send_reply(req, HTTP_OK, nullptr, buf);
    evbuffer_free(buf);
}
