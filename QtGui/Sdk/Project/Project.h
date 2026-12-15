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
// File: Project.h
// Started by: Hattozo
// Started on: 2/2/2026
// Description:
#pragma once
#include "Sdk/ChangeHistory.h"

#include <QIcon>
#include <QTabWidget>
#include <QMenu>

#include <filesystem>

namespace NoobWarrior {
class Sdk;
class Project {
    friend class Sdk;
public:
    Project();
    virtual ~Project();

    virtual bool Fail() = 0;
    virtual QString GetFailMsg() = 0;
    virtual QString GetOpenFailMsg();
    virtual QString GetSaveFailMsg();

    virtual QString GetTitle() = 0;
    virtual QIcon GetIcon() = 0;
    virtual bool IsDirty() = 0;
    
    virtual std::filesystem::path GetFilePath();

    virtual bool Save() = 0;

    ChangeHistory* GetChangeHistory();
    virtual void OnHistoryApplied();

    virtual void OnShown();
    virtual void OnHidden();

    void TryClose();
    QTabWidget* GetTabWidget();
protected:
    Sdk* mSdk;
    QTabWidget* mTabWidget;
    ChangeHistory mChangeHistory;
};
}