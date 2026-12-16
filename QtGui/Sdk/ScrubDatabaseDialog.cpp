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
// File: ScrubDatabaseDialog.cpp
// Started by: Hattozo
// Started on: 12/16/2026
// Description: SDK Tools dialog for scrubbing sensitive/private data from a .nwdb database.
#include "ScrubDatabaseDialog.h"
#include "../Application.h"

#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/EmuDb/WorkshopSanitizer.h>
#include <NoobWarrior/NoobWarrior.h>

#include <QApplication>
#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QTextEdit>
#include <QVBoxLayout>

using namespace NoobWarrior;

ScrubDatabaseDialog::ScrubDatabaseDialog(const std::filesystem::path &initialSource, QWidget *parent)
    : QDialog(parent) {
    setWindowTitle("Scrub Sensitive Data");
    setMinimumWidth(540);
    InitWidgets(initialSource);
}

void ScrubDatabaseDialog::InitWidgets(const std::filesystem::path &initialSource) {
    auto *layout = new QVBoxLayout(this);

    auto *intro = new QLabel(
        "Removes private and account-specific data from a noobWarrior database (.nwdb) before sharing it:\n"
        "• Passwords, emails, birth dates, legal acceptance timestamps, ranks, and profile pictures\n"
        "• Login sessions, launch tickets, email tokens, 2FA seeds/recovery codes, and invite keys\n"
        "• Private messages, live chat logs, friend requests, audit logs, reports, bans, and recent games\n"
        "• Vacuums the SQLite file so deleted rows do not remain in free pages.",
        this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto *sourceGroup = new QGroupBox("Database", this);
    auto *sourceLayout = new QVBoxLayout(sourceGroup);

    auto *srcRow = new QHBoxLayout();
    srcRow->addWidget(new QLabel("Source .nwdb:", this));
    mSourceEdit = new QLineEdit(this);
    mSourceEdit->setPlaceholderText("Select a .nwdb file...");
    if (!initialSource.empty())
        mSourceEdit->setText(QString::fromStdString(initialSource.string()));
    mSourceBrowseBtn = new QPushButton("Browse...", this);
    srcRow->addWidget(mSourceEdit, 1);
    srcRow->addWidget(mSourceBrowseBtn);
    sourceLayout->addLayout(srcRow);

    mExportCopyRadio = new QRadioButton("Export a scrubbed copy (recommended - safe while database is open/mounted)", this);
    mInPlaceRadio = new QRadioButton("Scrub file in place (permanently modifies the selected file)", this);
    mExportCopyRadio->setChecked(true);
    sourceLayout->addWidget(mExportCopyRadio);
    sourceLayout->addWidget(mInPlaceRadio);

    auto *destRow = new QHBoxLayout();
    mDestLabel = new QLabel("Output .nwdb:", this);
    mDestEdit = new QLineEdit(this);
    mDestEdit->setPlaceholderText("Choose where to save the scrubbed copy...");
    mDestBrowseBtn = new QPushButton("Browse...", this);
    destRow->addWidget(mDestLabel);
    destRow->addWidget(mDestEdit, 1);
    destRow->addWidget(mDestBrowseBtn);
    sourceLayout->addLayout(destRow);

    mWarningLabel = new QLabel(
        "Warning: In-place scrubbing cannot be undone and cannot run on a database that is currently mounted or open.",
        this);
    mWarningLabel->setWordWrap(true);
    mWarningLabel->setStyleSheet("color: #d97706;");
    sourceLayout->addWidget(mWarningLabel);

    layout->addWidget(sourceGroup);

    mResultOutput = new QTextEdit(this);
    mResultOutput->setReadOnly(true);
    mResultOutput->setMaximumHeight(140);
    mResultOutput->setPlaceholderText("Scrub summary will appear here...");
    layout->addWidget(mResultOutput);

    auto *btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    mRunButton = new QPushButton("Scrub Database", this);
    mRunButton->setDefault(true);
    mCloseButton = new QPushButton("Close", this);
    btnRow->addWidget(mRunButton);
    btnRow->addWidget(mCloseButton);
    layout->addLayout(btnRow);

    connect(mSourceBrowseBtn, &QPushButton::clicked, this, [this]() {
        QString startDir = QString::fromStdString((gApp->GetCore()->GetUserDataDir() / "databases").string());
        QString filePath = QFileDialog::getOpenFileName(this, "Select Database to Scrub", startDir, "noobWarrior Database (*.nwdb)");
        if (!filePath.isEmpty()) {
            mSourceEdit->setText(filePath);
            SuggestDestination();
        }
    });
    connect(mDestBrowseBtn, &QPushButton::clicked, this, [this]() {
        QString initial = mDestEdit->text().trimmed();
        if (initial.isEmpty())
            initial = QString::fromStdString((gApp->GetCore()->GetUserDataDir() / "databases").string());
        QString filePath = QFileDialog::getSaveFileName(this, "Save Scrubbed Database", initial, "noobWarrior Database (*.nwdb)");
        if (!filePath.isEmpty()) {
            if (!filePath.endsWith(".nwdb", Qt::CaseInsensitive))
                filePath += ".nwdb";
            mDestEdit->setText(filePath);
        }
    });
    connect(mExportCopyRadio, &QRadioButton::toggled, this, &ScrubDatabaseDialog::UpdateModeUi);
    connect(mRunButton, &QPushButton::clicked, this, &ScrubDatabaseDialog::OnRunClicked);
    connect(mCloseButton, &QPushButton::clicked, this, &QDialog::accept);

    if (!initialSource.empty())
        SuggestDestination();
    UpdateModeUi();
}

void ScrubDatabaseDialog::SuggestDestination() {
    const QString src = mSourceEdit->text().trimmed();
    if (src.isEmpty())
        return;
    std::filesystem::path p(src.toStdString());
    std::filesystem::path suggested = p.parent_path() / (p.stem().string() + "_scrubbed" + p.extension().string());
    mDestEdit->setText(QString::fromStdString(suggested.string()));
}

void ScrubDatabaseDialog::UpdateModeUi() {
    const bool isExport = mExportCopyRadio->isChecked();
    mDestLabel->setEnabled(isExport);
    mDestEdit->setEnabled(isExport);
    mDestBrowseBtn->setEnabled(isExport);
    mWarningLabel->setVisible(!isExport);
}

void ScrubDatabaseDialog::OnRunClicked() {
    const std::filesystem::path source(mSourceEdit->text().trimmed().toStdString());
    if (source.empty() || !std::filesystem::exists(source)) {
        QMessageBox::warning(this, "Missing Source", "Select an existing .nwdb file to scrub.");
        return;
    }

    const bool isExport = mExportCopyRadio->isChecked();
    std::filesystem::path dest;

    if (isExport) {
        dest = std::filesystem::path(mDestEdit->text().trimmed().toStdString());
        if (dest.empty()) {
            QMessageBox::warning(this, "Missing Output Path", "Choose a destination file for the scrubbed copy.");
            return;
        }
        std::error_code ec;
        if (std::filesystem::exists(dest, ec) && std::filesystem::equivalent(source, dest, ec)) {
            QMessageBox::warning(this, "Same File",
                                 "The output path points to the same file as the source. Pick a different file, or choose in-place scrubbing.");
            return;
        }
    } else {
        if (EmuDbManager *mgr = gApp->GetCore()->GetEmuDbManager()) {
            if (mgr->GetDbFromFilePath(source) != nullptr) {
                QMessageBox::warning(this, "Database Is Mounted",
                                     "This database is currently mounted by noobWarrior. Unmount/close it first, or use \"Export a scrubbed copy\" instead.");
                return;
            }
        }
        const auto confirm = QMessageBox::warning(
            this, "Confirm In-Place Scrub",
            QString("This will permanently remove all private data (passwords, emails, birth dates, sessions, chats, etc.) from:\n\n%1\n\nContinue?")
                .arg(QString::fromStdString(source.string())),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (confirm != QMessageBox::Yes)
            return;
    }

    mRunButton->setEnabled(false);
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const WorkshopSanitizer::Result res = isExport
        ? WorkshopSanitizer::Export(source, dest)
        : WorkshopSanitizer::StripInPlace(source);
    QApplication::restoreOverrideCursor();
    mRunButton->setEnabled(true);

    if (!res.Ok) {
        mResultOutput->setPlainText(QString("Failed to scrub database:\n%1").arg(QString::fromStdString(res.Error)));
        QMessageBox::critical(this, "Scrub Failed", QString::fromStdString(res.Error));
        return;
    }

    QString report;
    report += QString("Scrubbed %1 successfully.\n")
                  .arg(QString::fromStdString((isExport ? dest : source).string()));
    report += QString("SHA-256: %1\n\n").arg(QString::fromStdString(res.Sha256));
    if (res.Removed.empty()) {
        report += "No sensitive data rows were found. The database was vacuumed.";
    } else {
        report += "Removed:\n";
        for (const std::string &item : res.Removed)
            report += QString("• %1\n").arg(QString::fromStdString(item));
    }
    mResultOutput->setPlainText(report);
}
