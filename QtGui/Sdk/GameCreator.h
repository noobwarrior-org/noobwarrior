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
// File: GameCreator.h
// Description: Shared helpers and dialog for creating a playable Game (Universe + Start Place) in an EmuDb.
#pragma once

#include <NoobWarrior/EmuDb/EmuDb.h>

#include <QCheckBox>
#include <QDialog>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QString>

#include <cstdint>
#include <optional>
#include <string>

namespace NoobWarrior {
class Sdk;

struct PlaceCreateSpec {
    QString Name;
    QString Description;
    QString RbxlFilePath;
    QString CustomImagePath;
    bool AutoRenderThumbnail { true };
    int64_t MaxPlayers { 16 };
};

struct GameCreateResult {
    int64_t UniverseId { 0 };
    int64_t PlaceId { 0 };
};

namespace GameBuilder {
    int64_t GenerateUniqueItemId(EmuDb *db, ItemType type);

    std::optional<int64_t> CreateImageAssetFromFile(EmuDb *db, const QString &filePath,
                                                    std::string *errorOut = nullptr);

    std::optional<int64_t> CreatePlaceAsset(EmuDb *db, const PlaceCreateSpec &spec,
                                            std::string *errorOut = nullptr);

    std::optional<GameCreateResult> CreateGameInDb(EmuDb *db, const PlaceCreateSpec &spec,
                                                   std::string *errorOut = nullptr);
}

class AddGameDialog : public QDialog {
    Q_OBJECT
public:
    AddGameDialog(EmuDb *db, Sdk *sdk, const QString &initialRbxlPath = QString(), QWidget *parent = nullptr);

    std::optional<GameCreateResult> GetResult() const { return mResult; }
private:
    void OnCreate();
    void UpdateCreateEnabled();

    EmuDb *mDb { nullptr };
    Sdk *mSdk { nullptr };
    std::optional<GameCreateResult> mResult;

    QLineEdit *mNameEdit { nullptr };
    QPlainTextEdit *mDescriptionEdit { nullptr };
    QLineEdit *mRbxlPathEdit { nullptr };
    QLineEdit *mImagePathEdit { nullptr };
    QCheckBox *mAutoRenderCheck { nullptr };
    QCheckBox *mBackupAssetsCheck { nullptr };
    QPushButton *mCreateButton { nullptr };
};
}
