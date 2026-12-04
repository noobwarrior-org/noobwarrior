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
// File: VoiceCallHandler.h
// Started by: Hattozo
// Started on: 12/1/2026
// Description: The 0.574 voice-call API, answered through UserNotificationHub.
#pragma once

#include <NoobWarrior/HttpServer/Base/Handler.h>

#include <memory>

namespace NoobWarrior {
class ServerEmulator;
class LegacySignalRHandler;
class VoiceChatHandler;

class VoiceCallHandler : public Handler {
public:
    VoiceCallHandler(ServerEmulator *emulator, LegacySignalRHandler *notifications, VoiceChatHandler *turn);
    ~VoiceCallHandler() override;

    void OnRequest(evhttp_request *req, void *userdata) override;

private:
    struct Impl;
    std::unique_ptr<Impl> mImpl;
    ServerEmulator *mEmulator;
    LegacySignalRHandler *mNotifications;
    VoiceChatHandler *mTurn;
};
}
