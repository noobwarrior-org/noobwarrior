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
// File: Startup.h
// Started by: Hattozo
// Started on: 12/2/2026
// Description: Drives the Android client's Java-side startup sequence.
#pragma once

#include <string>

namespace NoobWarrior::Android {

class ElfImage;

struct StartupOptions {
    std::string baseUrl = "https://www.roblox.com/";
    std::string apiBaseUrl = "https://apis.roblox.com/";
    std::string clientSettingsJson = "{\"applicationSettings\":{}}";
    std::string userAgent = "Mozilla/5.0 (Linux; Android 14) RobloxApp/2.748.1527 (GlobalDist; GooglePlayStore)";
    std::string appVersion = "2.748.1527";
    std::string osRelease = "14";
    int sdkVersion = 34;
    int width = 1280;
    int height = 720;
};

void RegisterPlatformJava(const StartupOptions &options);
void RunStartup(ElfImage &image, const StartupOptions &options);
void NotifySurfaceResized(int width, int height);

}
