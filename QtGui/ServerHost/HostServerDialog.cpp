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
// File: HostServerDialog.cpp
// Started by: Hattozo
// Started on: 11/6/2025
// Description: Dialog that allows for starting a game server
#include "HostServerDialog.h"
#include "../Application.h"
#include "../Dialog/DatabaseDialog.h"
#include "../Style/FluentIcon.h"
#include "../OnlineWindow/MasterHttp.h"
#include "../OnlineWindow/MasterLoginDialog.h"
#include "../OnlineWindow/MasterServerStore.h"
#include "PlaceInfoCardWidget.h"
#include "Sdk/Item/UniverseTreeWidget.h"

#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>

#include <nlohmann/json.hpp>

#include <QLabel>
#include <QMessageBox>
#include <QPalette>
#include <QStandardItemModel>
#include <qsizepolicy.h>
#include <system_error>

using namespace NoobWarrior;

namespace {
QString InfoNoticeStyle(const QPalette &pal) {
    const bool isDark = pal.color(QPalette::Window).lightness() < 128;
    return isDark ? QStringLiteral("QLabel { color: #f0c84b; }")
                  : QStringLiteral("QLabel { color: #8a6100; }");
}

QString WarningNoticeStyle(const QPalette &pal) {
    const bool isDark = pal.color(QPalette::Window).lightness() < 128;
    return isDark ? QStringLiteral("QLabel { color: #f59b42; }")
                  : QStringLiteral("QLabel { color: #b84a00; }");
}
}

Q_DECLARE_METATYPE(Engine)

HostServerDialog::HostServerDialog(QWidget* parent) : QDialog(parent)
{
    setWindowTitle("Host Server");
    InitWidgets();
    resize(QSize(size().width() + 192, size().height() + 224));
}

void HostServerDialog::InitWidgets() {
    mMainLayout = new QHBoxLayout(this);
    mLayout = new QVBoxLayout();

    mDbListWidget = new EmuDbListWidget(EmuDbListWidget::Mode::ShowMounted);
    mManageDatabasesButton = new QPushButton(FluentIcon("database"), "Manage Databases...");
    mManageDatabasesButton->setToolTip("Mount or unmount databases so their games appear here.");
    connect(mManageDatabasesButton, &QPushButton::clicked, this, [this]() {
        DatabaseDialog dialog(this);
        dialog.exec();
        mDbListWidget->Refresh();
        if (mDbListWidget->count() > 0 && mDbListWidget->currentRow() < 0)
            mDbListWidget->setCurrentRow(0);
        mUniverseTreeWidget->Populate(mDbListWidget->GetSelectedDatabase());
        RefreshSelectedPlaceCard(mUniverseTreeWidget->currentItem());
    });

    auto *dbColumn = new QVBoxLayout();
    dbColumn->setContentsMargins(0, 0, 0, 0);
    dbColumn->addWidget(mDbListWidget, 1);
    dbColumn->addWidget(mManageDatabasesButton);

    mUniverseTreeWidget = new UniverseTreeWidget(this);

    mMainLayout->addLayout(dbColumn);
    mMainLayout->addWidget(mUniverseTreeWidget);

    connect(mDbListWidget, &QListWidget::currentItemChanged, [this](QListWidgetItem *current, QListWidgetItem *previous) {
        EmuDb* db = mDbListWidget->GetSelectedDatabase();
        mUniverseTreeWidget->Populate(db);
        if (mPlaceInfoCardWidget != nullptr)
            RefreshSelectedPlaceCard(mUniverseTreeWidget->currentItem());
    });
    mDbListWidget->setSelectionMode(QAbstractItemView::SingleSelection);
    mDbListWidget->setCurrentRow(0);

    mPlaceInfoCardWidget = new PlaceInfoCardWidget();

    connect(mUniverseTreeWidget, &QTreeWidget::currentItemChanged, [this](QTreeWidgetItem *current, QTreeWidgetItem *previous) {
        RefreshSelectedPlaceCard(current);
    });

    mServerSettingsFrame = new QFrame();
    mServerSettingsFrame->setFrameStyle(QFrame::Panel | QFrame::Sunken);

    mServerSettingsLayout = new QVBoxLayout(mServerSettingsFrame);
    mServerSettingsFormLayout = new QFormLayout();

    mServerSettingsLayout->addLayout(mServerSettingsFormLayout);

    mPortInput = new QLineEdit("53640");
    mServerSettingsFormLayout->addRow("Game Server Port", mPortInput);

    mMasterServerBox = new QComboBox();
    mMasterServerBox->addItem("None", QString());
    for (const MasterServerEntry &entry : MasterServerStore::Load())
        mMasterServerBox->addItem(entry.Name, entry.Url);
    mServerSettingsFormLayout->addRow("Master Server", mMasterServerBox);

    {
        auto *reg = gApp->GetCore()->GetRegistry();
        QString preselect;
        if (reg->GetKeyValue<std::string>("emu.auth.type").value_or("master") == "slave") {
            preselect = MasterServerStore::NormalizeUrl(QString::fromStdString(
                reg->GetKeyValue<std::string>("emu.auth.master").value_or("")));
        }
        if (preselect.isEmpty()) {
            if (Account *active = gApp->GetCore()->GetMasterKeychain()->GetActiveAccount();
                active != nullptr)
                preselect = MasterServerStore::NormalizeUrl(QString::fromStdString(active->Url));
        }
        if (!preselect.isEmpty()) {
            int index = mMasterServerBox->findData(preselect);
            if (index >= 0)
                mMasterServerBox->setCurrentIndex(index);
        }
    }

    auto *settings = gApp->GetCore()->GetRegistry();
    mConnectivity = new QComboBox();
    mConnectivity->addItem("Automatic - No Port Forwarding", "auto");
    mConnectivity->addItem("Direct - Port Forwarded / LAN", "direct");
    auto mode = settings->GetKeyValue<std::string>("emu.hosting.connectivity").value_or("auto");
    if (mode == "direct" || (mode == "auto" && mMasterServerBox->currentIndex() == 0))
        mConnectivity->setCurrentIndex(1);
    mServerSettingsFormLayout->addRow("Connectivity", mConnectivity);

    mVisibility = new QComboBox();
    mServerSettingsFormLayout->addRow("Visibility", mVisibility);
    mPublicHintLabel = new QLabel();
    mPublicHintLabel->setWordWrap(true);
    mPublicHintLabel->setVisible(false);
    mServerSettingsFormLayout->addRow("", mPublicHintLabel);

    mMasterSignInButton = new QPushButton("Sign in to this master server...");
    mMasterSignInButton->setVisible(false);
    connect(mMasterSignInButton, &QPushButton::clicked, this, &HostServerDialog::PromptMasterSignIn);
    mServerSettingsFormLayout->addRow("", mMasterSignInButton);

    connect(mMasterServerBox, &QComboBox::currentIndexChanged, this, [this]() {
        RefreshMasterHostingState();
    });

    mServerSettingsInfoLabel = new QLabel();
    mServerSettingsInfoLabel->setWordWrap(true);
    mServerSettingsInfoLabel->setStyleSheet(InfoNoticeStyle(palette()));
    mServerSettingsBrowserInfoLabel = new QLabel();
    mServerSettingsBrowserInfoLabel->setWordWrap(true);
    mServerSettingsBrowserInfoLabel->setStyleSheet(InfoNoticeStyle(palette()));
    auto updateText = [this]() {
        auto* registry = gApp->GetCore()->GetRegistry();
        const auto emu_https_port = registry->GetKeyValue<uint16_t>(
            "emu.https_port").value_or(53640);
        // Browser players reach a server over WebTransport, which listens on its own UDP
        // port (ServerEmulator::kRbxTransportPortOffset above the game port).
        const unsigned browserPort = mPortInput->text().toUInt() + ServerEmulator::kRbxTransportPortOffset;
        mServerSettingsInfoLabel->setText(
            QString(
            "Open TCP port %1 and UDP port %2 on your router in order for the server to be accessible online. Make sure your friends join through port %3."
            ).arg(emu_https_port).arg(mPortInput->text()).arg(emu_https_port)
        );
        mServerSettingsBrowserInfoLabel->setText(
            QString(
            "Friends playing in a web browser also need UDP port %4 open."
            ).arg(browserPort)
        );
    };
    updateText();
    connect(mPortInput, &QLineEdit::textChanged, [updateText]() {
        updateText();
    });
    mServerSettingsLayout->addWidget(mServerSettingsInfoLabel);
    mServerSettingsLayout->addWidget(mServerSettingsBrowserInfoLabel);

    auto* registry = gApp->GetCore()->GetRegistry();
    const int turnPort = registry->GetKeyValue<int>(
        "emu.voice_turn.port").value_or(3478);
    const int relayPortBegin = registry->GetKeyValue<int>(
        "emu.voice_turn.relay_port_begin").value_or(49160);
    const int relayPortEnd = registry->GetKeyValue<int>(
        "emu.voice_turn.relay_port_end").value_or(49200);
    mServerSettingsVcInfoLabel = new QLabel();
    mServerSettingsVcInfoLabel->setWordWrap(true);
    mServerSettingsVcInfoLabel->setStyleSheet(WarningNoticeStyle(palette()));
    mServerSettingsVcInfoLabel->setText(
        QString(
        "You have selected a game with voice chat. This feature will not work online unless if you have opened UDP port %1 and UDP ports %2-%3 on your router."
        ).arg(turnPort).arg(relayPortBegin).arg(relayPortEnd)
    );
    mServerSettingsVcInfoLabel->setVisible(false);
    mServerSettingsLayout->addWidget(mServerSettingsVcInfoLabel);
    connect(mUniverseTreeWidget, &QTreeWidget::currentItemChanged, [this](QTreeWidgetItem *current, QTreeWidgetItem *previous) {
        mVoiceEnabled = false;
        mServerSettingsVcInfoLabel->setVisible(false);
        if (!current)
            return;

        EmuDb* db = mDbListWidget->GetSelectedDatabase();
        if (db == nullptr)
            return;

        std::optional<int64_t> universeId;
        int64_t rawUniverseId = current->data(0, UniverseTreeWidget::UniverseIdRole).toLongLong();
        if (rawUniverseId != 0)
            universeId = rawUniverseId;
        else {
            int64_t placeId = current->data(0, UniverseTreeWidget::PlaceIdRole).toLongLong();
            if (placeId != 0)
                universeId = db->GetUniverseIdForPlace(placeId);
        }
        if (!universeId)
            return;

        mVoiceEnabled = db->GetUniverseVoiceChatEnabled(*universeId).value_or(false);
        mServerSettingsVcInfoLabel->setVisible(mVoiceEnabled && mConnectivity->currentIndex() == 1);
    });

    auto *note = new QLabel("Share the invite code to play without forwarding ports. Browser players need Direct mode.");
    note->setWordWrap(true);
    mServerSettingsLayout->addWidget(note);
    auto updateMode = [this, note, settings]() {
        const bool automatic = mConnectivity->currentIndex() == 0;
        note->setVisible(automatic);
        mServerSettingsInfoLabel->setVisible(!automatic);
        mServerSettingsBrowserInfoLabel->setVisible(!automatic);
        mServerSettingsVcInfoLabel->setVisible(!automatic && mVoiceEnabled);
        QSignalBlocker blocker(mVisibility);
        mVisibility->clear();
        mVisibility->addItem(automatic ? "Private (Invite Code Only)" : "Unlisted", "private");
        if (automatic)
            mVisibility->addItem("Friends Only", "friends");
        mVisibility->addItem("Public (Listed on Master Server)", "public");
        const auto visibility = settings->GetKeyValue<std::string>("emu.hosting.visibility").value_or("friends");
        mVisibility->setCurrentIndex(std::max(0, mVisibility->findData(QString::fromStdString(visibility))));
        RefreshMasterHostingState();
    };
    connect(mConnectivity, &QComboBox::currentIndexChanged, this, updateMode);
    connect(mVisibility, &QComboBox::currentIndexChanged, this, &HostServerDialog::RefreshMasterHostingState);
    updateMode();

    auto* engineRow = new QHBoxLayout();
    engineRow->addWidget(new QLabel("Host engine:"));
    mEngineCombo = new QComboBox();
    int engines = 0;
    for (const Engine &engine : gApp->GetCore()->GetInstalledEngines()) {
        engines++;
        if (engine.Side == EngineSide::Server || (engine.Side == EngineSide::Studio && ParseEraVersion(engine.Version) >= 574)) {
            mEngineCombo->addItem(QString("%1 - %2").arg(engine.Side == EngineSide::Server ? "RCCService" : "Studio").arg(QString::fromStdString(engine.Version)),
            QVariant::fromValue(engine));
        }
    }
    if (engines <= 0) { // not sure why this would ever be less than zero but whatever
        mEngineCombo->setPlaceholderText("No engines found");
        mEngineCombo->setCurrentIndex(-1); // do this so that the placeholder "No engines found" text shows
        mEngineCombo->setDisabled(true);
    }
    engineRow->addWidget(mEngineCombo, 1);

    mButtonBox = new QDialogButtonBox();

    mStartServer = mButtonBox->addButton("Start Server", QDialogButtonBox::AcceptRole);
    mCloseButton = mButtonBox->addButton("Close", QDialogButtonBox::RejectRole);

    mLayout->addWidget(mPlaceInfoCardWidget);
    mLayout->addWidget(mServerSettingsFrame);
    mLayout->addLayout(engineRow);
    mLayout->addWidget(mButtonBox);
    mMainLayout->addLayout(mLayout);

    connect(mStartServer, &QPushButton::clicked, [this]() {
        std::optional<int64_t> placeId = mUniverseTreeWidget->GetSelectedPlaceId();

        QList<QTreeWidgetItem*> items = mUniverseTreeWidget->selectedItems();
        if (items.size() <= 0) {
            QMessageBox::critical(this, "Error", "You need to select a place!");
            return;
        }

        const auto issue = mUniverseTreeWidget->GetSelectedIssue();
        if (issue == UniverseTreeWidget::Issue::NoPlaces) {
            QMessageBox::critical(this, "Error", "This universe has no places! Add a Place asset to it in the SDK first.");
            return;
        }

        if (!placeId.has_value()) {
            if (issue == UniverseTreeWidget::Issue::NoStartPlace) {
                QMessageBox::critical(this, "Error",
                    "This universe has multiple places and no Start Place set. Expand it to select a place directly, or set a Start Place in the SDK.");
            } else {
                QMessageBox::critical(this, "Error", "No selected place id!");
            }
            return;
        }

        if (!mDbListWidget->GetSelectedDatabase()->DoesItemExist(ItemType::Asset, placeId.value())) {
            QMessageBox::critical(this, "Error", "This place no longer exists in the database!");
            return;
        }

        if (mEngineCombo->currentData().canConvert<Engine>()) {
            const bool automatic = mConnectivity->currentIndex() == 0;
            const QString master = mMasterServerBox->currentData().toString();
            if (automatic && master.isEmpty()) {
                QMessageBox::warning(this, "Hosting", "Choose a master server or select Direct mode.");
                return;
            }
            if (mRequiresAccount && !MasterHttp::IsSignedIn(master)) {
                PromptMasterSignIn();
                return;
            }
            if (automatic && gApp->GetCore()->GetServerEmulator()->GetPeerTunnelHost()->GetRoomInfo()) {
                QMessageBox::warning(this, "Hosting", "Stop your current invite room before opening another one.");
                return;
            }

            const auto engine = mEngineCombo->currentData().value<Engine>();
            bool portOk = false;
            uint16_t gamePort = mPortInput->text().toUShort(&portOk);
            if (!portOk || gamePort == 0) {
                QMessageBox::critical(this, "Error", "Please enter a valid game server port!");
                return;
            }
            ApplyMasterServerSelection();
            if (automatic) {
                auto *db = mDbListWidget->GetSelectedDatabase();
                const auto name = db->GetItemName(ItemType::Asset, *placeId).value_or("Place " + std::to_string(*placeId));
                const auto title = gApp->GetCore()->GetRegistry()->GetKeyValue<std::string>("emu.branding.title");
                HostedPlace place{title.value_or("noobWarrior"), name, engine.Version, *placeId, gamePort};
                gApp->PrepareRoom(master, mVisibility->currentData().toString(), place);
            }
            gApp->LaunchEngine({
                .Engine = engine,
                .Port = gamePort,
                .PlaceId = placeId.value(),
                .LaunchSide = EngineSide::Server
            });
        } else {
            QMessageBox::critical(this, "Error", "You are trying to start a server without a selected engine.");
        }
        
        close();
    });

    connect(mCloseButton, &QPushButton::clicked, [this]() {
        close();
    });
}

void HostServerDialog::RefreshSelectedPlaceCard(QTreeWidgetItem *current) {
    if (!current) {
        mPlaceInfoCardWidget->Refresh(nullptr, 0);
        return;
    }

    EmuDb* db = mDbListWidget->GetSelectedDatabase();
    if (db == nullptr) {
        mPlaceInfoCardWidget->Refresh(nullptr, 0);
        return;
    }

    const auto issue = static_cast<UniverseTreeWidget::Issue>(current->data(0, UniverseTreeWidget::IssueRole).toInt());
    const int64_t placeId = current->data(0, UniverseTreeWidget::PlaceIdRole).toLongLong();

    if (issue == UniverseTreeWidget::Issue::NoPlaces) {
        mPlaceInfoCardWidget->ShowNotice(
            "No places in this universe",
            "This universe does not contain any places yet. Open this database in the SDK to add a Place asset to it.");
        return;
    }

    if (issue == UniverseTreeWidget::Issue::NoStartPlace) {
        if (placeId != 0) {
            mPlaceInfoCardWidget->Refresh(db, placeId,
                "No Start Place is set for this universe. Using its only place - set a Start Place in the SDK to clear this notice.");
        } else {
            mPlaceInfoCardWidget->ShowNotice(
                "No Start Place set",
                "This universe has multiple places, but none is marked as the Start Place. Expand it in the list on the left to pick a place directly, or set a Start Place in the SDK.");
        }
        return;
    }

    mPlaceInfoCardWidget->Refresh(db, placeId);
}

void HostServerDialog::SelectDatabaseAndPlace(const std::filesystem::path &dbPath, std::optional<int64_t> placeId) {
    if (!dbPath.empty()) {
        mDbListWidget->Refresh();
        for (int i = 0; i < mDbListWidget->count(); i++) {
            QListWidgetItem *item = mDbListWidget->item(i);
            EmuDb *db = reinterpret_cast<EmuDb*>(item->data(Qt::UserRole).value<quintptr>());
            if (db == nullptr)
                continue;
            std::error_code ec;
            bool match = std::filesystem::equivalent(db->GetFilePath(), dbPath, ec);
            if (ec)
                match = db->GetFilePath() == dbPath;
            if (match) {
                mDbListWidget->setCurrentRow(i);
                break;
            }
        }
    }

    if (placeId.has_value()) {
        mUniverseTreeWidget->SelectPlace(*placeId);
    } else if (mUniverseTreeWidget->topLevelItemCount() > 0) {
        mUniverseTreeWidget->setCurrentItem(mUniverseTreeWidget->topLevelItem(0));
    }
    RefreshSelectedPlaceCard(mUniverseTreeWidget->currentItem());
}

void HostServerDialog::RefreshMasterHostingState() {
    QString masterUrl = mMasterServerBox->currentData().toString();
    const bool hasMaster = !masterUrl.isEmpty();

    if (auto *model = qobject_cast<QStandardItemModel *>(mConnectivity->model())) {
        if (QStandardItem *autoItem = model->item(0))
            autoItem->setEnabled(hasMaster);
    }
    if (!hasMaster && mConnectivity->currentIndex() == 0) {
        mConnectivity->setCurrentIndex(1);
        return; // currentIndexChanged runs updateMode(), which calls RefreshMasterHostingState() again
    }

    const bool automatic = mConnectivity->currentIndex() == 0;
    const bool friends = mVisibility->currentData() == "friends";
    mVisibility->setEnabled(automatic || hasMaster);
    mRequiresAccount = false;
    mMasterSignInButton->hide();
    mPublicHintLabel->hide();
    if (!hasMaster) {
        mVisibility->setCurrentIndex(0);
        mPublicHintLabel->setStyleSheet(QString());
        mPublicHintLabel->setText("Select a master server to enable Automatic hosting, invite codes, and public listing.");
        mPublicHintLabel->show();
        return;
    }
    if (MasterHttp::IsSignedIn(masterUrl) || (!automatic && mVisibility->currentIndex() == 0))
        return;
    if (friends) {
        ApplyMasterHostingState(true, true);
        return;
    }
    mPublicHintLabel->setText("Checking this master server's hosting policy...");
    mPublicHintLabel->show();
    QString pending = masterUrl;
    MasterHttp::Get(this, masterUrl, "/fed/v1/info", [this, pending](const MasterResponse &response) {
        // The user may have picked a different master while this was in flight.
        if (mMasterServerBox->currentData().toString() != pending || MasterHttp::IsSignedIn(pending) ||
            mVisibility->currentData() == "friends" || (mConnectivity->currentIndex() == 1 && mVisibility->currentIndex() == 0))
            return;

        if (!response.Ok) {
            ApplyMasterHostingState(false, false);
            return;
        }

        nlohmann::json info = nlohmann::json::parse(response.Body, nullptr, false);
        if (info.is_discarded() || !info.is_object()) {
            ApplyMasterHostingState(false, false);
            return;
        }

        ApplyMasterHostingState(true, info.value("RequiresAccountToHost", false));
    });
}

void HostServerDialog::ApplyMasterHostingState(bool reachable, bool requiresAccount) {
    mRequiresAccount = requiresAccount;
    mPublicHintLabel->setStyleSheet(WarningNoticeStyle(palette()));
    mPublicHintLabel->setText(reachable ? "Sign in to this master server to host with this visibility."
                                        : "Could not check this master server's hosting policy.");
    mPublicHintLabel->setVisible(!reachable || requiresAccount);
    mMasterSignInButton->setVisible(requiresAccount);
}

void HostServerDialog::PromptMasterSignIn() {
    QString masterUrl = mMasterServerBox->currentData().toString();
    if (masterUrl.isEmpty())
        return;

    MasterLoginDialog dialog(this, "Sign in to host",
                             "Use your account on the selected master server.",
                             masterUrl, false);
    if (dialog.exec() != QDialog::Accepted)
        return;

    mMasterSignInButton->setEnabled(false);
    mPublicHintLabel->setStyleSheet(QString());
    mPublicHintLabel->setText("Signing in...");

    MasterHttp::SignIn(this, dialog.MasterUrl(), dialog.Username(), dialog.Password(), [this](bool ok) {
        mMasterSignInButton->setEnabled(true);
        if (!ok) {
            mPublicHintLabel->setStyleSheet(WarningNoticeStyle(palette()));
            mPublicHintLabel->setText("That master server rejected those credentials.");
            return;
        }
        RefreshMasterHostingState();

    });
}

void HostServerDialog::ApplyMasterServerSelection() {
    auto *registry = gApp->GetCore()->GetRegistry();
    QString masterUrl = mMasterServerBox->currentData().toString();

    registry->SetKeyValue<std::string>("emu.hosting.connectivity", mConnectivity->currentData().toString().toStdString());
    registry->SetKeyValue<std::string>("emu.hosting.visibility", mVisibility->currentData().toString().toStdString());

    if (masterUrl.isEmpty()) {
        registry->SetKeyValue<std::string>("emu.auth.type", "master");
        registry->SetKeyValue<bool>("emu.master.announce", false);
        registry->Save();
        return;
    }

    registry->SetKeyValue<std::string>("emu.auth.type", "slave");
    registry->SetKeyValue<std::string>("emu.auth.master", masterUrl.toStdString());
    // Slave mode is meaningless with the auth surface bypassed, so turn it on with the mode.
    registry->SetKeyValue<bool>("emu.auth.enabled", true);
    registry->SetKeyValue<bool>("emu.master.announce", mConnectivity->currentIndex() == 1 && mVisibility->currentData() == "public");
    registry->Save();
}
