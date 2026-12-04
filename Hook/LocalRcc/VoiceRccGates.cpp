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
// File: VoiceRccGates.cpp
// Started by: Hattozo
// Started on: 12/1/2026
// Description: Turns on VoiceChatService's VoiceChatEnabledFor{Universe,Place}OnRcc for a
//              Team Test server. Players start voice only when these replicate as true.

#include <windows.h>
#include <intrin.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <utility>

#include <MinHook.h>

#include "LocalRccShared.h"
#include "VoiceCoreClient.h"
#include "VoiceRccGates.h"

using LocalRccShared::Log;
using LocalRccShared::ScanAny;

namespace {
// ConfigureWithoutRun copies two settings bytes into VoiceChatService, but Studio's Team
// Test launch leaves them false. A run-mode gate checked just before the copy also refuses
// Studio, so it is overridden for that one call site.
struct Profile {
    const char *Name;
    const char *ConfigurePattern;
    int SettingsArgument;
    size_t UniverseOffset;
    size_t PlaceOffset;
    const char *GatePattern;
    ptrdiff_t GatePatternOffset;
    uintptr_t GateReturnRva;
    uintptr_t GateRva; // used instead of GatePattern when set
};

constexpr Profile kStudio719 {
    "0.719",
    "48 89 5C 24 08 48 89 6C 24 10 56 57 41 54 41 56 41 57 48 83 EC 60 4C 8B FA 4C 8B F1 45 33 E4 44 89 A4 24 A0 00 00 00 E8 ? ? ? ? 48 8B D8",
    1, 0x110, 0x111,
    "49 8B 06 48 85 C0 74 09 80 B8 F1 01 00 00 00 75 09 E8 7A C4 2D FC 84 C0 75 04 B0 01 EB 17 48 8B CE E8 3A 1D B4 01 48 85 C0 74 0A 83 B8 A8 09 00 00 02 0F 94 C0",
    0x110, 0x02592077, 0,
};

// Same ConfigureWithoutRun and settings layout as 0.719; the gate moved and no longer matches the pattern.
constexpr Profile kStudio749 {
    "0.749",
    kStudio719.ConfigurePattern,
    1, 0x110, 0x111,
    nullptr,
    0, 0x0845728a, 0x068d71a0,
};

constexpr Profile kStudio574 {
    "0.574",
    "48 8B C4 48 89 58 08 48 89 50 10 55 56 57 41 54 41 55 41 56 41 57 48 8D A8 C8 FC FF FF 48 81 EC 00 04 00 00 0F 29 70 B8 49 8B F8 48 8B F2 45 33 FF 44 89 BD 58 03 00 00 48 8B 0A 44 38 B9 39 03",
    2, 0x103, 0x104,
    "40 53 48 83 EC 20 48 8B D9 E8 ? ? ? ? 84 C0 75 08 B0 01 48 83 C4 20 5B C3 48 8B CB E8 ? ? ? ? 48 85 C0 74 10 83 B8 60 07 00 00 02 0F 94",
    0, 0x01288ce0, 0,
};

using configure_fn = __int64 (*)(void *, void *, void *);
using gate_fn = uint8_t (*)(void *);

const Profile *gProfile = nullptr;
void *gConfigure = nullptr;
configure_fn gOrigConfigure = nullptr;
void *gGate = nullptr;
gate_fn gOrigGate = nullptr;
std::atomic_bool gEnabled {true};

__int64 ConfigureHook(void *first, void *second, void *third) {
    auto *settings = static_cast<uint8_t *>(gProfile->SettingsArgument == 1 ? second : third);
    if (settings) {
        VoiceCoreClient::UniverseVoiceSettings policy;
        if (const auto fetched = VoiceCoreClient::FetchUniverseVoiceSettings())
            policy = *fetched;
        else
            Log("voice", "Could not fetch the universe voice setting from Core; keeping voice enabled");

        Log("voice", "ConfigureWithoutRun RCC voice settings: universe=%u->%u place=%u->%u",
            settings[gProfile->UniverseOffset], static_cast<unsigned>(policy.UniverseEnabled),
            settings[gProfile->PlaceOffset], static_cast<unsigned>(policy.PlaceEnabled));
        settings[gProfile->UniverseOffset] = policy.UniverseEnabled ? 1 : 0;
        settings[gProfile->PlaceOffset] = policy.PlaceEnabled ? 1 : 0;
        gEnabled.store(policy.UniverseEnabled && policy.PlaceEnabled);
    }
    return gOrigConfigure(first, second, third);
}

uint8_t GateHook(void *context) {
    const auto returnAddress = reinterpret_cast<uintptr_t>(_ReturnAddress());
    const auto imageBase = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const uint8_t original = gOrigGate(context);
    if (returnAddress - imageBase != gProfile->GateReturnRva)
        return original;
    const uint8_t configured = gEnabled.load() ? 1 : 0;
    Log("voice", "ConfigureWithoutRun voice context gate: original=%u configured=%u", original, configured);
    return configured;
}

template <typename Fn>
bool Hook(const char *label, void *target, Fn detour, Fn &original) {
    const MH_STATUS status = MH_CreateHook(target, reinterpret_cast<LPVOID>(detour),
                                           reinterpret_cast<LPVOID *>(&original));
    if (status != MH_OK) {
        Log("voice", "MH_CreateHook(%s) failed: %d", label, static_cast<int>(status));
        original = nullptr;
        return false;
    }
    Log("voice", "Hooked %s @ %p", label, target);
    return true;
}
}

bool VoiceRccGates::Install(Studio studio) {
    gProfile = studio == Studio::V749 ? &kStudio749 : studio == Studio::V719 ? &kStudio719 : &kStudio574;

    gConfigure = ScanAny("voice.configureWithoutRun", {gProfile->ConfigurePattern});
    if (!gConfigure || !Hook("voice.configureWithoutRun", gConfigure, &ConfigureHook, gOrigConfigure)) {
        Log("main", "Could not enable the %s VoiceChatService RCC settings", gProfile->Name);
        gConfigure = nullptr;
        return false;
    }

    if (gProfile->GateRva) {
        gGate = reinterpret_cast<uint8_t *>(GetModuleHandleW(nullptr)) + gProfile->GateRva;
    } else {
        auto *gateMatch = static_cast<uint8_t *>(ScanAny("voice.contextGate", {gProfile->GatePattern}));
        gGate = gateMatch ? gateMatch - gProfile->GatePatternOffset : nullptr;
    }
    if (!gGate || !Hook("voice.contextGate", gGate, &GateHook, gOrigGate)) {
        Log("main", "Could not override the %s ConfigureWithoutRun voice context gate", gProfile->Name);
        gGate = nullptr;
    }
    return true;
}

void VoiceRccGates::Remove() {
    const std::pair<const char *, void *> hooks[] = {
        {"voice.contextGate", gGate},
        {"voice.configureWithoutRun", gConfigure},
    };
    for (const auto &[label, address] : hooks) {
        if (!address)
            continue;
        const MH_STATUS disabled = MH_DisableHook(address);
        if (disabled != MH_OK && disabled != MH_ERROR_DISABLED && disabled != MH_ERROR_NOT_CREATED)
            Log("main", "DisableHook(%s) during rollback failed: %d", label, static_cast<int>(disabled));
        const MH_STATUS removed = MH_RemoveHook(address);
        if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED)
            Log("main", "RemoveHook(%s) during rollback failed: %d", label, static_cast<int>(removed));
    }
    gGate = nullptr;
    gConfigure = nullptr;
}
