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
static const char *migration_v31 = R"***(
CREATE TABLE IF NOT EXISTS "GameVote" (
    "UserId"     INTEGER NOT NULL,
    "TargetType" TEXT NOT NULL,
    "TargetId"   INTEGER NOT NULL,
    "Vote"       INTEGER NOT NULL CHECK ("Vote" IN (-1, 1)),
    "Created"    INTEGER NOT NULL DEFAULT (unixepoch()),
    PRIMARY KEY("UserId", "TargetType", "TargetId"),
    FOREIGN KEY("UserId") REFERENCES "User"("Id")
);

CREATE INDEX IF NOT EXISTS "GameVote_Target" ON "GameVote"("TargetType", "TargetId");

CREATE TABLE IF NOT EXISTS "GameComment" (
    "Id"         INTEGER PRIMARY KEY,
    "TargetType" TEXT NOT NULL,
    "TargetId"   INTEGER NOT NULL,
    "UserId"     INTEGER NOT NULL,
    "ParentId"   INTEGER,
    "Body"       TEXT NOT NULL,
    "Created"    INTEGER NOT NULL DEFAULT (unixepoch()),
    FOREIGN KEY("UserId") REFERENCES "User"("Id"),
    FOREIGN KEY("ParentId") REFERENCES "GameComment"("Id")
);

CREATE INDEX IF NOT EXISTS "GameComment_Target" ON "GameComment"("TargetType", "TargetId", "ParentId", "Created" DESC);
CREATE INDEX IF NOT EXISTS "GameComment_Parent" ON "GameComment"("ParentId", "Created" ASC);
)***";
