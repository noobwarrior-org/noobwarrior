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
// File: PluginPermissionTest.cpp
// Started by: Hattozo
// Started on: 12/17/2026
// Description: Parsing of the permissions plugins declare in their manifest
#include <NoobWarrior/Plugin.h>
#include <NoobWarrior/Permission.h>

#include <gtest/gtest.h>

using namespace NoobWarrior;

namespace {
std::vector<Permission> Parse(const std::string &expression, std::vector<std::string> *unknown = nullptr) {
    sol::state lua;
    sol::protected_function_result result = lua.safe_script("return " + expression);
    EXPECT_TRUE(result.valid());
    return Plugin::ParseDeclaredPermissions(result.get<sol::object>(), unknown);
}
}

TEST(PluginPermission, NamesRoundTrip) {
    for (size_t i = 0; i < kPermissions.size(); i++) {
        const PermissionInfo &info = kPermissions[i];
        EXPECT_EQ(static_cast<size_t>(info.Value), i) << info.Name;
        EXPECT_EQ(PermissionFromName(info.Name), info.Value);
        EXPECT_EQ(GetPermissionInfo(info.Value).Name, info.Name);
    }
    EXPECT_EQ(static_cast<size_t>(Permission::AudioRecord) + 1, kPermissions.size());
    EXPECT_FALSE(PermissionFromName("database").has_value());
}

TEST(PluginPermission, ParsesDeclaredNamesInOrder) {
    std::vector<std::string> unknown;
    auto perms = Parse(R"({ "NetServer", "Database", "NetServer" })", &unknown);
    EXPECT_EQ(perms, (std::vector<Permission> { Permission::NetServer, Permission::Database }));
    EXPECT_TRUE(unknown.empty());
}

TEST(PluginPermission, ReportsUnknownEntries) {
    std::vector<std::string> unknown;
    auto perms = Parse(R"({ "Registry", "AccessDbUrl", 5 })", &unknown);
    EXPECT_EQ(perms, (std::vector<Permission> { Permission::Registry }));
    ASSERT_EQ(unknown.size(), 2u);
    EXPECT_EQ(unknown[0], "AccessDbUrl");
    EXPECT_EQ(unknown[1], "<number at index 3>");
}

TEST(PluginPermission, MissingOrMalformedDeclaresNothing) {
    EXPECT_TRUE(Parse("nil").empty());
    EXPECT_TRUE(Parse("{}").empty());
    EXPECT_TRUE(Parse(R"("NetServer")").empty());
}
