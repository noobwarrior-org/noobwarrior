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
// File: OmniRecHandler.h
// Started by: Hattozo
// Started on: 6/6/2026
// Description:
#pragma once
#include <NoobWarrior/HttpServer/Base/Handler.h>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace NoobWarrior {
class Core;

// A game the app can show: the card it reads from contentMetadata or search results, and the
// row it belongs in on the home feed (empty for this emulator's own games).
struct AppGame {
    nlohmann::json Card;
    std::string Row;
};
std::vector<AppGame> ListAppGames(Core *core);

struct GameCreator {
    int64_t Id;
    std::string Name;
    std::string Type;
};
GameCreator ResolveGameCreator(Core *core, int64_t universeId);
std::map<int64_t, int64_t> CountPlayersByUniverse(Core *core);

class OmniRecHandler : public Handler {
public:
    OmniRecHandler();
    void OnRequest(evhttp_request *req, void *userdata) override;
};
}
