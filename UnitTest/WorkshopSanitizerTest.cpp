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
// File: WorkshopSanitizerTest.cpp
// Started by: Hattozo
// Started on: 12/13/2026
// Description: Private data is gone from a sanitized copy, down to the file's bytes, and game content stays.
#include <NoobWarrior/EmuDb/EmuDb.h>
#include <NoobWarrior/EmuDb/WorkshopSanitizer.h>

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>

using namespace NoobWarrior;

TEST(WorkshopSanitizer, ExportStripsPrivateData) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path source = std::filesystem::temp_directory_path() / std::format("nw-sanitize-src-{}.nwdb", stamp);
    const std::filesystem::path copy = std::filesystem::temp_directory_path() / std::format("nw-sanitize-out-{}.nwdb", stamp);
    {
        EmuDb db(source.string(), true);
        ASSERT_FALSE(db.Fail());
        ASSERT_TRUE(db.ExecStatement("INSERT INTO User (Id, Name, Email, PasswordHash, PasswordSalt, Rank) VALUES "
                                     "(7, 'keepme', 'leak@example.com', 'LEAKED-HASH', 'LEAKED-SALT', 255);"));
        ASSERT_TRUE(db.ExecStatement("INSERT INTO LoginSession (Token, UserId, Ip) VALUES ('LEAKED-TOKEN', 7, '198.51.100.9');"));
        ASSERT_TRUE(db.ExecStatement("INSERT INTO UserMessage (FromUserId, ToUserId, Subject, Body) VALUES (7, 7, 's', 'LEAKED-DM');"));
        ASSERT_TRUE(db.ExecStatement("INSERT INTO Asset (Id, Name, Type) VALUES (1818, 'KeptPlace', 9);"));
    }

    const WorkshopSanitizer::Result result = WorkshopSanitizer::Export(source, copy);
    ASSERT_TRUE(result.Ok) << result.Error;
    EXPECT_FALSE(result.Removed.empty());
    EXPECT_EQ(result.Sha256.size(), 64u);

    std::ifstream in(copy, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    for (const char *secret : { "leak@example.com", "LEAKED-HASH", "LEAKED-SALT", "LEAKED-TOKEN", "198.51.100.9", "LEAKED-DM" })
        EXPECT_EQ(bytes.find(secret), std::string::npos) << secret;
    EXPECT_NE(bytes.find("KeptPlace"), std::string::npos);
    EXPECT_NE(bytes.find("keepme"), std::string::npos);

    std::ifstream original(source, std::ios::binary);
    const std::string originalBytes((std::istreambuf_iterator<char>(original)), std::istreambuf_iterator<char>());
    EXPECT_NE(originalBytes.find("LEAKED-HASH"), std::string::npos);

    std::error_code ec;
    std::filesystem::remove(source, ec);
    std::filesystem::remove(copy, ec);
}
