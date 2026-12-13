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
// File: WorkshopSanitizer.h
// Started by: Hattozo
// Started on: 12/13/2026
// Description: Removes private data (passwords, emails, sessions, messages) from a database before it's shared.
#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace NoobWarrior::WorkshopSanitizer {
struct Result {
    bool Ok { false };
    std::string Error;
    std::vector<std::string> Removed; // human-readable, e.g. "12 login sessions"
    std::string Sha256;               // of the finished file
};

// Strips a database file in place on its own connection. Only use it on a file nothing else has open.
// Safe to call from any thread.
Result StripInPlace(const std::filesystem::path &file);

// Snapshots source through SQLite's backup API (consistent even while it's mounted), then strips the copy.
Result Export(const std::filesystem::path &source, const std::filesystem::path &destination);
}
