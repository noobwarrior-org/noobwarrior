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
// File: PublishWorkshopDialog.cpp
// Started by: Hattozo
// Started on: 12/13/2026
// Description: Uploads an SDK project's database to a master server's workshop.
#include "PublishWorkshopDialog.h"
#include "OnlineWindow/MasterHttp.h"
#include "OnlineWindow/MasterLoginDialog.h"
#include "OnlineWindow/MasterServerStore.h"

#include <NoobWarrior/EmuDb/WorkshopSanitizer.h>

#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QTimeZone>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <chrono>
#include <format>
#include <fstream>
#include <iterator>
#include <thread>

using namespace NoobWarrior;

namespace {
constexpr size_t kChunkSize = 1024 * 1024;

QString JsonText(const nlohmann::json &obj, const char *key) {
    auto it = obj.find(key);
    return it != obj.end() && it->is_string() ? QString::fromStdString(it->get<std::string>()) : QString();
}

QString Describe(const MasterResponse &response) {
    return QString::fromStdString(response.Error.empty() ? "The master server didn't answer." : response.Error);
}
}

PublishWorkshopDialog::PublishWorkshopDialog(QWidget *parent, const std::filesystem::path &file, const QString &title)
    : QDialog(parent), mFile(file), mCancelled(std::make_shared<std::atomic<bool>>(false)) {
    setWindowTitle("Publish to Workshop");
    setMinimumWidth(520);
    auto *root = new QVBoxLayout(this);

    auto *heading = new QLabel(QString("<b>%1</b><br><span>%2</span>").arg(title.toHtmlEscaped(),
        QString::fromStdString(file.filename().string()).toHtmlEscaped()), this);
    root->addWidget(heading);

    mPages = new QStackedWidget(this);
    root->addWidget(mPages);

    // Setup
    auto *setup = new QWidget(mPages);
    auto *setupForm = new QFormLayout(setup);
    mMaster = new QComboBox(setup);
    mMaster->setEditable(true);
    for (const MasterServerEntry &entry : MasterServerStore::Load())
        mMaster->addItem(entry.Name.isEmpty() ? entry.Url : QString("%1 (%2)").arg(entry.Name, entry.Url), entry.Url);
    setupForm->addRow("Master server", mMaster);

    auto *accountRow = new QHBoxLayout();
    mAccount = new QLabel(setup);
    mSignIn = new QPushButton("Sign In...", setup);
    accountRow->addWidget(mAccount, 1);
    accountRow->addWidget(mSignIn);
    setupForm->addRow("Account", accountRow);

    mTarget = new QComboBox(setup);
    setupForm->addRow("Publish as", mTarget);

    auto *thumbRow = new QHBoxLayout();
    mThumbnailLabel = new QLabel("None", setup);
    auto *pickThumb = new QPushButton("Choose...", setup);
    thumbRow->addWidget(mThumbnailLabel, 1);
    thumbRow->addWidget(pickThumb);
    setupForm->addRow("Thumbnail", thumbRow);
    auto *thumbHint = new QLabel("Optional widescreen (16:9) image. The square icon comes from the database itself.\n\n"
                                 "Passwords, emails, login sessions, private messages and chats, and moderation records "
                                 "are removed from the uploaded copy. Your own file isn't changed.", setup);
    thumbHint->setWordWrap(true);
    setupForm->addRow("", thumbHint);
    mPages->addWidget(setup);

    // Progress
    auto *progressPage = new QWidget(mPages);
    auto *progressLayout = new QVBoxLayout(progressPage);
    mProgress = new QProgressBar(progressPage);
    mProgress->setRange(0, 100);
    mStatus = new QLabel(progressPage);
    mStatus->setWordWrap(true);
    progressLayout->addStretch();
    progressLayout->addWidget(mStatus);
    progressLayout->addWidget(mProgress);
    progressLayout->addStretch();
    mPages->addWidget(progressPage);

    // Review
    auto *review = new QWidget(mPages);
    auto *reviewLayout = new QVBoxLayout(review);
    mLockedNote = new QLabel("Greyed-out fields come from the database. Change them in the SDK, then publish again.", review);
    mLockedNote->setWordWrap(true);
    reviewLayout->addWidget(mLockedNote);
    auto *reviewRow = new QHBoxLayout();
    mIcon = new QLabel(review);
    mIcon->setFixedSize(64, 64);
    mIcon->setAlignment(Qt::AlignCenter);
    reviewRow->addWidget(mIcon, 0, Qt::AlignTop);
    auto *reviewForm = new QFormLayout();
    mName = new QLineEdit(review);
    mName->setMaxLength(64);
    mType = new QComboBox(review);
    mType->addItem("Database", "database");
    mType->addItem("Plugin", "plugin");
    mDescription = new QPlainTextEdit(review);
    mDescription->setMaximumHeight(110);
    mPlaceId = new QLineEdit(review);
    mPlaceId->setPlaceholderText("None: not playable");
    mEngineDate = new QLineEdit(review);
    mEngineDate->setPlaceholderText("YYYY-MM-DD");
    reviewForm->addRow("Name", mName);
    reviewForm->addRow("Type", mType);
    reviewForm->addRow("Description", mDescription);
    reviewForm->addRow("Root place", mPlaceId);
    reviewForm->addRow("Compatibility date", mEngineDate);
    reviewRow->addLayout(reviewForm, 1);
    reviewLayout->addLayout(reviewRow);
    mPages->addWidget(review);

    auto *buttons = new QDialogButtonBox(this);
    mUploadButton = buttons->addButton("Upload", QDialogButtonBox::AcceptRole);
    mPublishButton = buttons->addButton("Publish", QDialogButtonBox::AcceptRole);
    mPublishButton->hide();
    buttons->addButton(QDialogButtonBox::Cancel);
    root->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(this, &QDialog::rejected, this, [this]() { mCancelled->store(true, std::memory_order_release); });
    connect(mUploadButton, &QPushButton::clicked, this, [this]() { StartUpload(); });
    connect(mPublishButton, &QPushButton::clicked, this, [this]() { Publish(); });
    connect(mSignIn, &QPushButton::clicked, this, [this]() { SignIn(); });
    connect(mMaster, &QComboBox::currentTextChanged, this, [this]() { RefreshAccount(); });
    connect(mType, &QComboBox::currentIndexChanged, this, [this]() {
        const bool database = mType->currentData().toString() == "database";
        mPlaceId->setEnabled(database && !mDetected.value("PlaceId", false));
        mEngineDate->setEnabled(database && !mDetected.value("EngineDate", false));
    });
    connect(pickThumb, &QPushButton::clicked, this, [this]() {
        QString path = QFileDialog::getOpenFileName(this, "Choose a Thumbnail", QString(), "Images (*.png *.jpg *.jpeg *.gif *.webp)");
        if (path.isEmpty())
            return;
        mThumbnailPath = path;
        mThumbnailLabel->setText(QFileInfo(path).fileName());
    });

    RefreshAccount();
}

PublishWorkshopDialog::~PublishWorkshopDialog() {
    mCancelled->store(true, std::memory_order_release);
}

QString PublishWorkshopDialog::MasterUrl() const {
    const int index = mMaster->findText(mMaster->currentText());
    const QString url = index >= 0 ? mMaster->itemData(index).toString() : mMaster->currentText();
    return MasterServerStore::NormalizeUrl(url.trimmed());
}

void PublishWorkshopDialog::RefreshAccount() {
    const QString url = MasterUrl();
    Account *account = url.isEmpty() ? nullptr : MasterHttp::FindAccount(url);
    mAccount->setText(account != nullptr ? QString("Signed in as %1").arg(QString::fromStdString(account->Name)) : "Not signed in");
    mSignIn->setText(account != nullptr ? "Switch..." : "Sign In...");
    mUploadButton->setEnabled(account != nullptr);

    mTarget->clear();
    mTarget->addItem("A new submission", 0);
    mSubmissions = nlohmann::json::array();
    if (account == nullptr)
        return;
    MasterHttp::Get(this, url, "/v1/workshop/list?type=mine", [this, url](const MasterResponse &response) {
        if (!response.Ok || url != MasterUrl())
            return;
        nlohmann::json list = nlohmann::json::parse(response.Body, nullptr, false);
        if (!list.is_array())
            return;
        mSubmissions = list;
        for (const nlohmann::json &item : list) {
            if (item.value("Type", std::string()) != "database" || item.value("ServerOnly", false))
                continue;
            mTarget->addItem(QString("New version of \"%1\"").arg(JsonText(item, "Name")), item.value("Id", 0));
        }
    });
}

void PublishWorkshopDialog::SignIn() {
    MasterLoginDialog login(this, "Sign in to publish", "Workshop uploads go to the account you sign in with.", MasterUrl(), false);
    if (login.exec() != QDialog::Accepted)
        return;
    mAccount->setText("Signing in...");
    MasterHttp::SignIn(this, login.MasterUrl(), login.Username(), login.Password(), [this, url = login.MasterUrl()](bool ok) {
        if (!ok) {
            QMessageBox::warning(this, "Sign In", "That username or password didn't work on that master server.");
        } else if (mMaster->findText(url) < 0 && MasterUrl() != MasterServerStore::NormalizeUrl(url)) {
            mMaster->setEditText(url);
        }
        RefreshAccount();
    });
}

void PublishWorkshopDialog::Fail(const QString &message) {
    QMessageBox::warning(this, "Publish to Workshop", message);
    mPages->setCurrentIndex(0);
    mUploadButton->show();
    mUploadButton->setEnabled(true);
    mPublishButton->hide();
}

void PublishWorkshopDialog::StartUpload() {
    const QString master = MasterUrl();
    const std::string token = MasterHttp::SessionToken(master);
    const std::string base = MasterServerStore::NormalizeUrl(master).toStdString();
    const int submissionId = mTarget->currentData().toInt();
    if (token.empty())
        return Fail("Sign in to that master server first.");

    mUploadButton->setEnabled(false);
    mPages->setCurrentIndex(1);
    mProgress->setValue(0);
    mStatus->setText("Reading the database...");

    QPointer<PublishWorkshopDialog> guard(this);
    auto cancelled = mCancelled;
    auto report = [guard, cancelled](std::function<void(PublishWorkshopDialog *)> fn) {
        if (cancelled->load(std::memory_order_acquire) || qApp == nullptr)
            return;
        QTimer::singleShot(0, qApp, [guard, cancelled, fn = std::move(fn)]() {
            if (!cancelled->load(std::memory_order_acquire) && !guard.isNull())
                fn(guard.data());
        });
    };
    std::thread([file = mFile, token, base, submissionId, cancelled, report]() {
        // Private data is stripped from a copy here, so it never leaves this computer.
        report([](PublishWorkshopDialog *d) { d->mStatus->setText("Removing private data..."); });
        const std::filesystem::path copy = std::filesystem::temp_directory_path()
            / std::format("noobwarrior-publish-{}.nwdb", std::chrono::steady_clock::now().time_since_epoch().count());
        struct TempCleanup {
            std::filesystem::path Path;
            ~TempCleanup() {
                std::error_code ec;
                std::filesystem::remove(Path, ec);
            }
        } cleanup { copy };

        const WorkshopSanitizer::Result cleaned = WorkshopSanitizer::Export(file, copy);
        if (cancelled->load(std::memory_order_acquire))
            return;
        std::error_code sizeEc;
        const uintmax_t fileSize = cleaned.Ok ? std::filesystem::file_size(copy, sizeEc) : 0;
        std::ifstream in(copy, std::ios::binary);
        if (!cleaned.Ok || sizeEc || fileSize == 0 || !in) {
            const QString why = QString::fromStdString(cleaned.Error.empty() ? "the copy couldn't be read" : cleaned.Error);
            return report([why](PublishWorkshopDialog *d) { d->Fail("The database couldn't be prepared for upload: " + why); });
        }

        nlohmann::json start = {{"Type", "auto"}, {"Filename", file.filename().string()}, {"Size", fileSize}};
        if (submissionId > 0)
            start["SubmissionId"] = submissionId;
        MasterResponse res = MasterHttp::SendSync(base + "/v1/workshop/start-upload", token, start.dump(), "application/json");
        if (cancelled->load(std::memory_order_acquire))
            return;
        nlohmann::json started = nlohmann::json::parse(res.Body, nullptr, false);
        if (!res.Ok || !started.is_object() || !started.contains("UploadToken"))
            return report([res](PublishWorkshopDialog *d) { d->Fail(Describe(res)); });
        const std::string uploadToken = started["UploadToken"].get<std::string>();

        std::string chunk(kChunkSize, '\0');
        uintmax_t sent = 0;
        while (sent < fileSize) {
            if (cancelled->load(std::memory_order_acquire))
                return;
            const size_t toRead = static_cast<size_t>(std::min<uintmax_t>(kChunkSize, fileSize - sent));
            in.read(chunk.data(), static_cast<std::streamsize>(toRead));
            const size_t got = static_cast<size_t>(in.gcount());
            if (got == 0)
                return report([](PublishWorkshopDialog *d) { d->Fail("The prepared database couldn't be read."); });
            chunk.resize(got);
            res = MasterHttp::SendSync(base + "/v1/workshop/stream-upload?token=" + uploadToken, token,
                                       chunk, "application/octet-stream");
            chunk.resize(kChunkSize);
            if (cancelled->load(std::memory_order_acquire))
                return;
            if (!res.Ok)
                return report([res](PublishWorkshopDialog *d) { d->Fail(Describe(res)); });
            sent += got;
            const int pct = static_cast<int>((sent * 100) / std::max<uintmax_t>(fileSize, 1));
            report([pct](PublishWorkshopDialog *d) {
                d->mProgress->setValue(pct);
                d->mStatus->setText(QString("Uploading... %1%").arg(pct));
            });
        }
        in.close();

        report([](PublishWorkshopDialog *d) { d->mStatus->setText("The master server is reading the database..."); });
        nlohmann::json scan;
        constexpr int kMaxScanPolls = 120;
        bool timedOut = true;
        for (int attempt = 0; attempt < kMaxScanPolls; attempt++) {
            if (cancelled->load(std::memory_order_acquire))
                return;
            res = MasterHttp::SendSync(base + "/v1/workshop/scan-upload", token,
                                       nlohmann::json {{"UploadToken", uploadToken}}.dump(), "application/json");
            if (cancelled->load(std::memory_order_acquire))
                return;
            scan = nlohmann::json::parse(res.Body, nullptr, false);
            if (!res.Ok || !scan.is_object() || !scan.value("Pending", false)) {
                timedOut = false;
                break;
            }
            for (int tick = 0; tick < 10 && !cancelled->load(std::memory_order_acquire); tick++)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (cancelled->load(std::memory_order_acquire))
            return;
        if (timedOut)
            return report([](PublishWorkshopDialog *d) { d->Fail("The master server took too long to prepare the database."); });
        if (!res.Ok || !scan.is_object())
            return report([res](PublishWorkshopDialog *d) { d->Fail(Describe(res)); });
        if (!cleaned.Removed.empty() && !scan.contains("Stripped")) {
            nlohmann::json removed = nlohmann::json::array();
            for (const std::string &line : cleaned.Removed)
                removed.push_back(line);
            scan["Stripped"] = removed;
        }
        report([uploadToken, scan](PublishWorkshopDialog *d) {
            d->mUploadToken = QString::fromStdString(uploadToken);
            d->ShowReview(scan);
        });
    }).detach();
}

void PublishWorkshopDialog::ShowReview(const nlohmann::json &scan) {
    mDetected = scan.value("Detected", nlohmann::json::object());
    const int submissionId = mTarget->currentData().toInt();
    nlohmann::json prior = nlohmann::json::object();
    for (const nlohmann::json &item : mSubmissions)
        if (item.value("Id", 0) == submissionId)
            prior = item;

    auto pick = [&](const char *key) -> nlohmann::json {
        if (mDetected.value(key, false) || prior.empty())
            return scan.contains(key) ? scan[key] : nlohmann::json();
        return prior.contains(key) ? prior[key] : nlohmann::json();
    };
    auto lock = [&](QWidget *widget, const char *key) {
        const bool locked = mDetected.value(key, false);
        widget->setEnabled(!locked);
        widget->setToolTip(locked ? "From the database" : QString());
    };

    const nlohmann::json name = pick("Name");
    mName->setText(name.is_string() ? QString::fromStdString(name.get<std::string>()) : JsonText(scan, "Name"));
    const nlohmann::json description = pick("Description");
    mDescription->setPlainText(description.is_string() ? QString::fromStdString(description.get<std::string>()) : QString());
    const nlohmann::json placeId = pick("PlaceId");
    mPlaceId->setText(placeId.is_number() ? QString::number(placeId.get<int64_t>()) : QString());
    nlohmann::json engineDate = pick("EngineDate");
    if (engineDate.is_number())
        engineDate = QDateTime::fromSecsSinceEpoch(engineDate.get<int64_t>(), QTimeZone::UTC).toString("yyyy-MM-dd").toStdString();
    mEngineDate->setText(engineDate.is_string() ? QString::fromStdString(engineDate.get<std::string>()) : QString());
    const std::string type = scan.value("Type", prior.value("Type", std::string("database")));
    mType->setCurrentIndex(type == "plugin" ? 1 : 0);

    lock(mName, "Name");
    lock(mDescription, "Description");
    lock(mType, "Type");
    lock(mPlaceId, "PlaceId");
    lock(mEngineDate, "EngineDate");
    if (type != "database") {
        mPlaceId->setEnabled(false);
        mEngineDate->setEnabled(false);
    }

    mIcon->clear();
    const QString iconUrl = JsonText(scan, "IconDataUrl");
    if (const int comma = iconUrl.indexOf(','); comma > 0) {
        QPixmap pixmap;
        pixmap.loadFromData(QByteArray::fromBase64(iconUrl.mid(comma + 1).toLatin1()));
        mIcon->setPixmap(pixmap.scaled(64, 64, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    QString note = mDetected.empty() ? QString() : "Greyed-out fields come from the database. Change them in the SDK, then publish again.";
    QStringList removed;
    for (const nlohmann::json &line : scan.value("Stripped", nlohmann::json::array()))
        if (line.is_string())
            removed << QString::fromStdString(line.get<std::string>());
    if (!removed.isEmpty())
        note += QString(note.isEmpty() ? "" : "\n") + "Removed before upload: " + removed.join(", ") + ".";
    mLockedNote->setText(note);
    mLockedNote->setVisible(!note.isEmpty());

    mPages->setCurrentIndex(2);
    mUploadButton->hide();
    mPublishButton->show();
    mPublishButton->setEnabled(true);
}

void PublishWorkshopDialog::Publish() {
    if (mName->text().trimmed().isEmpty()) {
        mName->setFocus();
        return;
    }
    const QString master = MasterUrl();
    const std::string token = MasterHttp::SessionToken(master);
    const std::string base = MasterServerStore::NormalizeUrl(master).toStdString();

    nlohmann::json body = {
        {"UploadToken", mUploadToken.toStdString()},
        {"Name", mName->text().trimmed().toStdString()},
        {"Description", mDescription->toPlainText().toStdString()},
        {"Type", mType->currentData().toString().toStdString()},
    };
    bool okPlace = false;
    const qlonglong placeId = mPlaceId->text().trimmed().toLongLong(&okPlace);
    if (okPlace && placeId > 0)
        body["PlaceId"] = placeId;
    if (!mEngineDate->text().trimmed().isEmpty())
        body["EngineDate"] = mEngineDate->text().trimmed().toStdString();

    std::string thumbnail;
    std::string thumbnailMime;
    if (!mThumbnailPath.isEmpty()) {
        std::ifstream in(mThumbnailPath.toStdString(), std::ios::binary);
        thumbnail.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        const QString lower = mThumbnailPath.toLower();
        thumbnailMime = lower.endsWith(".png") ? "image/png" : lower.endsWith(".gif") ? "image/gif"
            : lower.endsWith(".webp") ? "image/webp" : "image/jpeg";
    }

    mPublishButton->setEnabled(false);
    mPages->setCurrentIndex(1);
    mStatus->setText("Publishing...");

    QPointer<PublishWorkshopDialog> guard(this);
    auto cancelled = mCancelled;
    std::thread([guard, cancelled, base, token, master, body = body.dump(), thumbnail = std::move(thumbnail), thumbnailMime]() {
        MasterResponse res = MasterHttp::SendSync(base + "/v1/workshop/end-upload", token, body, "application/json");
        nlohmann::json done = nlohmann::json::parse(res.Body, nullptr, false);
        const int id = done.is_object() ? done.value("SubmissionId", 0) : 0;
        QString thumbError;
        if (!cancelled->load(std::memory_order_acquire) && res.Ok && id > 0 && !thumbnail.empty()) {
            MasterResponse thumb = MasterHttp::SendSync(base + "/v1/workshop/set-thumbnail?id=" + std::to_string(id) + "&mime=" + thumbnailMime,
                                                        token, thumbnail, thumbnailMime);
            if (!thumb.Ok)
                thumbError = Describe(thumb);
        }
        if (cancelled->load(std::memory_order_acquire) || qApp == nullptr)
            return;
        QTimer::singleShot(0, qApp, [guard, cancelled, res, id, master, thumbError]() {
            if (cancelled->load(std::memory_order_acquire) || guard.isNull())
                return;
            PublishWorkshopDialog *d = guard.data();
            if (!res.Ok || id <= 0) {
                d->mPages->setCurrentIndex(2);
                d->mPublishButton->setEnabled(true);
                QMessageBox::warning(d, "Publish to Workshop", Describe(res));
                return;
            }
            QMessageBox box(QMessageBox::Information, "Publish to Workshop",
                thumbError.isEmpty() ? "Your submission is on the workshop."
                                     : QString("Your submission is on the workshop, but the thumbnail failed: %1").arg(thumbError),
                QMessageBox::Close, d);
            QPushButton *open = box.addButton("Open in Browser", QMessageBox::AcceptRole);
            box.exec();
            if (box.clickedButton() == open)
                QDesktopServices::openUrl(QUrl(MasterHttp::ResolveUrl(master, QString("/workshop?type=details&id=%1").arg(id))));
            d->accept();
        });
    }).detach();
}
