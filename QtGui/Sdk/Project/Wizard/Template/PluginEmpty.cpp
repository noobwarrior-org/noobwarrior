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
// File: PluginEmpty.cpp
// Started by: Hattozo
// Started on: 2/2/2026
// Description: Wizard page for creating a new plugin (.nwp ArchiveDbFileSystem or unpacked folder).
#include "PluginEmpty.h"
#include "../ProjectWizard.h"
#include "Application.h"
#include "Sdk/Sdk.h"
#include "Sdk/Project/Plugin/PluginManifest.h"
#include "Sdk/Project/Plugin/PluginProject.h"
#include "Style/FluentIcon.h"

#include <NoobWarrior/Paths.h>

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QRegularExpression>

#include <filesystem>
#include <fstream>

using namespace NoobWarrior;

namespace {
QString ServerScriptPath(const QString &identifier) {
    const QString name = QString::fromStdString(PluginManifest::ScriptNameFromIdentifier(identifier.trimmed().toStdString()));
    return QString("datamodel/ServerScriptService/%1.server.luau").arg(name);
}
}

PluginEmptyIntroPage::PluginEmptyIntroPage(QWidget *parent) : TemplatePage(parent) {
    setTitle("New Plugin");
    setSubTitle("Set your plugin's title, identifier, storage format, and starter structure.");

    mMainLayout = new QVBoxLayout(this);
    mFormLayout = new QFormLayout();
    mMainLayout->addLayout(mFormLayout);

    mTitleEdit = new QLineEdit(this);
    mTitleEdit->setPlaceholderText("My Cool Plugin");
    mTitleEdit->setClearButtonEnabled(true);
    mFormLayout->addRow("Title", mTitleEdit);

    mIdentifierEdit = new QLineEdit(this);
    mIdentifierEdit->setPlaceholderText("my_cool_plugin@example.com");
    mIdentifierEdit->setClearButtonEnabled(true);
    mFormLayout->addRow("Identifier", mIdentifierEdit);

    mFormatCombo = new QComboBox(this);
    mFormatCombo->addItem("Folder (plain files, works with Git and other editors)", 1);
    mFormatCombo->addItem("Plugin Archive (single .nwp file)", 0);
    mFormatCombo->setToolTip("A folder can be exported as a .nwp file whenever you want to share it.");
    mFormLayout->addRow("Format", mFormatCombo);

    auto *pathRow = new QHBoxLayout();
    mPathEdit = new QLineEdit(this);
    mPathEdit->setText(QString::fromStdString((gApp->GetCore()->GetUserDataDir() / NW_PATH_PLUGINS).string()));
    auto *browseBtn = new QPushButton("Browse...", this);
    pathRow->addWidget(mPathEdit, 1);
    pathRow->addWidget(browseBtn);
    mFormLayout->addRow("Location", pathRow);

    mDescriptionEdit = new QPlainTextEdit(this);
    mDescriptionEdit->setPlaceholderText("A brief description of what this plugin does.");
    mDescriptionEdit->setMaximumHeight(68);
    mFormLayout->addRow("Description", mDescriptionEdit);

    mAuthorEdit = new QLineEdit(this);
    QString defaultAuthor = qgetenv("USER");
    if (defaultAuthor.isEmpty())
        defaultAuthor = qgetenv("USERNAME");
    mAuthorEdit->setText(defaultAuthor);
    mFormLayout->addRow("Author", mAuthorEdit);

    mIconFrame = new QFrame(this);
    mIconFrame->setFrameShape(QFrame::Box);
    mIconFrame->setFrameShadow(QFrame::Sunken);
    mIconFrameLayout = new QVBoxLayout(mIconFrame);
    mIconFrameLayout->setAlignment(Qt::AlignCenter);

    mIcon = new QLabel(this);
    mIcon->setPixmap(FluentIcon("puzzle_piece").pixmap(64, 64));
    mIcon->setProperty("path", "");
    mIcon->setAlignment(Qt::AlignCenter);

    mChangeIconButton = new QPushButton("Choose Icon...", this);
    mIconFrameLayout->addWidget(mIcon);
    mIconFrameLayout->addWidget(mChangeIconButton);
    mFormLayout->addRow("Icon", mIconFrame);

    mIncludeAutorunCheck = new QCheckBox("Include host autorun script (luau/main.luau)", this);
    mIncludeAutorunCheck->setChecked(true);
    mMainLayout->addWidget(mIncludeAutorunCheck);

    mIncludeDataModelCheck = new QCheckBox(this);
    mIncludeDataModelCheck->setChecked(true);
    mMainLayout->addWidget(mIncludeDataModelCheck);
    const auto updateServerScriptLabel = [this]() {
        mIncludeDataModelCheck->setText(QString("Include DataModel folder (%1)")
            .arg(ServerScriptPath(mIdentifierEdit->text())));
    };
    connect(mIdentifierEdit, &QLineEdit::textChanged, this, updateServerScriptLabel);
    updateServerScriptLabel();

    connect(mChangeIconButton, &QPushButton::clicked, this, [this]() {
        QString filePath = QFileDialog::getOpenFileName(this, "Select Icon", QDir::currentPath(),
            "Image Files (*.png *.jpg *.jpeg *.bmp *.gif)");
        if (filePath.isEmpty())
            return;
        QImage image(filePath);
        if (image.isNull()) {
            QMessageBox::critical(this, "Error", "Unable to read the selected image file.");
            return;
        }
        mIcon->setProperty("path", filePath);
        mIcon->setPixmap(QPixmap::fromImage(image).scaled(64, 64, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    });

    connect(mTitleEdit, &QLineEdit::textChanged, this, [this]() {
        if (!mIdentifierEditedManually) {
            QString slug = mTitleEdit->text().trimmed().toLower().replace(" ", "_");
            slug.remove(QRegularExpression("[^a-z0-9_-]"));
            if (!slug.isEmpty()) {
                QString author = mAuthorEdit->text().trimmed().toLower();
                author.remove(QRegularExpression("[^a-z0-9_.-]"));
                if (author.isEmpty())
                    author = "example.com";
                mIdentifierEdit->setText(QString("%1@%2").arg(slug, author));
            }
        }
        if (!mPathEditedManually)
            UpdatePathFromTitle();
        emit completeChanged();
    });

    connect(mIdentifierEdit, &QLineEdit::textEdited, this, [this]() {
        mIdentifierEditedManually = true;
        emit completeChanged();
    });
    connect(mIdentifierEdit, &QLineEdit::textChanged, this, &PluginEmptyIntroPage::completeChanged);

    connect(mFormatCombo, &QComboBox::currentIndexChanged, this, [this](int) {
        if (!mPathEditedManually)
            UpdatePathFromTitle();
        emit completeChanged();
    });

    connect(mPathEdit, &QLineEdit::textEdited, this, [this]() {
        mPathEditedManually = true;
        emit completeChanged();
    });
    connect(mPathEdit, &QLineEdit::textChanged, this, &PluginEmptyIntroPage::completeChanged);

    connect(browseBtn, &QPushButton::clicked, this, [this]() {
        const bool isFolder = mFormatCombo->currentData().toInt() == 1;
        QString start = mPathEdit->text().trimmed();
        if (start.isEmpty())
            start = QString::fromStdString((gApp->GetCore()->GetUserDataDir() / NW_PATH_PLUGINS).string());

        if (isFolder) {
            QString dir = QFileDialog::getExistingDirectory(this, "Select Parent Folder", start);
            if (!dir.isEmpty()) {
                QString slug = mTitleEdit->text().trimmed().toLower().replace(" ", "_");
                slug.remove(QRegularExpression("[^a-z0-9_-]"));
                if (slug.isEmpty()) slug = "plugin";
                mPathEditedManually = true;
                mPathEdit->setText(QDir(dir).filePath(slug));
            }
        } else {
            QString file = QFileDialog::getSaveFileName(this, "Save Plugin Archive As", start,
                "noobWarrior Plugin Archive (*.nwp *.sqlar)");
            if (!file.isEmpty()) {
                if (!file.endsWith(".nwp", Qt::CaseInsensitive) && !file.endsWith(".sqlar", Qt::CaseInsensitive))
                    file += ".nwp";
                mPathEditedManually = true;
                mPathEdit->setText(file);
            }
        }
    });
}

void PluginEmptyIntroPage::UpdatePathFromTitle() {
    std::filesystem::path dir = gApp->GetCore()->GetUserDataDir() / NW_PATH_PLUGINS;
    QString slug = mTitleEdit->text().trimmed().toLower().replace(" ", "_");
    slug.remove(QRegularExpression("[\\\\/:*?\"<>|]"));
    if (slug.isEmpty())
        slug = "my_plugin";

    const bool isFolder = mFormatCombo->currentData().toInt() == 1;
    std::filesystem::path candidate = isFolder
        ? dir / slug.toStdString()
        : dir / (slug.toStdString() + ".nwp");

    int suffix = 2;
    std::error_code ec;
    while (std::filesystem::exists(candidate, ec) && suffix < 1000) {
        candidate = isFolder
            ? dir / (slug.toStdString() + "_" + std::to_string(suffix++))
            : dir / (slug.toStdString() + "_" + std::to_string(suffix++) + ".nwp");
    }
    mPathEdit->setText(QString::fromStdString(candidate.string()));
}

bool PluginEmptyIntroPage::validatePage() {
    if (!isComplete())
        return false;
    if (!TemplatePage::validatePage())
        return false;

    auto *sdk = dynamic_cast<Sdk*>(wizard()->parent());
    if (sdk == nullptr) {
        gApp->GetCore()->Out("PluginEmptyIntroPage", "Failed to create project: Sdk is not a parent of wizard");
        return false;
    }

    const bool isFolder = mFormatCombo->currentData().toInt() == 1;
    const std::filesystem::path outPath(mPathEdit->text().trimmed().toStdString());

    std::error_code ec;
    if (isFolder) {
        if (!std::filesystem::create_directories(outPath, ec) && ec) {
            QMessageBox::critical(this, "Cannot Create Plugin",
                QString("Could not create plugin folder:\n%1").arg(QString::fromStdString(ec.message())));
            return false;
        }
    } else if (outPath.has_parent_path()) {
        std::filesystem::create_directories(outPath.parent_path(), ec);
    }

    auto *project = new PluginProject(outPath.string(), /*createNewArchive=*/!isFolder);
    if (project->Fail()) {
        QMessageBox::critical(this, "Cannot Create Plugin",
            QString("Failed to create the plugin project.\n%1").arg(project->GetFailMsg()));
        delete project;
        return false;
    }

    VirtualFileSystem *vfs = project->GetVfs();

    PluginManifest manifest;
    manifest.Identifier = mIdentifierEdit->text().trimmed().toStdString();
    manifest.Title = mTitleEdit->text().trimmed().toStdString();
    manifest.Version = "v1.0";
    manifest.Description = mDescriptionEdit->toPlainText().toStdString();
    if (!mAuthorEdit->text().trimmed().isEmpty())
        manifest.Authors.push_back(mAuthorEdit->text().trimmed().toStdString());

    const QString iconPath = mIcon->property("path").toString();
    if (!iconPath.isEmpty()) {
        std::ifstream file(iconPath.toStdString(), std::ios::binary);
        if (file.is_open()) {
            std::vector<unsigned char> buffer((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            QString ext = QFileInfo(iconPath).suffix().toLower();
            if (ext.isEmpty()) ext = "png";
            manifest.Icon = "icon." + ext.toStdString();
            vfs->WriteFile("/" + manifest.Icon, buffer);
        }
    }

    if (mIncludeAutorunCheck->isChecked()) {
        manifest.Autorun.push_back("luau/main.luau");
        const std::string mainSrc =
            "-- Host autorun script for " + manifest.Title + "\n"
            "print(" + PluginManifest::QuoteLuaString("[" + manifest.Title + "] Plugin loaded!") + ")\n";
        vfs->WriteFile("/luau/main.luau", std::vector<unsigned char>(mainSrc.begin(), mainSrc.end()));
    }

    if (mIncludeDataModelCheck->isChecked()) {
        manifest.DataModels.push_back({ "datamodel", "Server", true });
        const std::string serverSrc =
            "-- Runs inside hosted game servers under ServerScriptService\n"
            "print(" + PluginManifest::QuoteLuaString("[" + manifest.Title + "] Server script running!") + ")\n";
        vfs->WriteFile("/" + ServerScriptPath(mIdentifierEdit->text()).toStdString(),
                       std::vector<unsigned char>(serverSrc.begin(), serverSrc.end()));
    }

    const std::string manifestLua = PluginManifest::SerializeToLua(manifest);
    vfs->WriteFile("/manifest.luau", std::vector<unsigned char>(manifestLua.begin(), manifestLua.end()));

    project->Save();
    sdk->AddProject(project);
    return true;
}

bool PluginEmptyIntroPage::isComplete() const {
    if (mTitleEdit->text().trimmed().isEmpty() || mIdentifierEdit->text().trimmed().isEmpty())
        return false;
    QString pathStr = mPathEdit->text().trimmed();
    if (pathStr.isEmpty())
        return false;
    std::error_code ec;
    if (std::filesystem::exists(std::filesystem::path(pathStr.toStdString()), ec))
        return false;
    return true;
}

int PluginEmptyIntroPage::nextId() const {
    return -1;
}

QString PluginEmptyIntroPage::GetName() {
    return "Empty Plugin";
}

QString PluginEmptyIntroPage::GetDescription() {
    return "Creates a new noobWarrior plugin (a folder or a .nwp archive) with a manifest, optional host Luau scripts, and a Rojo-shaped DataModel tree.";
}

QIcon PluginEmptyIntroPage::GetIcon() {
    return FluentIcon("puzzle_piece");
}
