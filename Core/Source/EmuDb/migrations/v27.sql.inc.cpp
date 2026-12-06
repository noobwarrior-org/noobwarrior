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
// InvitedBy, CreatedBy and UsedBy are plain columns, not foreign keys: EmuDb::DeleteItem follows foreign
// keys, so deleting one account would also delete everybody it invited.
static const char *migration_v27 = R"***(
CREATE TABLE IF NOT EXISTS "InviteKey" (
    "Code"       TEXT PRIMARY KEY,
    "CreatedBy"  INTEGER,
    "CreatedAt"  INTEGER NOT NULL DEFAULT (unixepoch()),
    "ExpiresAt"  INTEGER,
    "UsedBy"     INTEGER,
    "UsedAt"     INTEGER,
    "Note"       TEXT NOT NULL DEFAULT ''
);
CREATE INDEX IF NOT EXISTS "InviteKey_CreatedBy" ON "InviteKey"("CreatedBy");
ALTER TABLE "User" ADD "InvitedBy" INTEGER;
ALTER TABLE "User" ADD "CanInvite" INTEGER NOT NULL DEFAULT 1;
)***";
