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
// File: VoiceCoreClient.h
// Started by: Hattozo
// Started on: 12/1/2026
// Description: Voice policy and TURN credentials fetched from the host's Core emulator.

#pragma once

#include <optional>
#include <string>
#include <vector>

namespace VoiceCoreClient {
struct UniverseVoiceSettings {
    bool UniverseEnabled = true;
    bool PlaceEnabled = true;
};

struct TurnCredentials {
    std::vector<std::string> Uris;
    std::string Username;
    std::string Password;
    int TtlSeconds = 3600;
};

std::optional<UniverseVoiceSettings> FetchUniverseVoiceSettings();

// Falls back to a LAN TURN address: Player has no option for loopback ICE.
std::optional<TurnCredentials> ResolveTurnCredentials();
}
