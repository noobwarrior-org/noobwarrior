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
// File: PluginEmpty.h
// Started by: Hattozo
// Started on: 2/2/2026
// Description: Wizard page for creating a new plugin (.nwp ArchiveDbFileSystem or unpacked folder).
#pragma once
#include "TemplatePage.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace NoobWarrior {
class PluginEmptyIntroPage : public TemplatePage {
    Q_OBJECT
public:
    PluginEmptyIntroPage(QWidget *parent = nullptr);

    bool validatePage() override;
    bool isComplete() const override;
    int nextId() const override;

    QString GetName() override;
    QString GetDescription() override;
    QIcon GetIcon() override;
private:
    void UpdatePathFromTitle();

    QVBoxLayout *mMainLayout { nullptr };
    QFormLayout *mFormLayout { nullptr };

    QLineEdit *mTitleEdit { nullptr };
    QLineEdit *mIdentifierEdit { nullptr };
    QComboBox *mFormatCombo { nullptr };
    QLineEdit *mPathEdit { nullptr };
    QPlainTextEdit *mDescriptionEdit { nullptr };
    QLineEdit *mAuthorEdit { nullptr };

    QFrame *mIconFrame { nullptr };
    QVBoxLayout *mIconFrameLayout { nullptr };
    QLabel *mIcon { nullptr };
    QPushButton *mChangeIconButton { nullptr };

    QCheckBox *mIncludeAutorunCheck { nullptr };
    QCheckBox *mIncludeDataModelCheck { nullptr };

    bool mIdentifierEditedManually { false };
    bool mPathEditedManually { false };
};
}
