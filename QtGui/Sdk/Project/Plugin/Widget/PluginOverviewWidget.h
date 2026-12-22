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
// File: PluginOverviewWidget.h
// Description: Overview and visual manifest editor tab for a PluginProject.
#pragma once

#include <NoobWarrior/Permission.h>

#include <QCheckBox>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWidget>

#include <set>
#include <string>
#include <vector>

namespace NoobWarrior {
class PluginProject;

class PluginOverviewWidget : public QWidget {
    Q_OBJECT
public:
    explicit PluginOverviewWidget(PluginProject *project, QWidget *parent = nullptr);

    void Refresh();
    bool CommitManifestEdits();

    void PromptAddAutorunScript();
    void PromptAddDataModel();
    void ExportAsArchive();
    void UnpackToFolder();
    void ReloadInEmulator();
    // Reloads the enabled copy if the user turned that on. Leaves it running if the change is broken.
    void ReloadAfterChange();
protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
private:
    void InitWidgets();
    void InitMetadataBox();
    void InitStructureBox();
    void InitPermissionsBox();
    void InitPackagingBox();

    void ShowIcon(const std::string &iconRelPath);
    void ChangeIcon();
    void ResetIcon();
    void ToggleEnableInEmulator();
    bool IsInPluginsFolder() const;
    class Plugin* FindMountedCopy() const;
    void DisableInEmulator(class Plugin *mounted);
    void UpdateProblemsLabel(bool manifestParsed, const QString &parseError);
    void RebuildStructureLinks(const struct PluginManifest *manifest);

    PluginProject *mProject { nullptr };
    bool mRefreshing { false };
    bool mCommitting { false };
    std::set<std::string> mStoredPermissions;

    QVBoxLayout *mTopLayout { nullptr };
    QGridLayout *mGridLayout { nullptr };

    QLabel *mTitleHeader { nullptr };
    QLabel *mPathHeader { nullptr };
    QLabel *mManifestErrorLabel { nullptr };

    QLabel *mIconLabel { nullptr };
    QPushButton *mChangeIconButton { nullptr };
    QPushButton *mResetIconButton { nullptr };
    QLineEdit *mIdentifierField { nullptr };
    QLineEdit *mTitleField { nullptr };
    QLineEdit *mVersionField { nullptr };
    QLineEdit *mAuthorsField { nullptr };
    QPlainTextEdit *mDescriptionField { nullptr };

    QLabel *mSummaryLabel { nullptr };
    QVBoxLayout *mStructureLinksLayout { nullptr };
    QPushButton *mEditRawManifestButton { nullptr };
    QPushButton *mAddAutorunButton { nullptr };
    QPushButton *mAddDataModelButton { nullptr };

    std::vector<std::pair<Permission, QCheckBox*>> mPermissionChecks;

    QLabel *mFormatLabel { nullptr };
    QLabel *mMountStatusLabel { nullptr };
    QPushButton *mEnableToggleButton { nullptr };
    QPushButton *mReloadPluginButton { nullptr };
    QCheckBox *mReloadOnChangeCheck { nullptr };
    QPushButton *mExportArchiveButton { nullptr };
    QPushButton *mUnpackFolderButton { nullptr };
};
}
