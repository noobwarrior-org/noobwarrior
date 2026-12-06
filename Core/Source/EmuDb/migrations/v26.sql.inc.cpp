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
static const char *migration_v26 = R"***(
ALTER TABLE "User" ADD "EmailVerified" INTEGER NOT NULL DEFAULT 0;
ALTER TABLE "User" ADD "ProfilePictureHash" TEXT REFERENCES "BlobStorage"("Hash");
CREATE TABLE IF NOT EXISTS "EmailToken" (
    "TokenHash"  TEXT PRIMARY KEY,
    "UserId"     INTEGER NOT NULL,
    "Purpose"    TEXT NOT NULL,
    "Email"      TEXT NOT NULL DEFAULT '',
    "CreatedAt"  INTEGER NOT NULL DEFAULT (unixepoch()),
    "ExpiresAt"  INTEGER NOT NULL,
    FOREIGN KEY("UserId") REFERENCES "User"("Id")
);
CREATE INDEX IF NOT EXISTS "EmailToken_User" ON "EmailToken"("UserId", "Purpose");
)***";
