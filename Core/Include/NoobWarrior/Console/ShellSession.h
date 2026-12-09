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
// File: ShellSession.h
// Started by: Hattozo
// Started on: 12/9/2026
// Description: A console that stays open between lines.
#pragma once
#include <NoobWarrior/Console/Console.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>

namespace NoobWarrior {
class Core;

class ShellSession {
public:
    ShellSession(Core* core, std::optional<int64_t> userId = std::nullopt);
    ~ShellSession();

    std::tuple<bool, std::string> Run(const std::string &command);

    bool InMode() const;
    bool IsRunning() const;
    void Close();

    const std::string& GetError() const;
private:
    void RefreshUser();

    Core* mCore;
    std::optional<int64_t> mUserId;
    std::string mError;
    bool mClosed { false };
    std::ostringstream mOutput;
    std::unique_ptr<Console> mConsole;
};
}
