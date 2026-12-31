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
// File: ServerEmulatorPage.cpp
// Started by: Hattozo
// Started on: 7/24/2025
// Description:
#include "ServerEmulatorPage.h"
#include "Application.h"
#include "Style/FluentIcon.h"
#include "Sdk/EmuDbComboBox.h"

#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/Lua/LuaState.h>

#include <QLabel>
#include <QMessageBox>
#include <QScrollArea>
#include <QWidget>

using namespace NoobWarrior;

ServerEmulatorPage::ServerEmulatorPage(QWidget *parent) : SettingsPage(parent) {
    Init();
    InitWidgets();
}

void ServerEmulatorPage::InitWidgets() {
    mForm = new QFormLayout();

    mHttpsPortInput = new QLineEdit();
    mHttpsPortInput->setValidator(new QIntValidator(0, 65535, this));
    mForm->addRow("HTTPS Port", mHttpsPortInput);

    mHttpPortInput = new QLineEdit();
    mHttpPortInput->setValidator(new QIntValidator(0, 65535, this));
    mForm->addRow("HTTP Port", mHttpPortInput);

    mPublicUrlInput = new QLineEdit();
    mPublicUrlInput->setPlaceholderText("https://emu.example.com (optional, for reverse proxies / tunnels)");
    mForm->addRow("Public URL", mPublicUrlInput);

    QFrame* line = new QFrame();
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Sunken);
    mForm->addRow(line);

    mAssetGrabInput = new QCheckBox();
    mForm->addRow("Asset Grab Mode", mAssetGrabInput);

    mSaveDbDropdown = new EmuDbComboBox(EmuDbComboBox::Mode::ShowMounted);
    mForm->addRow("Save to Database", mSaveDbDropdown);

    auto *backupModeInfo = new QLabel("When enabled, any asset that is retrieved from Roblox services will be downloaded and saved to a database of your choice.");
    backupModeInfo->setWordWrap(true);
    mForm->addRow(backupModeInfo);

    QFrame* serversLine = new QFrame();
    serversLine->setFrameShape(QFrame::HLine);
    serversLine->setFrameShadow(QFrame::Sunken);
    mForm->addRow(serversLine);
    mForm->addRow(new QLabel("<b>Game Servers</b>"));

    mHeadlessServersInput = new QCheckBox();
    mForm->addRow("Show a status window instead of the engine", mHeadlessServersInput);

    auto *headlessInfo = new QLabel("Game servers run by Studio (Local RCC) or RCCService start hidden, and Studio servers without graphics where the Studio build allows it. A server status window shows each one's output and players and runs commands on it. Turn this off to see the engine's own window instead.");
    headlessInfo->setWordWrap(true);
    mForm->addRow(headlessInfo);

    // --- Authentication (hosting) ---
    QFrame* authLine = new QFrame();
    authLine->setFrameShape(QFrame::HLine);
    authLine->setFrameShadow(QFrame::Sunken);
    mForm->addRow(authLine);
    mForm->addRow(new QLabel("<b>Authentication</b>"));

    mAuthEnabledInput = new QCheckBox();
    mForm->addRow("Require authentication to join", mAuthEnabledInput);

    mAuthTypeInput = new QComboBox();
    mAuthTypeInput->addItem("Master (I authenticate players)", "master");
    mAuthTypeInput->addItem("Slave (a master server authenticates players)", "slave");
    mForm->addRow("Authentication mode", mAuthTypeInput);

    mAuthMasterUrlInput = new QLineEdit();
    mAuthMasterUrlInput->setPlaceholderText("https://master.example.com");
    mForm->addRow("Master server URL", mAuthMasterUrlInput);

    mAuthFederatedLoginInput = new QCheckBox();
    mForm->addRow("Allow logins from other federated masters", mAuthFederatedLoginInput);

    mAuthAllowGuestsInput = new QCheckBox();
    mForm->addRow("Allow guests", mAuthAllowGuestsInput);

    mAuthPasswordBasedInput = new QCheckBox();
    mForm->addRow("Password-based login", mAuthPasswordBasedInput);

    mAuthRegistrationInput = new QComboBox();
    mAuthRegistrationInput->addItem("Open (anybody can register)", "open");
    mAuthRegistrationInput->addItem("Invite only (requires an invite key)", "invite");
    mAuthRegistrationInput->addItem("Closed (only staff can add accounts)", "closed");
    mForm->addRow("Account registration", mAuthRegistrationInput);

    mAuthTicketTtlInput = new QLineEdit();
    mAuthTicketTtlInput->setValidator(new QIntValidator(1, 86400, this));
    mForm->addRow("Join ticket lifetime (seconds)", mAuthTicketTtlInput);

    connect(mAuthTypeInput, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        UpdateAuthSlaveFieldState();
    });

    QFrame* hostingLine = new QFrame();
    hostingLine->setFrameShape(QFrame::HLine);
    hostingLine->setFrameShadow(QFrame::Sunken);
    mForm->addRow(hostingLine);
    mForm->addRow(new QLabel("<b>Hosting for others</b>"));

    mAnnounceInput = new QCheckBox("List my hosted games publicly");
    mForm->addRow(mAnnounceInput);
    auto *announceInfo = new QLabel("Lists the games in your mounted databases, and your running servers, on the master server above. "
        "Nothing is downloaded: only databases you mounted yourself are listed. A listed game that matches a Workshop game "
        "also shows up on that game's page.");
    announceInfo->setWordWrap(true);
    mForm->addRow(announceInfo);

    mAutoDownloadEnginesInput = new QCheckBox("Allow joining players to download engines");
    mForm->addRow(mAutoDownloadEnginesInput);
    auto *autoDownloadInfo = new QLabel("Lets players joining your game servers download a matching Roblox engine from this computer if they do not have one installed.");
    autoDownloadInfo->setWordWrap(true);
    mForm->addRow(autoDownloadInfo);

    mVolunteerInput = new QCheckBox("Volunteer to host Workshop games on demand");
    mForm->addRow(mVolunteerInput);
    auto *volunteerInfo = new QLabel("Lets the master servers below ask this computer to download a signed Workshop game "
        "and run a server for it when a player presses Play and nobody else is hosting it. Only turn this on if you are "
        "comfortable running games other people uploaded.");
    volunteerInfo->setWordWrap(true);
    mForm->addRow(volunteerInfo);

    mVolunteerMastersInput = new QLineEdit();
    mVolunteerMastersInput->setPlaceholderText("https://master.example.com, https://other.example.com");
    mForm->addRow("Accept jobs from", mVolunteerMastersInput);

    mVolunteerTrustInput = new QComboBox();
    mVolunteerTrustInput->addItem("Games uploaded to those masters", "master_only");
    mVolunteerTrustInput->addItem("Only games their admins verified", "verified_only");
    mVolunteerTrustInput->addItem("Games from masters they federate with", "federated");
    mForm->addRow("Games to host", mVolunteerTrustInput);

    mVolunteerMaxServersInput = new QLineEdit();
    mVolunteerMaxServersInput->setValidator(new QIntValidator(1, 64, this));
    mForm->addRow("Most servers at once", mVolunteerMaxServersInput);

    mVolunteerMaxDbInput = new QLineEdit();
    mVolunteerMaxDbInput->setValidator(new QIntValidator(1, 1048576, this));
    mForm->addRow("Largest game (MB)", mVolunteerMaxDbInput);

    connect(mAnnounceInput, &QCheckBox::toggled, this, [this]() { UpdateAuthSlaveFieldState(); });
    connect(mVolunteerInput, &QCheckBox::toggled, this, [this]() { UpdateVolunteerFieldState(); });

    // The page is long, so keep it scrollable below the fixed title/description.
    auto* content = new QWidget();
    content->setLayout(mForm);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(content);
    Layout->addWidget(scroll);
}

void ServerEmulatorPage::UpdateAuthSlaveFieldState() {
    bool slave = mAuthTypeInput->currentData().toString() == "slave";
    // Listing games publicly also goes to this master.
    mAuthMasterUrlInput->setEnabled(slave || mAnnounceInput->isChecked());
    mAuthFederatedLoginInput->setEnabled(slave);
}

void ServerEmulatorPage::UpdateVolunteerFieldState() {
    const bool on = mVolunteerInput->isChecked();
    mVolunteerMastersInput->setEnabled(on);
    mVolunteerTrustInput->setEnabled(on);
    mVolunteerMaxServersInput->setEnabled(on);
    mVolunteerMaxDbInput->setEnabled(on);
}

const QString ServerEmulatorPage::GetTitle() {
    return "Server Emulator";
}

const QString ServerEmulatorPage::GetDescription() {
    return "Used for modifying the state of the server emulator that noobWarrior runs in the background. If you don't know what that is, it basically emulates the Roblox website.";
}

const QIcon ServerEmulatorPage::GetIcon() {
    return FluentIcon("server", ":/images/silk/drive_web.png");
}

void ServerEmulatorPage::Deserialize(Registry* reg) {
    mHttpsPortInput->setText(QString::number(reg->GetKeyValue<uint16_t>("emu.https_port").value_or(53640)));
    mHttpPortInput->setText(QString::number(reg->GetKeyValue<uint16_t>("emu.http_port").value_or(8080)));
    mPublicUrlInput->setText(QString::fromStdString(reg->GetKeyValue<std::string>("emu.public_url").value_or("")));
    mAssetGrabInput->setChecked(reg->GetKeyValue<bool>("emu.asset_grab_mode").value_or(false));
    mHeadlessServersInput->setChecked(reg->GetKeyValue<bool>("emu.servers.headless").value_or(true));
    auto dbFilePath = reg->GetKeyValue<std::string>("emu.asset_grab_db");
    if (dbFilePath.has_value()) {
        EmuDb* db = gApp->GetCore()->GetEmuDbManager()->GetDbFromFilePath(dbFilePath.value());
        if (db != nullptr)
            mSaveDbDropdown->SetDatabase(db);
    }

    mAuthEnabledInput->setChecked(reg->GetKeyValue<bool>("emu.auth.enabled").value_or(false));
    std::string authType = reg->GetKeyValue<std::string>("emu.auth.type").value_or("master");
    mAuthTypeInput->setCurrentIndex(authType == "slave" ? 1 : 0);
    mAuthMasterUrlInput->setText(QString::fromStdString(reg->GetKeyValue<std::string>("emu.auth.master").value_or("")));
    mAuthFederatedLoginInput->setChecked(reg->GetKeyValue<bool>("emu.auth.federated_login").value_or(true));
    mAuthAllowGuestsInput->setChecked(reg->GetKeyValue<bool>("emu.auth.allow_guests").value_or(false));
    mAuthPasswordBasedInput->setChecked(reg->GetKeyValue<bool>("emu.auth.password_based").value_or(true));
    const int registrationIndex = mAuthRegistrationInput->findData(QString::fromStdString(AuthUtil::RegistrationMode(reg)));
    mAuthRegistrationInput->setCurrentIndex(registrationIndex >= 0 ? registrationIndex : mAuthRegistrationInput->findData("closed"));
    mAuthTicketTtlInput->setText(QString::number(reg->GetKeyValue<int64_t>("emu.auth.ticket_ttl").value_or(120)));

    mAnnounceInput->setChecked(reg->GetKeyValue<bool>("emu.master.announce").value_or(false));
    mAutoDownloadEnginesInput->setChecked(reg->GetKeyValue<bool>("emu.auto_download_engines").value_or(true));
    mVolunteerInput->setChecked(reg->GetKeyValue<bool>("emu.volunteer.enabled").value_or(false));
    QStringList masters;
    if (auto list = reg->GetKeyValue<sol::table>("emu.volunteer.masters"))
        for (const auto &kv : *list)
            if (kv.second.is<std::string>())
                masters << QString::fromStdString(kv.second.as<std::string>());
    mVolunteerMastersInput->setText(masters.join(", "));
    const int trustIndex = mVolunteerTrustInput->findData(
        QString::fromStdString(reg->GetKeyValue<std::string>("emu.volunteer.trust_mode").value_or("master_only")));
    mVolunteerTrustInput->setCurrentIndex(trustIndex >= 0 ? trustIndex : 0);
    mVolunteerMaxServersInput->setText(QString::number(reg->GetKeyValue<int64_t>("emu.volunteer.max_concurrent_servers").value_or(2)));
    mVolunteerMaxDbInput->setText(QString::number(reg->GetKeyValue<int64_t>("emu.volunteer.max_db_size_mb").value_or(512)));
    UpdateAuthSlaveFieldState();
    UpdateVolunteerFieldState();
}

void ServerEmulatorPage::Serialize(Registry* reg) {
    uint16_t oldHttpsPort = reg->GetKeyValue<uint16_t>("emu.https_port").value_or(53640);
    reg->SetKeyValue<uint16_t>("emu.https_port", mHttpsPortInput->text().toUShort());

    uint16_t oldHttpPort = reg->GetKeyValue<uint16_t>("emu.http_port").value_or(8080);
    reg->SetKeyValue<uint16_t>("emu.http_port", mHttpPortInput->text().toUShort());
    reg->SetKeyValue<std::string>("emu.public_url", mPublicUrlInput->text().trimmed().toStdString());

    if (oldHttpsPort != mHttpsPortInput->text().toUShort() || oldHttpPort != mHttpPortInput->text().toUShort()) {
        gApp->GetCore()->RestartServerEmulator();
    }

    reg->SetKeyValue<bool>("emu.asset_grab_mode", mAssetGrabInput->isChecked());
    reg->SetKeyValue<bool>("emu.servers.headless", mHeadlessServersInput->isChecked());
    EmuDb* db = mSaveDbDropdown->GetSelectedDatabase();
    if (db != nullptr) {
        if (mAssetGrabInput->isChecked() && !db->AllowsRuntimeWrites()) {
            EmuDbManager* manager = gApp->GetCore()->GetEmuDbManager();
            const EmuDbManager::MountInfo* info = manager->GetMountInfo(db);
            QString reason = info != nullptr && !info->OwnerPluginId.empty()
                ? QString("it is provided read-only by the plugin \"%1\"")
                      .arg(QString::fromStdString(info->OwnerPluginId))
                : QString("its Mutable setting is turned off");
            QMessageBox::warning(this, "Asset Grab Mode",
                QString("\"%1\" cannot be used as the Asset Grab Mode target because %2.\n\n"
                        "Nothing would be saved. Pick a different database.")
                    .arg(QString::fromStdString(db->GetTitle().empty() ? db->GetFileName() : db->GetTitle()))
                    .arg(reason));
        }
        reg->SetKeyValue<std::string>("emu.asset_grab_db", db->GetFilePath().string());
    }

    reg->SetKeyValue<bool>("emu.auth.enabled", mAuthEnabledInput->isChecked());
    reg->SetKeyValue<std::string>("emu.auth.type", mAuthTypeInput->currentData().toString().toStdString());
    reg->SetKeyValue<std::string>("emu.auth.master", mAuthMasterUrlInput->text().trimmed().toStdString());
    reg->SetKeyValue<bool>("emu.auth.federated_login", mAuthFederatedLoginInput->isChecked());
    reg->SetKeyValue<bool>("emu.auth.allow_guests", mAuthAllowGuestsInput->isChecked());
    reg->SetKeyValue<bool>("emu.auth.password_based", mAuthPasswordBasedInput->isChecked());
    reg->SetKeyValue<std::string>("emu.auth.registration", mAuthRegistrationInput->currentData().toString().toStdString());
    if (!mAuthTicketTtlInput->text().isEmpty())
        reg->SetKeyValue<int64_t>("emu.auth.ticket_ttl", mAuthTicketTtlInput->text().toLongLong());

    reg->SetKeyValue<bool>("emu.master.announce", mAnnounceInput->isChecked());
    reg->SetKeyValue<bool>("emu.auto_download_engines", mAutoDownloadEnginesInput->isChecked());
    reg->SetKeyValue<bool>("emu.volunteer.enabled", mVolunteerInput->isChecked());
    if (LuaState *lua = gApp->GetCore()->GetLuaState()) {
        sol::table masters = lua->create_table();
        int index = 1;
        for (const QString &entry : mVolunteerMastersInput->text().split(',', Qt::SkipEmptyParts)) {
            const QString trimmed = entry.trimmed();
            if (!trimmed.isEmpty())
                masters[index++] = trimmed.toStdString();
        }
        reg->SetKeyValue<sol::table>("emu.volunteer.masters", masters);
    }
    reg->SetKeyValue<std::string>("emu.volunteer.trust_mode", mVolunteerTrustInput->currentData().toString().toStdString());
    if (!mVolunteerMaxServersInput->text().isEmpty())
        reg->SetKeyValue<int64_t>("emu.volunteer.max_concurrent_servers", mVolunteerMaxServersInput->text().toLongLong());
    if (!mVolunteerMaxDbInput->text().isEmpty())
        reg->SetKeyValue<int64_t>("emu.volunteer.max_db_size_mb", mVolunteerMaxDbInput->text().toLongLong());
}
