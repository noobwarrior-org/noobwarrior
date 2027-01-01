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
// File: LanDiscovery.h
// Started by: Hattozo
// Started on: 12/31/2026
// Description: Discovers direct noobWarrior server emulators on the local network via UDP beacons.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace NoobWarrior {
class Core;

class LanDiscovery {
public:
    static constexpr uint16_t kBeaconPort = 53649;

    struct Entry {
        std::string Name;
        std::string Address;
        std::string InstanceId;
        uint16_t Port { 0 };
        std::vector<int64_t> Places;
    };

    explicit LanDiscovery(Core *core);
    ~LanDiscovery();

    std::vector<Entry> Servers() const;

private:
    struct State;
    std::unique_ptr<State> mState;
};
} // namespace NoobWarrior
