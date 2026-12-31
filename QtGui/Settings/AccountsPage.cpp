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
// File: AccountsPage.cpp
// Started by: Hattozo
// Started on: 7/2/2026
// Description:
#include "AccountsPage.h"
#include "Application.h"
#include "Style/FluentIcon.h"
#include "Dialog/AuthTokenDialog.h"
#include "OnlineWindow/MasterLoginDialog.h"

#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>
#include <NoobWarrior/Keychain/RbxKeychain.h>
#include <NoobWarrior/Keychain/MasterKeychain.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>

#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

#include <thread>

using namespace NoobWarrior;

AccountsPage::AccountsPage(QWidget *parent) : SettingsPage(parent) {
    Init();
    InitWidgets();
}

void AccountsPage::InitWidgets() {
    auto* content = new QWidget();
    auto* contentLayout = new QVBoxLayout(content);
    contentLayout->addWidget(BuildPrimarySection());
    contentLayout->addWidget(BuildRobloxSection());
    contentLayout->addWidget(BuildMasterSection());
    contentLayout->addWidget(BuildEmuSection());
    contentLayout->addStretch();

    // Three sections plus two lists get tall, so keep the page scrollable below the title. Never scroll
    // horizontally. The content wraps to the viewport width (tree views keep their own inner scroll).
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(content);
    Layout->addWidget(scroll);
}

// A left-aligned, word-wrapping description label (so a long line never widens the page).
static QLabel* WrapLabel(const QString& text) {
    auto* label = new QLabel(text);
    label->setWordWrap(true);
    return label;
}

static constexpr int kPrimaryKindRole = Qt::UserRole + 1;
static constexpr int kPrimaryHostRole = Qt::UserRole + 2;
static constexpr int kPrimaryPortRole = Qt::UserRole + 3;

static QString NormalizeServerUrl(QString url) {
    url = url.trimmed().toLower();
    while (url.endsWith('/'))
        url.chop(1);
    return url;
}

QWidget* AccountsPage::BuildPrimarySection() {
    auto* box = new QGroupBox("Primary server");
    auto* layout = new QVBoxLayout(box);
    layout->addWidget(WrapLabel("Your home server. Pick any master server or server emulator you're signed in to."));

    mPrimaryChoice = new QComboBox(box);
    mPrimaryChoice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    layout->addWidget(mPrimaryChoice);

    auto* buttons = new QHBoxLayout();
    auto* signInButton = new QPushButton("Sign in to a server...", box);
    mPrimarySignOut = new QPushButton("Sign out", box);
    buttons->addWidget(signInButton);
    buttons->addWidget(mPrimarySignOut);
    buttons->addStretch();
    layout->addLayout(buttons);

    mPrimaryStatus = WrapLabel("");
    layout->addWidget(mPrimaryStatus);

    connect(mPrimaryChoice, &QComboBox::activated, this, [this](int index) {
        SetPrimary(mPrimaryChoice->itemData(index).toString());
    });

    connect(signInButton, &QPushButton::clicked, this, [this]() {
        QDialog dlg(this);
        dlg.setWindowTitle("Sign in to a server");
        dlg.setMinimumWidth(400);
        auto* form = new QFormLayout(&dlg);
        form->addRow(WrapLabel("A master server or a server emulator. Once you're signed in, it becomes your primary server."));
        auto* address = new QLineEdit(&dlg);
        address->setPlaceholderText("https://example.com");
        auto* username = new QLineEdit(&dlg);
        auto* password = new QLineEdit(&dlg);
        password->setEchoMode(QLineEdit::Password);
        form->addRow("Server address", address);
        form->addRow("Username", username);
        form->addRow("Password", password);
        auto* dialogButtons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
        dialogButtons->button(QDialogButtonBox::Ok)->setText("Sign in");
        connect(dialogButtons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        connect(dialogButtons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        form->addRow(dialogButtons);
        if (dlg.exec() != QDialog::Accepted || address->text().trimmed().isEmpty())
            return;

        Core* core = gApp->GetCore();
        QPointer<AccountsPage> self(this);
        std::thread([self, core, url = address->text().trimmed().toStdString(),
                     user = username->text().toStdString(), pass = password->text().toStdString()]() {
            std::string error, primaryUrl;
            const bool ok = core->LoginToPrimary(url, user, pass, &error, &primaryUrl);
            QTimer::singleShot(0, qApp, [self, ok, error, primaryUrl]() {
                if (!self) return;
                if (!ok) {
                    QMessageBox::critical(self, "Sign in failed", QString::fromStdString(error));
                    return;
                }
                self->SetPrimary(QString::fromStdString(primaryUrl));
                self->RefreshMasterAccounts();
                self->RefreshEmuAccounts();
            });
        }).detach();
    });

    connect(mPrimarySignOut, &QPushButton::clicked, this, [this]() {
        const QString kind = mPrimaryChoice->currentData(kPrimaryKindRole).toString();
        const QString url = mPrimaryChoice->currentData().toString();
        Core* core = gApp->GetCore();
        if (kind == "master") {
            MasterKeychain* kc = core->GetMasterKeychain();
            std::vector<Account>& accounts = kc->GetAccounts();
            for (int i = 0; i < static_cast<int>(accounts.size()); ++i) {
                if (NormalizeServerUrl(QString::fromStdString(accounts[i].Url)) == NormalizeServerUrl(url)) {
                    kc->RemoveAccount(i);
                    kc->WriteToKeychain();
                    break;
                }
            }
        } else if (kind == "emu") {
            core->ForgetRemoteHostLogin(mPrimaryChoice->currentData(kPrimaryHostRole).toString().toStdString(),
                static_cast<uint16_t>(mPrimaryChoice->currentData(kPrimaryPortRole).toInt()));
        } else {
            return;
        }
        SetPrimary("");
        RefreshMasterAccounts();
        RefreshEmuAccounts();
    });

    // The emulator learns who you are on its own schedule, so keep the line current while the page is open.
    auto* timer = new QTimer(box);
    connect(timer, &QTimer::timeout, this, &AccountsPage::RefreshPrimaryStatus);
    timer->start(2000);
    RefreshPrimaryChoices();
    return box;
}

void AccountsPage::RefreshPrimaryChoices() {
    if (mPrimaryChoice == nullptr)
        return;
    Core* core = gApp->GetCore();
    const std::string stored = core->GetRegistry()->GetKeyValue<std::string>("emu.primary_server").value_or("");
    const QString current = NormalizeServerUrl(QString::fromStdString(stored));

    QSignalBlocker block(mPrimaryChoice);
    mPrimaryChoice->clear();
    mPrimaryChoice->addItem("None", QString());
    mPrimaryChoice->setItemData(0, "none", kPrimaryKindRole);
    auto add = [this](const QString& label, const QString& url, const QString& kind) {
        mPrimaryChoice->addItem(label, url);
        mPrimaryChoice->setItemData(mPrimaryChoice->count() - 1, kind, kPrimaryKindRole);
        return mPrimaryChoice->count() - 1;
    };
    for (const Account& acc : core->GetMasterKeychain()->GetAccounts())
        add(QString("%1 on %2").arg(QString::fromStdString(acc.Name), QString::fromStdString(acc.Url)),
            QString::fromStdString(acc.Url), "master");
    // Saved emulator logins are keyed by host:port, the emulator's HTTPS address.
    for (const Account& acc : core->GetEmuKeychain()->GetAccounts()) {
        const QString hostPort = QString::fromStdString(acc.Name);
        const int colon = hostPort.lastIndexOf(':');
        if (colon <= 0)
            continue;
        const int index = add(QString("%1 on %2").arg(QString::fromStdString(acc.DisplayName), hostPort),
            "https://" + hostPort, "emu");
        mPrimaryChoice->setItemData(index, hostPort.left(colon), kPrimaryHostRole);
        mPrimaryChoice->setItemData(index, hostPort.mid(colon + 1).toInt(), kPrimaryPortRole);
    }

    int selected = 0;
    for (int i = 1; i < mPrimaryChoice->count() && !current.isEmpty(); ++i) {
        if (NormalizeServerUrl(mPrimaryChoice->itemData(i).toString()) == current) {
            selected = i;
            break;
        }
    }
    // A primary set some other way, in registry.luau say, still shows up as the current choice.
    if (selected == 0 && !current.isEmpty())
        selected = add(QString::fromStdString(stored), QString::fromStdString(stored), "other");
    mPrimaryChoice->setCurrentIndex(selected);
    RefreshPrimaryStatus();
}

void AccountsPage::SetPrimary(const QString& url) {
    Core* core = gApp->GetCore();
    if (core->GetRegistry()->GetKeyValue<std::string>("emu.primary_server").value_or("") != url.toStdString()) {
        core->GetRegistry()->SetKeyValue<std::string>("emu.primary_server", url.toStdString());
        if (ServerEmulator* emu = core->GetServerEmulator())
            emu->RequestPrimaryRefresh();
    }
    RefreshPrimaryChoices();
}

void AccountsPage::RefreshPrimaryStatus() {
    if (mPrimaryStatus == nullptr)
        return;
    Core* core = gApp->GetCore();
    Registry* reg = core->GetRegistry();
    const std::string url = reg->GetKeyValue<std::string>("emu.primary_server").value_or("");
    const QString offline = QString::fromStdString(reg->GetKeyValue<std::string>("user.name").value_or("Player"));
    const QString kind = mPrimaryChoice->currentData(kPrimaryKindRole).toString();
    mPrimarySignOut->setEnabled(kind == "master" || kind == "emu");
    if (url.empty()) {
        mPrimaryStatus->setText(QString("No primary server is set. You play as your offline player, %1.").arg(offline));
        return;
    }
    std::optional<AuthUtil::SessionUser> who;
    ServerEmulator* emu = core->GetServerEmulator();
    if (emu != nullptr && emu->IsPrimaryEmulator())
        who = emu->GetPrimaryAccount();
    else if (Account* account = core->GetMasterKeychain()->FindAccountByUrl(url))
        who = AuthUtil::MasterAccountUser(*account);
    if (who.has_value())
        mPrimaryStatus->setText(QString("Signed in as %1 (@%2).")
            .arg(QString::fromStdString(who->displayName), QString::fromStdString(who->name)));
    else
        mPrimaryStatus->setText(QString("Not signed in. You play as your offline player, %1.").arg(offline));
}

void AccountsPage::Serialize(Registry* reg) {
    reg->SetKeyValue<std::string>("emu.primary_server", mPrimaryChoice->currentData().toString().toStdString());
}

QWidget* AccountsPage::BuildRobloxSection() {
    auto* box = new QGroupBox("Roblox accounts");
    auto* layout = new QVBoxLayout(box);
    layout->addWidget(WrapLabel("You can log in to your Roblox account using noobWarrior. Please make sure you're using a copy of noobWarrior that has not been tampered with when doing that. This is necessary for fetching assets or backing up items from Roblox services."));

    auto* addButton = new QPushButton("Add account using token", box);
    connect(addButton, &QPushButton::clicked, this, [this]() {
        AuthTokenDialog dialog(this);
        dialog.exec();
    });
    layout->addWidget(addButton);

    mRbxView = new QTreeView(box);
    mRbxView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    mRbxView->setMinimumHeight(140);
    mRbxView->setMaximumHeight(240);
    layout->addWidget(mRbxView);

    mRbxModel = new QStandardItemModel(mRbxView);
    mRbxModel->setColumnCount(5);
    mRbxModel->setHorizontalHeaderLabels({"", "Active", "Id", "Name", "Expired?"});
    mRbxView->setModel(mRbxModel);
    mRbxView->setColumnHidden(0, true); // hidden column stores the account index

    mRbxView->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(mRbxView, &QTreeView::customContextMenuRequested, this, [this](const QPoint &pos) {
        QModelIndex at = mRbxView->indexAt(pos);
        if (!at.isValid())
            return;
        QStandardItem* primary = mRbxModel->item(at.row(), 0);
        if (primary == nullptr || primary->data().isNull())
            return;
        int idx = primary->data().toInt();

        QMenu menu(this);
        QAction* setActive = menu.addAction(FluentIcon("person_arrow_right"), "Set as active account");
        QAction* signOut = menu.addAction(FluentIcon("sign_out", ":/images/silk/cross.png"), "Use no account (sign out)");
        menu.addSeparator();
        QAction* del = menu.addAction(FluentIcon("person_delete"), "Delete account");

        connect(setActive, &QAction::triggered, this, [this, idx]() {
            RbxKeychain* auth = gApp->GetCore()->GetRbxKeychain();
            if (idx < static_cast<int>(auth->GetAccounts().size())) {
                auth->SetActiveAccount(&auth->GetAccounts().at(idx));
                auth->WriteToKeychain();
                RefreshRobloxAccounts();
            }
        });
        connect(signOut, &QAction::triggered, this, [this]() {
            RbxKeychain* auth = gApp->GetCore()->GetRbxKeychain();
            auth->SetActiveAccount(nullptr); // no active Roblox account, but keep the list
            auth->WriteToKeychain();
            RefreshRobloxAccounts();
        });
        connect(del, &QAction::triggered, this, [this, idx]() {
            RbxKeychain* auth = gApp->GetCore()->GetRbxKeychain();
            if (idx >= static_cast<int>(auth->GetAccounts().size()))
                return;
            QString name = QString::fromStdString(auth->GetAccounts().at(idx).Name);
            if (name.isEmpty()) name = "this account";
            if (QMessageBox::question(this, "Delete account", QString("Delete %1?").arg(name)) == QMessageBox::Yes) {
                auth->RemoveAccount(idx);
                auth->WriteToKeychain();
                RefreshRobloxAccounts();
            }
        });
        menu.exec(mRbxView->mapToGlobal(pos));
    });

    RefreshRobloxAccounts();
    return box;
}

QWidget* AccountsPage::BuildMasterSection() {
    auto* box = new QGroupBox("Master Server Accounts");
    auto* layout = new QVBoxLayout(box);
    layout->addWidget(WrapLabel("Accounts you've signed in to on master servers. The active one is the identity you join federated servers as."));

    auto* addButton = new QPushButton("Add account (sign in)...", box);
    connect(addButton, &QPushButton::clicked, this, [this]() {
        MasterLoginDialog dlg(this, "Sign in to a master server", QString(), QString(), false);
        if (dlg.exec() != QDialog::Accepted)
            return;
        Core* core = gApp->GetCore();
        QPointer<AccountsPage> self(this);
        std::string masterUrl = dlg.MasterUrl().toStdString();
        std::string username = dlg.Username().toStdString();
        std::string password = dlg.Password().toStdString();
        std::thread([self, core, masterUrl, username, password]() {
            bool ok = core->LoginToMaster(masterUrl, username, password);
            QTimer::singleShot(0, qApp, [self, ok]() {
                if (!self) return;
                if (!ok)
                    QMessageBox::critical(self, "Sign in failed", "That master server rejected those credentials.");
                self->RefreshMasterAccounts();
            });
        }).detach();
    });
    layout->addWidget(addButton);

    mMasterView = new QTreeView(box);
    mMasterView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    mMasterView->setMinimumHeight(120);
    mMasterView->setMaximumHeight(240);
    layout->addWidget(mMasterView);

    mMasterModel = new QStandardItemModel(mMasterView);
    mMasterModel->setColumnCount(4);
    mMasterModel->setHorizontalHeaderLabels({"", "Active", "Identity", "Master server"});
    mMasterView->setModel(mMasterModel);
    mMasterView->setColumnHidden(0, true); // hidden column stores the account index

    mMasterView->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(mMasterView, &QTreeView::customContextMenuRequested, this, [this](const QPoint &pos) {
        QModelIndex at = mMasterView->indexAt(pos);
        if (!at.isValid())
            return;
        QStandardItem* primary = mMasterModel->item(at.row(), 0);
        if (primary == nullptr || primary->data().isNull())
            return;
        int idx = primary->data().toInt();

        QMenu menu(this);
        QAction* setActive = menu.addAction(FluentIcon("person_arrow_right"), "Set as active account");
        QAction* signOut = menu.addAction(FluentIcon("sign_out", ":/images/silk/cross.png"), "Use no account (sign out)");
        menu.addSeparator();
        QAction* remove = menu.addAction(FluentIcon("person_delete"), "Remove account");

        connect(setActive, &QAction::triggered, this, [this, idx]() {
            MasterKeychain* kc = gApp->GetCore()->GetMasterKeychain();
            if (idx < static_cast<int>(kc->GetAccounts().size())) {
                kc->SetActiveAccount(&kc->GetAccounts().at(idx));
                kc->WriteToKeychain();
                RefreshMasterAccounts();
            }
        });
        connect(signOut, &QAction::triggered, this, [this]() {
            gApp->GetCore()->LogoutFromMaster(); // clears the active account, keeps the list
            RefreshMasterAccounts();
        });
        connect(remove, &QAction::triggered, this, [this, idx]() {
            MasterKeychain* kc = gApp->GetCore()->GetMasterKeychain();
            if (idx >= static_cast<int>(kc->GetAccounts().size()))
                return;
            QString name = QString::fromStdString(kc->GetAccounts().at(idx).Name);
            if (name.isEmpty()) name = "this account";
            if (QMessageBox::question(this, "Remove account", QString("Remove %1?").arg(name)) == QMessageBox::Yes) {
                kc->RemoveAccount(idx);
                kc->WriteToKeychain();
                RefreshMasterAccounts();
            }
        });
        menu.exec(mMasterView->mapToGlobal(pos));
    });

    RefreshMasterAccounts();
    return box;
}

QWidget* AccountsPage::BuildEmuSection() {
    auto* box = new QGroupBox("Server Emulator Accounts");
    auto* layout = new QVBoxLayout(box);
    layout->addWidget(WrapLabel("Server emulators you've signed in to that use their own accounts. The login is saved so you can reconnect without signing in again."));

    auto* addButton = new QPushButton("Add login (sign in)...", box);
    connect(addButton, &QPushButton::clicked, this, [this]() {
        QDialog dlg(this);
        dlg.setWindowTitle("Sign in to a server emulator");
        dlg.setMinimumWidth(400);
        auto* form = new QFormLayout(&dlg);
        form->addRow(WrapLabel("A server emulator that uses its own accounts. Give its HTTPS address; the port defaults to 53640."));
        auto* address = new QLineEdit(&dlg);
        address->setPlaceholderText("example.com:53640");
        auto* username = new QLineEdit(&dlg);
        auto* password = new QLineEdit(&dlg);
        password->setEchoMode(QLineEdit::Password);
        form->addRow("Server address", address);
        form->addRow("Username", username);
        form->addRow("Password", password);
        auto* dialogButtons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
        dialogButtons->button(QDialogButtonBox::Ok)->setText("Sign in");
        connect(dialogButtons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        connect(dialogButtons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        form->addRow(dialogButtons);
        if (dlg.exec() != QDialog::Accepted)
            return;

        QString hostPort = address->text().trimmed();
        if (const qsizetype scheme = hostPort.indexOf("://"); scheme >= 0)
            hostPort = hostPort.mid(scheme + 3);
        if (const qsizetype slash = hostPort.indexOf('/'); slash >= 0)
            hostPort.truncate(slash);
        QString host = hostPort;
        int port = 53640;
        const qsizetype colon = hostPort.lastIndexOf(':');
        if (colon > 0 && !hostPort.startsWith('[')) {
            bool ok = false;
            port = hostPort.mid(colon + 1).toInt(&ok);
            host = hostPort.left(colon);
            if (!ok || port <= 0 || port > 65535) {
                QMessageBox::critical(this, "Sign in failed", "That port isn't a valid number.");
                return;
            }
        }
        if (host.isEmpty()) {
            QMessageBox::critical(this, "Sign in failed", "Enter the server's address.");
            return;
        }

        Core* core = gApp->GetCore();
        QPointer<AccountsPage> self(this);
        std::thread([self, core, host = host.toStdString(), port = static_cast<uint16_t>(port),
                     user = username->text().toStdString(), pass = password->text().toStdString()]() {
            const bool ok = core->LoginToRemoteHost(host, port, user, pass).has_value();
            QTimer::singleShot(0, qApp, [self, ok]() {
                if (!self) return;
                if (!ok)
                    QMessageBox::critical(self, "Sign in failed",
                        "The server rejected those credentials, couldn't be reached, or doesn't use its own accounts.");
                self->RefreshEmuAccounts();
            });
        }).detach();
    });
    layout->addWidget(addButton);

    mEmuView = new QTreeView(box);
    mEmuView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    mEmuView->setMinimumHeight(120);
    mEmuView->setMaximumHeight(240);
    layout->addWidget(mEmuView);

    mEmuModel = new QStandardItemModel(mEmuView);
    mEmuModel->setColumnCount(3);
    mEmuModel->setHorizontalHeaderLabels({"", "Server", "Signed in as"});
    mEmuView->setModel(mEmuModel);
    mEmuView->setColumnHidden(0, true); // hidden column stores the account index

    mEmuView->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(mEmuView, &QTreeView::customContextMenuRequested, this, [this](const QPoint &pos) {
        QModelIndex at = mEmuView->indexAt(pos);
        if (!at.isValid())
            return;
        QStandardItem* primary = mEmuModel->item(at.row(), 0);
        if (primary == nullptr || primary->data().isNull())
            return;
        int idx = primary->data().toInt();

        QMenu menu(this);
        QAction* remove = menu.addAction(FluentIcon("person_delete"), "Forget this login");
        connect(remove, &QAction::triggered, this, [this, idx]() {
            EmuKeychain* kc = gApp->GetCore()->GetEmuKeychain();
            if (idx >= static_cast<int>(kc->GetAccounts().size()))
                return;
            kc->RemoveAccount(idx);
            kc->WriteToKeychain();
            RefreshEmuAccounts();
        });
        menu.exec(mEmuView->mapToGlobal(pos));
    });

    RefreshEmuAccounts();
    return box;
}

void AccountsPage::RefreshRobloxAccounts() {
    mRbxModel->removeRows(0, mRbxModel->rowCount());
    RbxKeychain* auth = gApp->GetCore()->GetRbxKeychain();
    std::vector<Account>& accounts = auth->GetAccounts();
    for (int i = 0; i < static_cast<int>(accounts.size()); ++i) {
        Account& acc = accounts[i];
        auto* hidden = new QStandardItem();
        hidden->setData(i);
        QList<QStandardItem*> row;
        row << hidden
            << new QStandardItem(auth->GetActiveAccount() == &acc ? FluentIcon("checkmark") : QIcon(), "")
            << new QStandardItem(acc.Id > -1 ? QString::number(acc.Id) : "N/A")
            << new QStandardItem(!acc.Name.empty() ? QString::fromStdString(acc.Name) : "N/A")
            << new QStandardItem(auth->HasAccountExpired(acc) ? "Yes" : "No");
        mRbxModel->appendRow(row);
    }
}

void AccountsPage::RefreshMasterAccounts() {
    mMasterModel->removeRows(0, mMasterModel->rowCount());
    MasterKeychain* kc = gApp->GetCore()->GetMasterKeychain();
    std::vector<Account>& accounts = kc->GetAccounts();
    for (int i = 0; i < static_cast<int>(accounts.size()); ++i) {
        Account& acc = accounts[i];
        auto* hidden = new QStandardItem();
        hidden->setData(i);
        QList<QStandardItem*> row;
        row << hidden
            << new QStandardItem(kc->GetActiveAccount() == &acc ? FluentIcon("checkmark") : QIcon(), "")
            << new QStandardItem(!acc.Name.empty() ? QString::fromStdString(acc.Name) : "N/A")
            << new QStandardItem(QString::fromStdString(acc.Url));
        mMasterModel->appendRow(row);
    }
    RefreshPrimaryChoices();
}

void AccountsPage::RefreshEmuAccounts() {
    mEmuModel->removeRows(0, mEmuModel->rowCount());
    EmuKeychain* kc = gApp->GetCore()->GetEmuKeychain();
    std::vector<Account>& accounts = kc->GetAccounts();
    for (int i = 0; i < static_cast<int>(accounts.size()); ++i) {
        Account& acc = accounts[i];
        auto* hidden = new QStandardItem();
        hidden->setData(i);
        QList<QStandardItem*> row;
        row << hidden
            << new QStandardItem(QString::fromStdString(acc.Name)) // host (ip:port)
            << new QStandardItem(QString::fromStdString(acc.DisplayName)); // username
        mEmuModel->appendRow(row);
    }
    RefreshPrimaryChoices();
}

const QString AccountsPage::GetTitle() {
    return "Accounts";
}

const QString AccountsPage::GetDescription() {
    return "Your Roblox accounts, your master-server accounts, and saved logins for servers you connect to.";
}

const QIcon AccountsPage::GetIcon() {
    return FluentIcon("person_accounts");
}
