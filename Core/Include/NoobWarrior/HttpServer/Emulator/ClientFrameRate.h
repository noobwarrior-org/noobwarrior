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
// File: ClientFrameRate.h
// Started by: Hattozo
// Started on: 12/3/2026
// Description: Applies the client.max_fps setting to a served client settings
//              frame. Every client generation honours DFIntTaskSchedulerTargetFps,
//              including old desktop builds with no in-game frame rate option;
//              newer builds also clamp it to 240 unless
//              FFlagTaskSchedulerLimitTargetFpsTo2402 is off.
#pragma once

#include <NoobWarrior/NoobWarrior.h>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>

namespace NoobWarrior {

// 0 leaves the client's own limit alone; a negative value means unlimited.
inline int64_t ConfiguredMaxFps(Core *core) {
    if (core == nullptr || core->GetRegistry() == nullptr)
        return 0;
    Registry *reg = core->GetRegistry();
    if (std::optional<int64_t> wide = reg->GetKeyValue<int64_t>("client.max_fps"); wide.has_value())
        return *wide;
    if (std::optional<int> narrow = reg->GetKeyValue<int>("client.max_fps"); narrow.has_value())
        return *narrow;
    return 0;
}

inline void ApplyFrameRateOverride(Core *core, nlohmann::json &settings) {
    const int64_t maxFps = ConfiguredMaxFps(core);
    if (maxFps == 0 || !settings.is_object() || !settings.contains("applicationSettings"))
        return;
    nlohmann::json &flags = settings["applicationSettings"];
    if (!flags.is_object())
        return;
    const int64_t target = maxFps < 0 ? 9999 : maxFps;
    flags["DFIntTaskSchedulerTargetFps"] = std::to_string(target);
    flags["FFlagTaskSchedulerLimitTargetFpsTo2402"] = target > 240 ? "False" : "True";
}

}
