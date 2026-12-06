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
static const char *migration_v25 = R"***(
CREATE TABLE IF NOT EXISTS "Report" (
    "Id"           INTEGER PRIMARY KEY AUTOINCREMENT,
    "CreatedAt"    INTEGER NOT NULL DEFAULT (unixepoch()),
    "ReporterId"   INTEGER,
    "ReporterName" TEXT NOT NULL DEFAULT '',
    "TargetType"   TEXT NOT NULL,
    "TargetId"     INTEGER NOT NULL,
    "TargetUserId" INTEGER,
    "TargetName"   TEXT NOT NULL DEFAULT '',
    "Excerpt"      TEXT NOT NULL DEFAULT '',
    "Reason"       TEXT NOT NULL,
    "Details"      TEXT NOT NULL DEFAULT '',
    "Status"       TEXT NOT NULL DEFAULT 'open',
    "ClosedAt"     INTEGER,
    "ClosedById"   INTEGER,
    "ClosedByName" TEXT
);
CREATE INDEX IF NOT EXISTS "Report_Status" ON "Report"("Status", "CreatedAt");
)***";
