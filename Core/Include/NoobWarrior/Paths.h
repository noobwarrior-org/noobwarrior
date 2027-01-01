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
// File: Paths.h
// Started by: Hattozo
// Started on: 2/16/2026
// Description:
#pragma once
#define NW_PATH_DATABASES "databases"
#define NW_PATH_PLUGINS "plugins"
#define NW_PATH_PRIVILEGED_PLUGINS "priv-plugins"
#define NW_PATH_PLUGINDATA "data"

#define NW_PATH_ENGINES "engines"

#define NW_PATH_CACHE "cache"
#define NW_PATH_CACHE_DOWNLOADS NW_PATH_CACHE / "downloads"
#define NW_PATH_CACHE_DOWNLOADS_ENGINES NW_PATH_CACHE_DOWNLOADS / "engines"

#define NW_PATH_LOGS "logs"
#define NW_PATH_LOGS_HOOK NW_PATH_LOGS / "hook"

#define NW_PATH_SSL "ssl"

#define NW_PATH_WINE "wine"
#define NW_PATH_WINE_ROOT NW_PATH_WINE / "root"
#define NW_PATH_WINE_PREFIX NW_PATH_WINE / "prefix"