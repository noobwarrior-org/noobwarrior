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
// File: ShellSession.cpp
// Started by: Hattozo
// Started on: 12/9/2026
// Description:
#include <NoobWarrior/Console/ShellSession.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>

using namespace NoobWarrior;

ShellSession::ShellSession(Core *core, std::optional<int64_t> userId) :
    mCore(core),
    mUserId(userId),
    mConsole(std::make_unique<Console>(core, &mOutput, nullptr))
{
    mConsole->SetInteractive(false);
    RefreshUser();
}

ShellSession::~ShellSession() {
    Close();
}

void ShellSession::RefreshUser() {
    mError.clear();
    if (!mConsole)
        return;

    Registry *reg = mCore->GetRegistry();
    const bool authEnabled = reg != nullptr && reg->GetKeyValue<bool>("emu.auth.enabled").value_or(false);
    if (!authEnabled || !mUserId.has_value()) {
        mConsole->ClearUser();
        return;
    }

    EmuDb *db = mCore->GetEmuDbManager()->GetMasterDatabase();
    if (db == nullptr || db->Fail()) {
        mError = "The master database isn't open.";
        return;
    }

    std::optional<AuthUtil::SessionUser> user = AuthUtil::GetAccount(db, *mUserId);
    if (!user.has_value()) {
        mError = "Account not found.";
        return;
    }
    if (AuthUtil::GetActiveBan(db, user->id).has_value()) {
        mError = "Account is banned.";
        return;
    }

    mConsole->SetUser(*user);
}

std::tuple<bool, std::string> ShellSession::Run(const std::string &command) {
    if (mClosed || !mConsole)
        return { false, "Shell session is closed." };

    RefreshUser();
    if (!mError.empty()) {
        const std::string error = mError;
        Close();
        return { false, error };
    }

    mOutput.str("");
    mOutput.clear();
    const int failedBefore = mConsole->GetFailedCount();

    std::istringstream lines(command);
    for (std::string line; std::getline(lines, line);) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (mConsole->InMode()) {
            mConsole->SubmitLine(line);
        } else {
            const size_t first = line.find_first_not_of(" \t");
            if (first == std::string::npos)
                continue;
            mConsole->SubmitLine(line.substr(first));
        }
        if (!mConsole->IsRunning())
            break;
    }

    const bool ok = mConsole->GetFailedCount() == failedBefore;
    std::string output = mOutput.str();
    if (!mConsole->IsRunning())
        Close();
    return { ok, output };
}

bool ShellSession::InMode() const {
    return !mClosed && mConsole && mConsole->InMode();
}

bool ShellSession::IsRunning() const {
    return !mClosed && mConsole && mConsole->IsRunning();
}

void ShellSession::Close() {
    if (mClosed)
        return;
    mClosed = true;
    if (mConsole) {
        mConsole->Stop();
        mConsole.reset();
    }
}

const std::string& ShellSession::GetError() const {
    return mError;
}
