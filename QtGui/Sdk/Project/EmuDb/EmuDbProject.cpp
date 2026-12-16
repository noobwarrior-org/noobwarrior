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
// File: EmuDbProject.cpp
// Started by: Hattozo
// Started on: 2/2/2026
// Description:
#include "EmuDbProject.h"
#include "../../../Style/FluentIcon.h"
#include "NoobWarrior/EmuDb/EmuDb.h"
#include "Sdk/Sdk.h"
#include "Application.h"
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/Macros.h>
#include <QMessageBox>
#include <QTabBar>

using namespace NoobWarrior;

EmuDbProject::EmuDbProject(const std::string &path, EmuDb *shared) : Project(),
    mDb(shared != nullptr ? shared : new EmuDb(path, false)),
    mShared(shared != nullptr)
{
    if (mShared) {
        mSharedToken = mDb->GetLifetimeToken();
        gApp->GetCore()->GetEmuDbManager()->Hold(mDb);
    }
    if (mDb->IsMemory()) {
        // If we're making a new file, then fill in some defaults (like the author of the database) with the name of the
        // person running the program.
        if (mDb->GetAuthor().empty()) {
            QString name = qgetenv("USER");
            if (name.isEmpty())
                name = qgetenv("USERNAME");
            mDb->SetAuthor(name.toStdString());
        }

        // It got marked as dirty because we programmatically changed the author of the DB.
        // Unmark it so that you won't get the stupid "you forgot to save your changes" screen when closing this empty new file.
        mDb->UnmarkDirty();
    }

    // our own functions
    auto overviewScrollArea = new QScrollArea;
    mOverviewWidget = new OverviewWidget(mDb);
    overviewScrollArea->setWidget(mOverviewWidget);
    overviewScrollArea->setWidgetResizable(true);
    const int overviewIndex = mTabWidget->addTab(overviewScrollArea, "Overview");
    // Overview can't be reopened once closed, so it gets no tab X.
    mTabWidget->tabBar()->setTabButton(overviewIndex, QTabBar::LeftSide, nullptr);
    mTabWidget->tabBar()->setTabButton(overviewIndex, QTabBar::RightSide, nullptr);
    mTabWidget->setCurrentIndex(overviewIndex);
}

EmuDbProject::~EmuDbProject() {
    EmuDbManager *manager = gApp->GetCore()->GetEmuDbManager();
    if (!mShared) {
        NOOBWARRIOR_FREE_PTR(mDb)
    } else if (!mSharedToken.expired()) {
        manager->Release(mDb);
    }
    if (mRemount.has_value() && manager->GetDbFromFilePath(mRemount->Path) == nullptr) {
        if (manager->MountOwned(mRemount->Path, mRemount->Priority, mRemount->Info, mRemount->Mode) == SqlDb::FailReason::None) {
            manager->SaveMountsToRegistry();
        } else {
            QMessageBox::warning(nullptr, "Database Not Remounted",
                QString("\"%1\" couldn't be mounted again. Mount it from the Databases settings.")
                    .arg(QString::fromStdString(mRemount->Path.filename().string())));
        }
    }
}

void EmuDbProject::RemountOnClose(Remount remount) {
    mRemount = std::move(remount);
}

bool EmuDbProject::IsShared() {
    return mShared;
}

EmuDb* EmuDbProject::GetDb() {
    return mDb;
}

OverviewWidget* EmuDbProject::GetOverviewWidget() {
    return mOverviewWidget;
}

bool EmuDbProject::Fail() {
    return mDb->Fail();
}

QString EmuDbProject::GetFailMsg() {
    return QString::fromStdString(mDb->GetLastErrorMsg());
}

QString EmuDbProject::GetOpenFailMsg() {
    SqlDb::FailReason fail = GetDb()->GetFailReason();
    switch (fail) {
    default: return GetFailMsg();
    case SqlDb::FailReason::MigrationFailed:
        return QString("The database file failed to migrate to the latest version.\n%1")
            .arg(QString::fromStdString(GetDb()->GetMigrationFailMsg()));
    case SqlDb::FailReason::FeatureUnavailable:
        return QString("The database could not open because a feature is not enabled in this program's build of SQLite. Check the output for more details.");
    }
}

QString EmuDbProject::GetSaveFailMsg() {
    switch (mLastSaveRes) {
    default: return "Unknown failure: is this file read-only?"; break;
    case SqlDb::Response::Success: return "Didn't fail";
    case SqlDb::Response::Busy: return "The database seems to be busy.";
    case SqlDb::Response::Misuse: return "There was an internal error.";
    }
}

QString EmuDbProject::GetTitle() {
    if (mDb->IsMemory())
        return "Unsaved File";
    return QString::fromStdString(mDb->GetFileName()) + (mShared ? " (live)" : "");
}

QIcon EmuDbProject::GetIcon() {
    return FluentIcon("database");
}

bool EmuDbProject::IsDirty() {
    return mDb->IsDirty();
}

std::filesystem::path EmuDbProject::GetFilePath() {
    return !mDb->IsMemory() ? mDb->GetFilePath() : std::filesystem::path {};
}

bool EmuDbProject::Save() {
    SqlDb::Response res = mDb->WriteChangesToDisk();
    if (res == SqlDb::Response::DidNothing)
        res = SqlDb::Response::Success;
    mLastSaveRes = res;
    if (res == SqlDb::Response::Success)
        mChangeHistory.MarkSaved();
    return res == SqlDb::Response::Success;
}

void EmuDbProject::OnHistoryApplied() {
    if (!mShared && !mDb->Fail()) {
        if (mChangeHistory.IsAtSavedPoint())
            mDb->UnmarkDirty();
        else
            mDb->MarkDirty();
    }
    if (mOverviewWidget != nullptr)
        mOverviewWidget->RefreshAll();
}

void EmuDbProject::OnShown() {
    if (mOverviewWidget != nullptr)
        mOverviewWidget->Refresh();
}
void EmuDbProject::OnHidden() { }
