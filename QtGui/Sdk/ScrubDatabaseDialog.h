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
// File: ScrubDatabaseDialog.h
// Started by: Hattozo
// Started on: 12/16/2026
// Description: SDK Tools dialog for scrubbing sensitive/private data from a .nwdb database.
#pragma once
#include <QDialog>
#include <filesystem>

class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QTextEdit;

namespace NoobWarrior {
class ScrubDatabaseDialog : public QDialog {
    Q_OBJECT
public:
    explicit ScrubDatabaseDialog(const std::filesystem::path &initialSource = {}, QWidget *parent = nullptr);

private:
    void InitWidgets(const std::filesystem::path &initialSource);
    void UpdateModeUi();
    void SuggestDestination();
    void OnRunClicked();

    QLineEdit *mSourceEdit { nullptr };
    QPushButton *mSourceBrowseBtn { nullptr };
    QRadioButton *mExportCopyRadio { nullptr };
    QRadioButton *mInPlaceRadio { nullptr };
    QLabel *mDestLabel { nullptr };
    QLineEdit *mDestEdit { nullptr };
    QPushButton *mDestBrowseBtn { nullptr };
    QLabel *mWarningLabel { nullptr };
    QTextEdit *mResultOutput { nullptr };
    QPushButton *mRunButton { nullptr };
    QPushButton *mCloseButton { nullptr };
};
}
