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
static const char *migration_v30 = R"***(
CREATE TABLE IF NOT EXISTS "UserFriendRequest" (
    "FromUserId" INTEGER NOT NULL,
    "ToUserId"   INTEGER NOT NULL,
    "Created"    INTEGER NOT NULL DEFAULT (unixepoch()),
    PRIMARY KEY("FromUserId", "ToUserId"),
    FOREIGN KEY("FromUserId") REFERENCES "User"("Id"),
    FOREIGN KEY("ToUserId") REFERENCES "User"("Id")
);

CREATE INDEX IF NOT EXISTS "UserFriendRequest_To" ON "UserFriendRequest"("ToUserId", "Created" DESC);

CREATE TABLE IF NOT EXISTS "UserMessage" (
    "Id"         INTEGER PRIMARY KEY,
    "FromUserId" INTEGER NOT NULL,
    "ToUserId"   INTEGER NOT NULL,
    "Subject"    TEXT NOT NULL DEFAULT '',
    "Body"       TEXT NOT NULL,
    "ReadFlag"   INTEGER NOT NULL DEFAULT 0,
    "Created"    INTEGER NOT NULL DEFAULT (unixepoch()),
    FOREIGN KEY("FromUserId") REFERENCES "User"("Id"),
    FOREIGN KEY("ToUserId") REFERENCES "User"("Id")
);

CREATE INDEX IF NOT EXISTS "UserMessage_To" ON "UserMessage"("ToUserId", "Created" DESC);
CREATE INDEX IF NOT EXISTS "UserMessage_From" ON "UserMessage"("FromUserId", "Created" DESC);

ALTER TABLE "GroupRole" ADD COLUMN "Name" TEXT;
ALTER TABLE "Group" ADD COLUMN "PublicEntryAllowed" INTEGER NOT NULL DEFAULT 1;
)***";
