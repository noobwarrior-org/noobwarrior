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
static const char *migration_v29 = R"***(
ALTER TABLE "User" ADD "ProfileCss" TEXT;

CREATE TABLE IF NOT EXISTS "UserProfilePanel" (
    "Id"        INTEGER PRIMARY KEY AUTOINCREMENT,
    "UserId"    INTEGER NOT NULL,
    "Kind"      TEXT    NOT NULL,
    "Title"     TEXT    NOT NULL DEFAULT '',
    "Content"   TEXT    NOT NULL DEFAULT '',
    "Column"    TEXT    NOT NULL DEFAULT 'right',
    "Span"      TEXT    NOT NULL DEFAULT 'col',
    "Height"    INTEGER NOT NULL DEFAULT 0,
    "SortOrder" INTEGER NOT NULL DEFAULT 0,
    "Visible"   INTEGER NOT NULL DEFAULT 1,
    FOREIGN KEY("UserId") REFERENCES "User"("Id")
);
CREATE INDEX IF NOT EXISTS "UserProfilePanel_UserId" ON "UserProfilePanel"("UserId", "SortOrder");

CREATE TABLE IF NOT EXISTS "UserStatus" (
    "Id"       INTEGER PRIMARY KEY AUTOINCREMENT,
    "UserId"   INTEGER NOT NULL,
    "AuthorId" INTEGER,
    "ParentId" INTEGER,
    "Body"     TEXT    NOT NULL,
    "Created"  INTEGER NOT NULL DEFAULT (unixepoch()),
    FOREIGN KEY("UserId") REFERENCES "User"("Id"),
    FOREIGN KEY("AuthorId") REFERENCES "User"("Id")
);
CREATE INDEX IF NOT EXISTS "UserStatus_UserId" ON "UserStatus"("UserId", "Created" DESC);
CREATE INDEX IF NOT EXISTS "UserStatus_ParentId" ON "UserStatus"("ParentId", "Created" ASC);
)***";
