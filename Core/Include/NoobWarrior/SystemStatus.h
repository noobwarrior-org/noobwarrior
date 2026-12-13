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
// File: SystemStatus.h
// Started by: Hattozo
// Started on: 12/12/2026
// Description: How busy the machine and this process are, for the control panel's Overview.
#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>

namespace NoobWarrior {
struct SystemStatus {
    int64_t UptimeSeconds {0};
    unsigned CpuCount {0};
    std::optional<double> Load1, Load5, Load15;
    std::optional<uint64_t> ProcessMemoryBytes;
    std::optional<uint64_t> SystemMemoryTotal, SystemMemoryAvailable;
    std::optional<uint64_t> DiskTotal, DiskAvailable;
};

// diskPath is the folder whose drive is measured, normally the user data directory.
SystemStatus GetSystemStatus(const std::filesystem::path &diskPath);
}
