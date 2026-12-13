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
static const char *migration_v32 = R"***(
CREATE TABLE IF NOT EXISTS "ChatConversation" (
    "Id"            INTEGER PRIMARY KEY,
    "Kind"          TEXT NOT NULL CHECK ("Kind" IN ('direct', 'group', 'room')),
    "Title"         TEXT,
    "Description"   TEXT,
    "OwnerIdentity" TEXT,
    "OriginDomain"  TEXT,
    "RemoteId"      INTEGER,
    "DirectKey"     TEXT UNIQUE,
    "Closed"        INTEGER NOT NULL DEFAULT 0,
    "Created"       INTEGER NOT NULL DEFAULT (unixepoch()),
    "LastMessageAt" INTEGER NOT NULL DEFAULT 0
);
CREATE UNIQUE INDEX IF NOT EXISTS "ChatConversation_Remote" ON "ChatConversation"("OriginDomain", "RemoteId")
    WHERE "OriginDomain" IS NOT NULL;

CREATE TABLE IF NOT EXISTS "ChatMember" (
    "ConversationId"    INTEGER NOT NULL,
    "Identity"          TEXT NOT NULL,
    "UserId"            INTEGER,
    "Role"              TEXT NOT NULL DEFAULT 'member',
    "Joined"            INTEGER NOT NULL DEFAULT (unixepoch()),
    "LastReadMessageId" INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY ("ConversationId", "Identity")
);
CREATE INDEX IF NOT EXISTS "ChatMember_User" ON "ChatMember"("UserId");

CREATE TABLE IF NOT EXISTS "ChatMessage" (
    "Id"             INTEGER PRIMARY KEY,
    "ConversationId" INTEGER NOT NULL,
    "SenderIdentity" TEXT NOT NULL,
    "SenderUserId"   INTEGER,
    "Body"           TEXT NOT NULL,
    "Created"        INTEGER NOT NULL DEFAULT (unixepoch()),
    "ActionId"       TEXT UNIQUE,
    "DeletedBy"      TEXT,
    "DeletedAt"      INTEGER
);
CREATE INDEX IF NOT EXISTS "ChatMessage_Conversation" ON "ChatMessage"("ConversationId", "Id");

CREATE TABLE IF NOT EXISTS "ChatMute" (
    "UserId"  INTEGER PRIMARY KEY,
    "Until"   INTEGER NOT NULL,
    "Reason"  TEXT NOT NULL DEFAULT '',
    "ById"    INTEGER,
    "Created" INTEGER NOT NULL DEFAULT (unixepoch())
);
)***";
