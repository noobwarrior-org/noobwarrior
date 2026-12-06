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
// Which engine a game runs on. EngineEra pins an era (463, 574, ...); otherwise EngineDate, or the
// place's Updated date when that's empty, picks the oldest engine built on or after it.
static const char *migration_v28 = R"***(
ALTER TABLE "Universe" ADD "EngineDate" INTEGER;
ALTER TABLE "Universe" ADD "EngineEra" INTEGER;
ALTER TABLE "Asset" ADD "EngineDate" INTEGER;
ALTER TABLE "Asset" ADD "EngineEra" INTEGER;
)***";
