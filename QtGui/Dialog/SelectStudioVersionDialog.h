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
// File: SelectStudioVersionDialog.h
// Started by: Hattozo
// Started on: 4/21/2026
// Description:
#pragma once
#include <QDialog>
#include <QVBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QDialogButtonBox>

namespace NoobWarrior {
class SelectStudioVersionDialog : public QDialog {
    Q_OBJECT
public:
    // App lists the Android clients, which open to the app's home screen.
    enum class Kind { Studio, App };
    SelectStudioVersionDialog(QWidget *parent = nullptr, Kind kind = Kind::Studio);
    void InitWidgets();
private:
    Kind mKind;
    QVBoxLayout *mLayout;
    QLabel* mLabel;
    QListWidget* mListWidget;
    QDialogButtonBox* mButtonBox;
};
}