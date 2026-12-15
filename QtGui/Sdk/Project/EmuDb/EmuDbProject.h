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
// File: EmuDbProject.h
// Started by: Hattozo
// Started on: 2/2/2026
// Description:
#pragma once
#include "Sdk/Project/Project.h"
#include "Widget/OverviewWidget.h"

#include <NoobWarrior/EmuDb/EmuDb.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>

#include <optional>

namespace NoobWarrior {
class EmuDbProject : public Project {
public:
    // With shared, edits go through the server's own connection to a mounted database and save as they happen.
    EmuDbProject(const std::string &path = ":memory:", EmuDb *shared = nullptr);
    ~EmuDbProject();

    EmuDb* GetDb();
    bool IsShared();

    // How a database was mounted before the SDK took it over, so closing the project can put it back.
    struct Remount {
        std::filesystem::path Path;
        unsigned int Priority { 0 };
        EmuDbManager::MountInfo Info;
        SqlDb::OpenMode Mode { SqlDb::OpenMode::ReadWrite };
    };
    void RemountOnClose(Remount remount);
    OverviewWidget* GetOverviewWidget();

    bool Fail() override;
    QString GetFailMsg() override;
    QString GetOpenFailMsg() override;
    QString GetSaveFailMsg() override;

    QString GetTitle() override;
    QIcon GetIcon() override;
    bool IsDirty() override;

    std::filesystem::path GetFilePath() override;

    bool Save() override;
    void OnHistoryApplied() override;

    void OnShown() override;
    void OnHidden() override;
protected:
    EmuDb* mDb;
    bool mShared;
    std::weak_ptr<void> mSharedToken;
    std::optional<Remount> mRemount;
    OverviewWidget* mOverviewWidget;

    SqlDb::Response mLastSaveRes;
    QString mSaveFailMsg;
};
}