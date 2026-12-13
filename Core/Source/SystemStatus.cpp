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
// File: SystemStatus.cpp
// Started by: Hattozo
// Started on: 12/12/2026
// Description: How busy the machine and this process are, for the control panel's Overview.
#include <NoobWarrior/SystemStatus.h>

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#include <psapi.h>
#else
#include <unistd.h>
#endif

using namespace NoobWarrior;

static const auto sProcessStart = std::chrono::steady_clock::now();

#if defined(__linux__)
static std::optional<uint64_t> MemInfoKb(const std::string &field) {
    std::ifstream file("/proc/meminfo");
    std::string line;
    while (std::getline(file, line)) {
        if (line.rfind(field + ":", 0) == 0) {
            std::istringstream values(line.substr(field.size() + 1));
            uint64_t kb = 0;
            if (values >> kb)
                return kb * 1024;
        }
    }
    return std::nullopt;
}
#endif

SystemStatus NoobWarrior::GetSystemStatus(const std::filesystem::path &diskPath) {
    SystemStatus status;
    status.UptimeSeconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - sProcessStart).count();
    status.CpuCount = std::thread::hardware_concurrency();

#if !defined(_WIN32)
    double loads[3] {};
    if (getloadavg(loads, 3) == 3) {
        status.Load1 = loads[0];
        status.Load5 = loads[1];
        status.Load15 = loads[2];
    }
#endif

#if defined(__linux__)
    {
        std::ifstream statm("/proc/self/statm");
        uint64_t pages = 0, residentPages = 0;
        if (statm >> pages >> residentPages)
            status.ProcessMemoryBytes = residentPages * static_cast<uint64_t>(sysconf(_SC_PAGESIZE));
    }
    status.SystemMemoryTotal = MemInfoKb("MemTotal");
    status.SystemMemoryAvailable = MemInfoKb("MemAvailable");
#elif defined(_WIN32)
    PROCESS_MEMORY_COUNTERS counters {};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)))
        status.ProcessMemoryBytes = counters.WorkingSetSize;
    MEMORYSTATUSEX memory {};
    memory.dwLength = sizeof(memory);
    if (GlobalMemoryStatusEx(&memory)) {
        status.SystemMemoryTotal = memory.ullTotalPhys;
        status.SystemMemoryAvailable = memory.ullAvailPhys;
    }
#endif

    std::error_code ec;
    std::filesystem::space_info space = std::filesystem::space(diskPath, ec);
    if (!ec) {
        status.DiskTotal = space.capacity;
        status.DiskAvailable = space.available;
    }
    return status;
}
