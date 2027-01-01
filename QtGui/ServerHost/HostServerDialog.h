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
// File: HostServerDialog.h
// Started by: Hattozo
// Started on: 11/6/2025
// Description: Dialog that allows for starting a Roblox game server
#pragma once
#include <NoobWarrior/EmuDb/EmuDb.h>

#include "Sdk/EmuDbListWidget.h"
#include "Sdk/Item/ItemListWidget.h"
#include "Sdk/Item/UniverseTreeWidget.h"
#include "PlaceInfoCardWidget.h"

#include <QComboBox>
#include <QDialog>
#include <QHBoxLayout>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QFrame>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QFormLayout>
#include <QCheckBox>
#include <QComboBox>

#include <filesystem>
#include <optional>

namespace NoobWarrior {
class HostServerDialog : public QDialog {
    Q_OBJECT
public:
    HostServerDialog(QWidget* parent = nullptr);
    void SelectDatabaseAndPlace(const std::filesystem::path &dbPath, std::optional<int64_t> placeId = std::nullopt);
private:
    void InitWidgets();
    void RefreshSelectedPlaceCard(QTreeWidgetItem *current);
    QVBoxLayout* mLayout;
    QHBoxLayout* mMainLayout;

    EmuDbListWidget* mDbListWidget { nullptr };
    QPushButton* mManageDatabasesButton { nullptr };
    UniverseTreeWidget* mUniverseTreeWidget { nullptr };
    PlaceInfoCardWidget* mPlaceInfoCardWidget { nullptr };

    QFrame* mServerSettingsFrame;
    QVBoxLayout* mServerSettingsLayout;
    QFormLayout* mServerSettingsFormLayout;
    QLabel* mServerSettingsInfoLabel;
    QLabel* mServerSettingsBrowserInfoLabel;
    QLabel* mServerSettingsVcInfoLabel;
    
    void ApplyMasterServerSelection();
    void RefreshMasterHostingState();
    void ApplyMasterHostingState(bool reachable, bool requiresAccount);
    void PromptMasterSignIn();

    QLineEdit* mPortInput;
    QComboBox* mMasterServerBox;
    QComboBox *mConnectivity;
    QComboBox *mVisibility;
    bool mRequiresAccount{false};
    bool mVoiceEnabled{false};
    QLabel* mPublicHintLabel;
    QPushButton* mMasterSignInButton;

    QComboBox* mEngineCombo;
    QDialogButtonBox* mButtonBox;
    QPushButton* mStartServer;
    QPushButton* mCloseButton;
};
}