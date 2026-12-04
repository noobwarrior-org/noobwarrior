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
// File: CatalogHandler.cpp
// Started by: Hattozo
// Started on: 12/3/2026
// Description: The app's catalog and avatar inventory, built from the wearable
//              assets in the mounted databases. Everything is free and owned,
//              like the rest of the emulator.
#include <NoobWarrior/HttpServer/Emulator/CatalogHandler.h>
#include <NoobWarrior/EmuDb/EmuDb.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/NoobWarrior.h>

#include <event2/buffer.h>
#include <event2/http.h>
#include <event2/keyvalq_struct.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdlib>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace NoobWarrior;

namespace {

const std::vector<int64_t> kWearableTypes = {2,  8,  11, 12, 17, 18, 19, 27, 28, 29, 30, 31, 41, 42, 43, 44, 45, 46, 47,
                                             48, 49, 50, 51, 52, 53, 54, 55, 56, 61, 64, 65, 66, 67, 68, 69, 70, 71, 72,
                                             76, 77, 78, 79};

struct Item {
    int64_t id = 0;
    std::string name, description, creatorName;
    int type = 0;
    int64_t creatorId = 0;
    bool groupCreator = false;
};

using Params = std::vector<std::pair<std::string, std::string>>;

Params QueryParams(evhttp_request *req) {
    Params out;
    const char *query = evhttp_uri_get_query(evhttp_request_get_evhttp_uri(req));
    evkeyvalq params {};
    if (query == nullptr || evhttp_parse_query_str(query, &params) != 0)
        return out;
    for (evkeyval *kv = params.tqh_first; kv != nullptr; kv = kv->next.tqe_next)
        out.emplace_back(kv->key, kv->value);
    evhttp_clear_headers(&params);
    return out;
}

std::string Param(const Params &params, const std::string &key) {
    for (const auto &[k, v] : params)
        if (k == key)
            return v;
    return {};
}

std::string JoinInts(const std::vector<int64_t> &values) {
    std::string out;
    for (int64_t v : values)
        out += (out.empty() ? "" : ",") + std::to_string(v);
    return out;
}

std::vector<Item> FindItems(Core *core, const std::vector<int64_t> &types, const std::vector<int64_t> &ids,
                            const std::string &keyword) {
    std::vector<Item> items;
    std::set<int64_t> seen;
    std::string escaped;
    for (char c : keyword) {
        if (c == '%' || c == '_' || c == '\\')
            escaped += '\\';
        escaped += c;
    }
    std::string sql = "SELECT a.Id, a.Name, a.Description, a.Type, a.UserId, a.GroupId, u.Name FROM Asset a "
                      "LEFT JOIN User u ON u.Id = a.UserId WHERE ";
    sql += ids.empty() ? "a.Type IN (" + JoinInts(types) + ")" : "a.Id IN (" + JoinInts(ids) + ")";
    if (!keyword.empty())
        sql += " AND a.Name LIKE ? ESCAPE '\\'";
    sql += " ORDER BY a.Id DESC;";
    for (EmuDb *db : core->GetEmuDbManager()->GetMountedDatabases()) {
        Statement stmt = db->PrepareStatement(sql);
        if (stmt.Fail())
            continue;
        if (!keyword.empty())
            stmt.Bind(1, "%" + escaped + "%");
        while (stmt.Step() == SQLITE_ROW) {
            Item item;
            item.id = stmt.GetInt64FromColumnIndex(0);
            if (!seen.insert(item.id).second)
                continue;
            item.name = stmt.GetStringFromColumnIndex(1);
            item.description = stmt.IsColumnIndexNull(2) ? "" : stmt.GetStringFromColumnIndex(2);
            item.type = stmt.GetIntFromColumnIndex(3);
            const int64_t groupId = stmt.IsColumnIndexNull(5) ? 0 : stmt.GetInt64FromColumnIndex(5);
            item.groupCreator = groupId != 0;
            item.creatorId = item.groupCreator ? groupId : (stmt.IsColumnIndexNull(4) ? 1 : stmt.GetInt64FromColumnIndex(4));
            item.creatorName = stmt.IsColumnIndexNull(6) ? "Roblox" : stmt.GetStringFromColumnIndex(6);
            items.push_back(std::move(item));
        }
    }
    return items;
}

nlohmann::json ItemJson(const Item &item) {
    return {
        {"id", item.id},
        {"itemType", "Asset"},
        {"assetType", item.type},
        {"name", item.name},
        {"description", item.description},
        {"productId", item.id},
        {"creatorType", item.groupCreator ? "Group" : "User"},
        {"creatorTargetId", item.creatorId},
        {"creatorName", item.creatorName},
        {"creatorHasVerifiedBadge", false},
        {"price", 0},
        {"priceStatus", "Free"},
        {"favoriteCount", 0},
        {"isOffSale", false},
        {"hasResellers", false},
        {"saleLocationType", "NotApplicable"},
        {"itemRestrictions", nlohmann::json::array()},
        {"itemStatus", nlohmann::json::array()},
    };
}

// Cursors are offsets into the result list.
std::pair<size_t, size_t> Page(size_t total, const std::string &cursor, int limit) {
    const size_t start = std::min(total, static_cast<size_t>(std::strtoull(cursor.c_str(), nullptr, 10)));
    return {start, std::min(total, start + static_cast<size_t>(std::clamp(limit, 1, 120)))};
}

nlohmann::json AvatarInventory(Core *core, const Params &params) {
    std::vector<int64_t> types;
    bool askedForCategories = false;
    for (size_t i = 0;; i++) {
        const std::string prefix = "itemCategories[" + std::to_string(i) + "].";
        const std::string itemType = Param(params, prefix + "itemType");
        if (itemType.empty())
            break;
        askedForCategories = true;
        if (itemType == "asset" || itemType == "Asset" || itemType == "1")
            types.push_back(std::atoll(Param(params, prefix + "itemSubType").c_str()));
    }
    if (!askedForCategories)
        types = kWearableTypes;

    const std::vector<Item> items = types.empty() ? std::vector<Item> {} : FindItems(core, types, {}, "");
    const int limit = std::atoi(Param(params, "pageLimit").c_str());
    const auto [start, end] = Page(items.size(), Param(params, "pageToken"), limit > 0 ? limit : 25);
    nlohmann::json list = nlohmann::json::array();
    for (size_t i = start; i < end; i++)
        list.push_back({
            {"itemId", items[i].id},
            {"itemName", items[i].name},
            {"itemCategory", {{"itemType", 1}, {"itemSubType", items[i].type}}},
            {"availabilityStatus", "Available"},
        });
    nlohmann::json body {{"avatarInventoryItems", list}};
    if (end < items.size())
        body["nextPageToken"] = std::to_string(end);
    return body;
}

nlohmann::json Search(Core *core, const Params &params) {
    std::vector<int64_t> types;
    for (const auto &[k, v] : params)
        if (k == "assetTypeIds" || k == "assetTypeIds[]")
            types.push_back(std::atoll(v.c_str()));
    if (types.empty())
        types = kWearableTypes;

    const std::vector<Item> items = FindItems(core, types, {}, Param(params, "keyword"));
    const int limit = std::atoi(Param(params, "limit").c_str());
    const auto [start, end] = Page(items.size(), Param(params, "cursor"), limit > 0 ? limit : 30);
    nlohmann::json list = nlohmann::json::array();
    for (size_t i = start; i < end; i++)
        list.push_back(ItemJson(items[i]));
    return {
        {"keyword", Param(params, "keyword")},
        {"previousPageCursor", nullptr},
        {"nextPageCursor", end < items.size() ? nlohmann::json(std::to_string(end)) : nlohmann::json(nullptr)},
        {"data", list},
    };
}

nlohmann::json ItemDetails(Core *core, evhttp_request *req) {
    std::string raw;
    if (evbuffer *in = evhttp_request_get_input_buffer(req)) {
        raw.resize(evbuffer_get_length(in));
        evbuffer_copyout(in, raw.data(), raw.size());
    }
    std::vector<int64_t> ids;
    const nlohmann::json request = nlohmann::json::parse(raw, nullptr, false);
    if (request.is_object() && request.contains("items") && request["items"].is_array())
        for (const nlohmann::json &entry : request["items"]) {
            const nlohmann::json type = entry.value("itemType", nlohmann::json("Asset"));
            if ((type == "Asset" || type == 1) && entry.contains("id") && entry["id"].is_number_integer())
                ids.push_back(entry["id"].get<int64_t>());
        }
    nlohmann::json list = nlohmann::json::array();
    if (!ids.empty())
        for (const Item &item : FindItems(core, {}, ids, ""))
            list.push_back(ItemJson(item));
    return {{"data", list}};
}

}

void CatalogHandler::OnRequest(evhttp_request *req, void *) {
    std::string path = evhttp_uri_get_path(evhttp_request_get_evhttp_uri(req));
    path.erase(0, std::max<size_t>(path.find_first_not_of('/'), 1) - 1);
    const Params params = QueryParams(req);

    nlohmann::json body = nlohmann::json::object();
    if (path == "/v1/avatar-inventory")
        body = AvatarInventory(mCore, params);
    else if (path == "/v2/search/items/details")
        body = Search(mCore, params);
    else if (path == "/v1/catalog/items/details")
        body = ItemDetails(mCore, req);
    else if (path == "/v1/catalog/sponsored-items")
        body = {{"data", nlohmann::json::array()}};

    const std::string text = body.dump();
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
    evbuffer *reply = evbuffer_new();
    evbuffer_add(reply, text.data(), text.size());
    evhttp_send_reply(req, 200, nullptr, reply);
    evbuffer_free(reply);
}
