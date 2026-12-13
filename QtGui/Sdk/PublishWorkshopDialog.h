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
// File: PublishWorkshopDialog.h
// Started by: Hattozo
// Started on: 12/13/2026
// Description: Uploads an SDK project's database to a master server's workshop.
#pragma once
#include <QDialog>
#include <QString>

#include <nlohmann/json.hpp>

#include <atomic>
#include <filesystem>
#include <memory>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QStackedWidget;

namespace NoobWarrior {
class PublishWorkshopDialog : public QDialog {
public:
    PublishWorkshopDialog(QWidget *parent, const std::filesystem::path &file, const QString &title);
    ~PublishWorkshopDialog() override;

private:
    QString MasterUrl() const;
    void RefreshAccount();
    void SignIn();
    void StartUpload();
    void ShowReview(const nlohmann::json &scan);
    void Publish();
    void Fail(const QString &message);

    std::filesystem::path mFile;
    std::shared_ptr<std::atomic<bool>> mCancelled;
    QString mUploadToken;
    QString mThumbnailPath;
    nlohmann::json mSubmissions;
    nlohmann::json mDetected;

    QStackedWidget *mPages;
    QComboBox *mMaster;
    QLabel *mAccount;
    QPushButton *mSignIn;
    QComboBox *mTarget;
    QLabel *mThumbnailLabel;
    QPushButton *mUploadButton;

    QProgressBar *mProgress;
    QLabel *mStatus;

    QLabel *mIcon;
    QLineEdit *mName;
    QComboBox *mType;
    QPlainTextEdit *mDescription;
    QLineEdit *mPlaceId;
    QLineEdit *mEngineDate;
    QLabel *mLockedNote;
    QPushButton *mPublishButton;
};
}
