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
// File: main.cpp
// Started by: Hattozo
// Started on: 1/1/2027
// Description: Computes the trusted executable-code digest for installed engine folders.
#include <NoobWarrior/Engine.h>

#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

using namespace NoobWarrior;

namespace {

const char *OsName(EngineOs os) {
    switch (os) {
    case EngineOs::Windows: return "Windows";
    case EngineOs::Mac: return "Mac";
    case EngineOs::Linux: return "Linux";
    case EngineOs::Android: return "Android";
    case EngineOs::Ios: return "Ios";
    case EngineOs::Web: return "Web";
    }
    return "Windows";
}

const char *ArchName(EngineArchitecture arch) {
    switch (arch) {
    case EngineArchitecture::x86: return "x86";
    case EngineArchitecture::x86_64: return "x86_64";
    case EngineArchitecture::arm64: return "arm64";
    case EngineArchitecture::wasm32: return "wasm32";
    }
    return "x86";
}

void PrintUsage(const char *program) {
    std::cerr << "Usage: " << program << " <engine-folder> [more-engine-folders...]\n"
              << "\n"
              << "Computes the SHA-256 digest of an engine's executable code and prints the\n"
              << "supported-engine table entry to paste into Core/Source/Engine.cpp.\n";
}

} // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        PrintUsage(argv[0]);
        return 1;
    }

    bool hadError = false;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (argument == "-h" || argument == "--help") {
            PrintUsage(argv[0]);
            return 0;
        }

        const std::filesystem::path dir(argument);
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec) || ec) {
            std::cerr << argument << ": not a folder\n";
            hadError = true;
            continue;
        }

        std::optional<Engine> engine = InspectEngineDirectory(dir);
        if (!engine.has_value()) {
            std::cerr << argument << ": no Roblox engine executable found\n";
            hadError = true;
            continue;
        }

        std::string error;
        const std::optional<std::string> digest = ComputeEngineCodeDigest(dir, error);
        if (!digest.has_value()) {
            std::cerr << argument << ": " << error << "\n";
            hadError = true;
            continue;
        }

        std::cout << argument << "\n"
                  << "  " << EngineSideAsString(engine->Side)
                  << " / " << OsName(engine->Os)
                  << " / " << ArchName(engine->Architecture)
                  << " / " << engine->Version << "\n"
                  << "  digest: " << *digest << "\n"
                  << "  table: { EngineSide::" << EngineSideAsString(engine->Side)
                  << ", EngineOs::" << OsName(engine->Os)
                  << ", EngineArchitecture::" << ArchName(engine->Architecture)
                  << ", \"" << engine->Version << "\", \"" << *digest << "\" },\n";
        if (const char *trusted = FindSupportedEngineCodeDigest(*engine))
            std::cout << "  trusted table: " << (std::string(trusted) == *digest ? "matches" : "differs") << "\n";
    }
    return hadError ? 1 : 0;
}
