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
// File: ServerEmulatorPage.h
// Started by: Hattozo
// Started on: 7/24/2025
// Description:
#pragma once
#include "SettingsPage.h"
#include "Sdk/EmuDbComboBox.h"

#include <QFormLayout>
#include <QLineEdit>
#include <QIntValidator>
#include <QCheckBox>
#include <QComboBox>

namespace NoobWarrior {
class ServerEmulatorPage : public SettingsPage {
public:
    ServerEmulatorPage(QWidget *parent = nullptr);
    const QString GetTitle() override;
    const QString GetDescription() override;
    const QIcon GetIcon() override;
    void Deserialize(Registry* reg) override;
    void Serialize(Registry* reg) override;
protected:
    void InitWidgets();
    void UpdateAuthSlaveFieldState();
    void UpdateVolunteerFieldState();
private:
    QFormLayout* mForm;
    QLineEdit* mHttpsPortInput;
    QLineEdit* mHttpPortInput;
    QLineEdit* mPublicUrlInput;
    QCheckBox* mAssetGrabInput;
    QCheckBox* mHeadlessServersInput;
    EmuDbComboBox* mSaveDbDropdown;

    // Server authentication (hosting).
    QCheckBox* mAuthEnabledInput;
    QComboBox* mAuthTypeInput;
    QLineEdit* mAuthMasterUrlInput;
    QCheckBox* mAuthFederatedLoginInput;
    QCheckBox* mAuthAllowGuestsInput;
    QCheckBox* mAuthPasswordBasedInput;
    QComboBox* mAuthRegistrationInput;
    QLineEdit* mAuthTicketTtlInput;

    QCheckBox* mAnnounceInput;
    QCheckBox* mAutoDownloadEnginesInput;
    QCheckBox* mVolunteerInput;
    QLineEdit* mVolunteerMastersInput;
    QComboBox* mVolunteerTrustInput;
    QLineEdit* mVolunteerMaxServersInput;
    QLineEdit* mVolunteerMaxDbInput;
};
}
