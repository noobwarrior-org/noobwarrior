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
// File: TrafficInspectorDialog.cpp
// Started by: Hattozo
// Started on: 12/11/2026
// Description: Qt window that inspects the emulator's live HTTP request log.
#include "TrafficInspectorDialog.h"
#include "Application.h"

#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/Registry.h>

#include <nlohmann/json.hpp>

#include <QApplication>
#include <QBrush>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QColor>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QFont>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStringList>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

using namespace NoobWarrior;

namespace {
QString ShellQuote(const QString &value) {
    QString escaped = value;
    escaped.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    QString out = QStringLiteral("'");
    out += escaped;
    out += QLatin1Char('\'');
    return out;
}

std::string FindHeaderValue(const std::vector<std::pair<std::string, std::string>> &headers,
                            const char *name) {
    const QString target = QString::fromLatin1(name);
    for (const auto &[k, v] : headers) {
        if (QString::fromStdString(k).compare(target, Qt::CaseInsensitive) == 0)
            return v;
    }
    return {};
}

bool LooksBinary(std::string_view data) {
    const size_t sample = std::min<size_t>(data.size(), 4096);
    if (sample == 0)
        return false;
    size_t nonPrintable = 0;
    for (size_t i = 0; i < sample; ++i) {
        const unsigned char c = static_cast<unsigned char>(data[i]);
        if (c == 0)
            return true;
        if (c < 0x20 && c != '\n' && c != '\r' && c != '\t')
            ++nonPrintable;
    }
    return nonPrintable * 10 > sample;
}

QString FormatHexDump(std::string_view data) {
    static constexpr size_t kMaxHexBytes = 4096;
    const size_t shown = std::min(data.size(), kMaxHexBytes);
    QString out = QStringLiteral("[Binary payload: %1 byte(s)]\n\n")
        .arg(static_cast<qulonglong>(data.size()));
    for (size_t offset = 0; offset < shown; offset += 16) {
        QString hexPart;
        QString asciiPart;
        for (size_t i = 0; i < 16; ++i) {
            if (offset + i < shown) {
                const unsigned char b = static_cast<unsigned char>(data[offset + i]);
                hexPart += QStringLiteral("%1 ").arg(b, 2, 16, QLatin1Char('0'));
                asciiPart += (b >= 0x20 && b <= 0x7E) ? QChar(b) : QLatin1Char('.');
            } else {
                hexPart += QStringLiteral("   ");
            }
            if (i == 7)
                hexPart += QLatin1Char(' ');
        }
        out += QStringLiteral("%1  %2 |%3|\n")
            .arg(static_cast<qulonglong>(offset), 6, 16, QLatin1Char('0'))
            .arg(hexPart, asciiPart);
    }
    if (data.size() > shown) {
        out += QStringLiteral("\n... (%1 more byte(s) omitted)")
            .arg(static_cast<qulonglong>(data.size() - shown));
    }
    return out;
}

QString FormatBody(const std::string &body, bool truncated,
                   const std::vector<std::pair<std::string, std::string>> &headers,
                   const QString &emptyText) {
    if (body.empty())
        return emptyText;

    QString prefix;
    if (truncated)
        prefix += QStringLiteral("[Captured body truncated to 64 KiB]\n");

    const std::string contentEncoding = FindHeaderValue(headers, "Content-Encoding");
    std::string decompressed;
    std::string detectedEncoding;
    bool decompTruncated = false;
    std::string_view view = body;

    if (TrafficRecorder::DecompressBody(body, contentEncoding, &decompressed, &detectedEncoding, &decompTruncated)) {
        prefix += QStringLiteral("[Decompressed from %1: %2 B -> %3 B%4]\n")
            .arg(QString::fromStdString(detectedEncoding))
            .arg(static_cast<qulonglong>(body.size()))
            .arg(static_cast<qulonglong>(decompressed.size()))
            .arg(decompTruncated ? QStringLiteral(", truncated") : QString());
        view = decompressed;
    }

    if (!prefix.isEmpty())
        prefix += QLatin1Char('\n');

    nlohmann::json parsed = nlohmann::json::parse(view.begin(), view.end(), nullptr, false);
    if (!parsed.is_discarded() && (parsed.is_object() || parsed.is_array()))
        return prefix + QString::fromStdString(parsed.dump(2));

    if (LooksBinary(view))
        return prefix + FormatHexDump(view);

    return prefix + QString::fromUtf8(view.data(), static_cast<qsizetype>(view.size()));
}

QColor StatusColor(int code, bool completed, bool aborted) {
    if (aborted)
        return QColor(200, 100, 120);
    if (!completed)
        return QColor(140, 140, 140);
    if (code >= 500)
        return QColor(220, 70, 70);
    if (code >= 400)
        return QColor(230, 150, 40);
    if (code >= 300)
        return QColor(70, 140, 230);
    if (code >= 200)
        return QColor(70, 170, 90);
    return QColor(140, 140, 140);
}
}

TrafficInspectorDialog::TrafficInspectorDialog(QWidget *parent) : QDialog(parent) {
    setWindowTitle("Traffic Inspector");
    resize(1180, 800);

    if (gApp != nullptr) {
        if (Core *core = gApp->GetCore(); core != nullptr) {
            if (ServerEmulator *emulator = core->GetServerEmulator(); emulator != nullptr)
                mRecorder = emulator->GetTrafficRecorder();
            if (Registry *registry = core->GetRegistry(); registry != nullptr)
                mHttpsPort = registry->GetKeyValue<int>("emu.https_port").value_or(53640);
        }
    }

    InitWidgets();

    if (mRecorder != nullptr) {
        const bool wasEnabled = mRecorder->IsEnabled();
        mKeepRecording->setChecked(wasEnabled);
        mRecorder->SetEnabled(true);
        mLastRevision = mRecorder->GetRevision();
        mRecordButton->setChecked(true);
    }
    RefreshSnapshot();

    mPollTimer = new QTimer(this);
    connect(mPollTimer, &QTimer::timeout, this, &TrafficInspectorDialog::PollRecorder);
    mPollTimer->start(250);

    // Core (which owns the recorder) is destroyed before Qt tears down the top-level dialogs.
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this]() {
        if (mPollTimer != nullptr)
            mPollTimer->stop();
        mRecorder = nullptr;
    });
}

TrafficInspectorDialog::~TrafficInspectorDialog() = default;

void TrafficInspectorDialog::InitWidgets() {
    auto *mainLayout = new QVBoxLayout(this);

    auto *toolbar = new QHBoxLayout();
    toolbar->setContentsMargins(0, 0, 0, 0);
    toolbar->setSpacing(6);

    mRecordButton = new QPushButton("Record", this);
    mRecordButton->setCheckable(true);
    mRecordButton->setToolTip("Record new HTTP requests hitting the emulator");
    mClearButton = new QPushButton("Clear", this);
    mClearButton->setToolTip("Forget every recorded request");

    toolbar->addWidget(mRecordButton);
    toolbar->addWidget(mClearButton);
    toolbar->addSpacing(8);

    toolbar->addWidget(new QLabel("Search:", this));
    mSearchEdit = new QLineEdit(this);
    mSearchEdit->setPlaceholderText("Filter URI, host, route, note...");
    mSearchEdit->setClearButtonEnabled(true);
    mSearchEdit->setMinimumWidth(240);
    toolbar->addWidget(mSearchEdit, 1);

    toolbar->addWidget(new QLabel("Status:", this));
    mStatusFilter = new QComboBox(this);
    mStatusFilter->addItems({
        "All statuses",
        "Errors (4xx/5xx)",
        "404 / Unhandled",
        "Pending",
        "2xx / 3xx"
    });
    toolbar->addWidget(mStatusFilter);

    toolbar->addWidget(new QLabel("Method:", this));
    mMethodFilter = new QComboBox(this);
    mMethodFilter->addItems({"All methods", "GET", "POST", "PUT", "DELETE", "PATCH", "HEAD", "OPTIONS"});
    toolbar->addWidget(mMethodFilter);

    toolbar->addStretch();
    mAutoScroll = new QCheckBox("Auto-scroll", this);
    mAutoScroll->setChecked(true);
    mKeepRecording = new QCheckBox("Keep recording when closed", this);
    mCountLabel = new QLabel("0 requests", this);
    toolbar->addWidget(mAutoScroll);
    toolbar->addWidget(mKeepRecording);
    toolbar->addWidget(mCountLabel);

    mainLayout->addLayout(toolbar);

    mSplitter = new QSplitter(Qt::Vertical, this);

    mTable = new QTableWidget(0, 8, mSplitter);
    mTable->setHorizontalHeaderLabels({"#", "Time", "Method", "Status", "Path / URI", "Route", "Latency", "Note"});
    mTable->verticalHeader()->setVisible(false);
    mTable->verticalHeader()->setDefaultSectionSize(22);
    mTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    mTable->setSelectionMode(QAbstractItemView::SingleSelection);
    mTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    mTable->setAlternatingRowColors(true);
    mTable->setShowGrid(false);
    mTable->setSortingEnabled(false);
    mTable->setContextMenuPolicy(Qt::CustomContextMenu);

    QHeaderView *header = mTable->horizontalHeader();
    header->setSectionsClickable(false);
    header->setStretchLastSection(true);
    header->setSectionResizeMode(0, QHeaderView::Fixed);
    mTable->setColumnWidth(0, 52);
    header->setSectionResizeMode(1, QHeaderView::Fixed);
    mTable->setColumnWidth(1, 92);
    header->setSectionResizeMode(2, QHeaderView::Fixed);
    mTable->setColumnWidth(2, 66);
    header->setSectionResizeMode(3, QHeaderView::Fixed);
    mTable->setColumnWidth(3, 76);
    header->setSectionResizeMode(4, QHeaderView::Interactive);
    mTable->setColumnWidth(4, 380);
    header->setSectionResizeMode(5, QHeaderView::Interactive);
    mTable->setColumnWidth(5, 220);
    header->setSectionResizeMode(6, QHeaderView::Fixed);
    mTable->setColumnWidth(6, 76);
    header->setSectionResizeMode(7, QHeaderView::Interactive);

    mTabs = new QTabWidget(mSplitter);

    mOverviewText = new QPlainTextEdit(mTabs);
    mOverviewText->setReadOnly(true);
    mTabs->addTab(mOverviewText, "Overview");

    auto *requestPage = new QWidget(mTabs);
    auto *requestSplitter = new QSplitter(Qt::Vertical, requestPage);
    mRequestHeaders = new QTableWidget(0, 2, requestSplitter);
    mRequestHeaders->setHorizontalHeaderLabels({"Header", "Value"});
    mRequestHeaders->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    mRequestHeaders->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    mRequestHeaders->verticalHeader()->setVisible(false);
    mRequestHeaders->setEditTriggers(QAbstractItemView::NoEditTriggers);
    mRequestHeaders->setSelectionBehavior(QAbstractItemView::SelectRows);
    mRequestHeaders->setAlternatingRowColors(true);
    mRequestBody = new QPlainTextEdit(requestSplitter);
    mRequestBody->setReadOnly(true);
    requestSplitter->addWidget(mRequestHeaders);
    requestSplitter->addWidget(mRequestBody);
    requestSplitter->setStretchFactor(0, 1);
    requestSplitter->setStretchFactor(1, 2);
    auto *requestLayout = new QVBoxLayout(requestPage);
    requestLayout->setContentsMargins(0, 0, 0, 0);
    requestLayout->addWidget(requestSplitter);
    mTabs->addTab(requestPage, "Request");

    auto *responsePage = new QWidget(mTabs);
    auto *responseSplitter = new QSplitter(Qt::Vertical, responsePage);
    mResponseHeaders = new QTableWidget(0, 2, responseSplitter);
    mResponseHeaders->setHorizontalHeaderLabels({"Header", "Value"});
    mResponseHeaders->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    mResponseHeaders->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    mResponseHeaders->verticalHeader()->setVisible(false);
    mResponseHeaders->setEditTriggers(QAbstractItemView::NoEditTriggers);
    mResponseHeaders->setSelectionBehavior(QAbstractItemView::SelectRows);
    mResponseHeaders->setAlternatingRowColors(true);
    mResponseBody = new QPlainTextEdit(responseSplitter);
    mResponseBody->setReadOnly(true);
    responseSplitter->addWidget(mResponseHeaders);
    responseSplitter->addWidget(mResponseBody);
    responseSplitter->setStretchFactor(0, 1);
    responseSplitter->setStretchFactor(1, 2);
    auto *responseLayout = new QVBoxLayout(responsePage);
    responseLayout->setContentsMargins(0, 0, 0, 0);
    responseLayout->addWidget(responseSplitter);
    mTabs->addTab(responsePage, "Response");

    const QFont fixedFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mOverviewText->setFont(fixedFont);
    mRequestBody->setFont(fixedFont);
    mResponseBody->setFont(fixedFont);

    mSplitter->addWidget(mTable);
    mSplitter->addWidget(mTabs);
    mSplitter->setStretchFactor(0, 3);
    mSplitter->setStretchFactor(1, 2);
    mSplitter->setSizes({460, 300});
    mainLayout->addWidget(mSplitter, 1);

    connect(mRecordButton, &QPushButton::toggled, this, &TrafficInspectorDialog::OnRecordToggled);
    connect(mClearButton, &QPushButton::clicked, this, &TrafficInspectorDialog::OnClearClicked);
    connect(mSearchEdit, &QLineEdit::textChanged, this, &TrafficInspectorDialog::OnFiltersChanged);
    connect(mStatusFilter, &QComboBox::currentIndexChanged, this, &TrafficInspectorDialog::OnFiltersChanged);
    connect(mMethodFilter, &QComboBox::currentIndexChanged, this, &TrafficInspectorDialog::OnFiltersChanged);
    connect(mTable, &QTableWidget::itemSelectionChanged, this, &TrafficInspectorDialog::OnSelectionChanged);
    connect(mTable, &QTableWidget::customContextMenuRequested, this,
            &TrafficInspectorDialog::OnContextMenuRequested);

    ShowEntry(nullptr);
}

void TrafficInspectorDialog::closeEvent(QCloseEvent *event) {
    if (mRecorder != nullptr && !mKeepRecording->isChecked())
        mRecorder->SetEnabled(false);
    QDialog::closeEvent(event);
}

void TrafficInspectorDialog::PollRecorder() {
    if (mRecorder == nullptr)
        return;
    const uint64_t revision = mRecorder->GetRevision();
    if (revision != mLastRevision) {
        mLastRevision = revision;
        RefreshSnapshot();
    }
}

void TrafficInspectorDialog::RefreshSnapshot() {
    mSnapshot = mRecorder != nullptr ? mRecorder->Snapshot() : std::vector<TrafficEntry>{};
    RebuildTable();
}

void TrafficInspectorDialog::RebuildTable() {
    std::vector<const TrafficEntry*> filtered;
    filtered.reserve(mSnapshot.size());
    for (const TrafficEntry &entry : mSnapshot)
        if (MatchesFilters(entry))
            filtered.push_back(&entry);

    const int previousScroll = mTable->verticalScrollBar()->value();
    {
        const QSignalBlocker blocker(mTable);
        mTable->clearContents();
        mTable->setRowCount(static_cast<int>(filtered.size()));

        for (size_t row = 0; row < filtered.size(); ++row) {
            const TrafficEntry &entry = *filtered[row];
            const int r = static_cast<int>(row);

            auto *idItem = new QTableWidgetItem(QString::number(entry.Id));
            idItem->setData(Qt::UserRole, static_cast<qulonglong>(entry.Id));
            mTable->setItem(r, 0, idItem);

            mTable->setItem(r, 1, new QTableWidgetItem(
                QDateTime::fromMSecsSinceEpoch(entry.TimestampMs).toString("HH:mm:ss.zzz")));
            mTable->setItem(r, 2, new QTableWidgetItem(QString::fromStdString(entry.Method)));

            QString statusText = entry.Aborted
                ? QStringLiteral("Aborted")
                : (entry.Completed ? QString::number(entry.StatusCode) : QStringLiteral("Pending"));
            auto *statusItem = new QTableWidgetItem(statusText);
            statusItem->setForeground(QBrush(StatusColor(entry.StatusCode, entry.Completed, entry.Aborted)));
            mTable->setItem(r, 3, statusItem);

            QString uri = QString::fromStdString(entry.Uri.empty() ? entry.Path : entry.Uri);
            auto *uriItem = new QTableWidgetItem(uri);
            uriItem->setToolTip(BuildUrl(entry));
            mTable->setItem(r, 4, uriItem);

            QString route = QString::fromStdString(entry.MatchedRoute);
            if (route.isEmpty())
                route = QStringLiteral("-");
            if (!entry.HandlerKind.empty())
                route += QStringLiteral(" (%1)").arg(QString::fromStdString(entry.HandlerKind));
            auto *routeItem = new QTableWidgetItem(route);
            routeItem->setToolTip(QString::fromStdString(entry.MatchedRoute));
            mTable->setItem(r, 5, routeItem);

            QString latency = entry.Completed && entry.DurationMs >= 0.0
                ? QStringLiteral("%1 ms").arg(entry.DurationMs, 0, 'f', 1)
                : QStringLiteral("-");
            mTable->setItem(r, 6, new QTableWidgetItem(latency));

            auto *noteItem = new QTableWidgetItem(QString::fromStdString(entry.Note));
            noteItem->setToolTip(QString::fromStdString(entry.Note));
            mTable->setItem(r, 7, noteItem);
        }
    }

    mCountLabel->setText(QStringLiteral("%1 of %2 requests")
        .arg(static_cast<qulonglong>(filtered.size()))
        .arg(static_cast<qulonglong>(mSnapshot.size())));

    if (mSelectedId != 0) {
        const int selectedRow = FindRowById(mSelectedId);
        if (selectedRow >= 0) {
            const QSignalBlocker blocker(mTable);
            mTable->selectRow(selectedRow);
        }
    }

    if (mAutoScroll->isChecked())
        mTable->scrollToBottom();
    else
        mTable->verticalScrollBar()->setValue(previousScroll);

    UpdateDetails();
}

void TrafficInspectorDialog::UpdateDetails() {
    const TrafficEntry *entry = FindEntry(mSelectedId);
    if (entry == nullptr) {
        if (mShownDetailId != 0) {
            mShownDetailId = 0;
            mShownDetailCompleted = false;
            mShownDetailStatus = 0;
            mShownDetailNote.clear();
            mShownDetailResponseBodySize = 0;
            ShowEntry(nullptr);
        }
        return;
    }

    if (entry->Id == mShownDetailId &&
        entry->Completed == mShownDetailCompleted &&
        entry->StatusCode == mShownDetailStatus &&
        entry->Note == mShownDetailNote &&
        entry->ResponseBody.size() == mShownDetailResponseBodySize) {
        return;
    }

    mShownDetailId = entry->Id;
    mShownDetailCompleted = entry->Completed;
    mShownDetailStatus = entry->StatusCode;
    mShownDetailNote = entry->Note;
    mShownDetailResponseBodySize = entry->ResponseBody.size();
    ShowEntry(entry);
}

void TrafficInspectorDialog::ShowEntry(const TrafficEntry *entry) {
    if (entry == nullptr) {
        mOverviewText->setPlainText("Select a request to inspect it.");
        PopulateHeaders(mRequestHeaders, {});
        mRequestBody->setPlainText("(no request selected)");
        PopulateHeaders(mResponseHeaders, {});
        mResponseBody->setPlainText("(no response selected)");
        return;
    }

    const QString status = entry->Aborted
        ? QStringLiteral("Aborted")
        : (entry->Completed
            ? QStringLiteral("%1 %2").arg(entry->StatusCode)
                  .arg(QString::fromStdString(entry->StatusReason)).trimmed()
            : QStringLiteral("Pending"));
    const QString duration = entry->Completed && entry->DurationMs >= 0.0
        ? QStringLiteral("%1 ms").arg(entry->DurationMs, 0, 'f', 2)
        : QStringLiteral("-");
    const QString peer = QStringLiteral("%1:%2")
        .arg(QString::fromStdString(entry->PeerIp))
        .arg(entry->PeerPort);

    QStringList lines;
    lines << QStringLiteral("Method:    %1").arg(QString::fromStdString(entry->Method));
    lines << QStringLiteral("URL:       %1").arg(BuildUrl(*entry));
    lines << QStringLiteral("Peer:      %1").arg(peer);
    lines << QStringLiteral("Path:      %1").arg(QString::fromStdString(entry->Path));
    lines << QStringLiteral("Route:     %1").arg(entry->MatchedRoute.empty()
        ? QStringLiteral("-") : QString::fromStdString(entry->MatchedRoute));
    lines << QStringLiteral("Handler:   %1").arg(entry->HandlerKind.empty()
        ? QStringLiteral("-") : QString::fromStdString(entry->HandlerKind));
    lines << QStringLiteral("Status:    %1").arg(status);
    lines << QStringLiteral("Duration:  %1").arg(duration);
    lines << QStringLiteral("State:     %1").arg(entry->Aborted
        ? QStringLiteral("Aborted")
        : (entry->Completed ? QStringLiteral("Completed") : QStringLiteral("In flight")));
    lines << QStringLiteral("Note:      %1").arg(entry->Note.empty()
        ? QStringLiteral("-") : QString::fromStdString(entry->Note));
    lines << QString();
    lines << QStringLiteral("Request body:  %1 byte(s)%2")
        .arg(static_cast<qulonglong>(entry->RequestBody.size()))
        .arg(entry->RequestBodyTruncated ? QStringLiteral(" (truncated)") : QString());
    lines << QStringLiteral("Response body: %1 byte(s)%2")
        .arg(static_cast<qulonglong>(entry->ResponseBody.size()))
        .arg(entry->ResponseBodyTruncated ? QStringLiteral(" (truncated)") : QString());

    mOverviewText->setPlainText(lines.join(QLatin1Char('\n')));
    PopulateHeaders(mRequestHeaders, entry->RequestHeaders);
    mRequestBody->setPlainText(FormatBody(entry->RequestBody, entry->RequestBodyTruncated,
                                          entry->RequestHeaders,
                                          QStringLiteral("(no request body)")));
    PopulateHeaders(mResponseHeaders, entry->ResponseHeaders);
    mResponseBody->setPlainText(FormatBody(entry->ResponseBody, entry->ResponseBodyTruncated,
                                           entry->ResponseHeaders,
                                           QStringLiteral("(empty response body)")));
}

void TrafficInspectorDialog::PopulateHeaders(
    QTableWidget *table, const std::vector<std::pair<std::string, std::string>> &headers) {
    table->clearContents();
    table->setRowCount(static_cast<int>(headers.size()));
    for (size_t row = 0; row < headers.size(); ++row) {
        const int r = static_cast<int>(row);
        table->setItem(r, 0, new QTableWidgetItem(QString::fromStdString(headers[row].first)));
        table->setItem(r, 1, new QTableWidgetItem(QString::fromStdString(headers[row].second)));
    }
}

bool TrafficInspectorDialog::MatchesFilters(const TrafficEntry &entry) const {
    if (mMethodFilter->currentIndex() > 0 &&
        entry.Method != mMethodFilter->currentText().toStdString())
        return false;

    switch (mStatusFilter->currentIndex()) {
    case 1: // Errors (4xx/5xx)
        if (!(entry.Completed && entry.StatusCode >= 400))
            return false;
        break;
    case 2: // 404 / Unhandled
        if (!(entry.StatusCode == 404 || entry.HandlerKind == "unhandled" ||
              (entry.Completed && entry.MatchedRoute.empty())))
            return false;
        break;
    case 3: // Pending
        if (entry.Completed)
            return false;
        break;
    case 4: // 2xx / 3xx
        if (!(entry.Completed && entry.StatusCode >= 200 && entry.StatusCode < 400))
            return false;
        break;
    default:
        break;
    }

    const QString needle = mSearchEdit->text().trimmed();
    if (!needle.isEmpty()) {
        const QString haystack = QString::fromStdString(
            entry.Method + " " + entry.Host + " " + entry.Uri + " " + entry.Path + " " +
            entry.MatchedRoute + " " + entry.HandlerKind + " " + entry.Note);
        if (!haystack.contains(needle, Qt::CaseInsensitive))
            return false;
    }
    return true;
}

const TrafficEntry *TrafficInspectorDialog::FindEntry(uint64_t id) const {
    if (id == 0)
        return nullptr;
    for (const TrafficEntry &entry : mSnapshot)
        if (entry.Id == id)
            return &entry;
    return nullptr;
}

const TrafficEntry *TrafficInspectorDialog::SelectedEntry() const {
    return FindEntry(mSelectedId);
}

int TrafficInspectorDialog::FindRowById(uint64_t id) const {
    for (int row = 0; row < mTable->rowCount(); ++row) {
        if (QTableWidgetItem *item = mTable->item(row, 0);
            item != nullptr && item->data(Qt::UserRole).toULongLong() == id)
            return row;
    }
    return -1;
}

void TrafficInspectorDialog::OnSelectionChanged() {
    const QModelIndexList rows = mTable->selectionModel()->selectedRows();
    if (rows.isEmpty())
        return;
    QTableWidgetItem *item = mTable->item(rows.first().row(), 0);
    if (item == nullptr)
        return;
    mSelectedId = item->data(Qt::UserRole).toULongLong();
    UpdateDetails();
}

void TrafficInspectorDialog::OnContextMenuRequested(const QPoint &pos) {
    QTableWidgetItem *item = mTable->itemAt(pos);
    if (item == nullptr)
        return;
    mTable->selectRow(item->row());
    const TrafficEntry *entry = SelectedEntry();
    if (entry == nullptr)
        return;

    // QMenu::exec runs a nested event loop, and the poll timer can replace mSnapshot while it is
    // open. Remember the id rather than keeping a pointer into the old snapshot.
    const uint64_t selectedId = entry->Id;

    QMenu menu(this);
    QAction *copyUrl = menu.addAction("Copy URL");
    QAction *copyCurl = menu.addAction("Copy as curl");
    QAction *copyLua = menu.addAction("Copy Lua route stub");
    QAction *chosen = menu.exec(mTable->viewport()->mapToGlobal(pos));
    if (chosen == nullptr)
        return;

    entry = FindEntry(selectedId);
    if (entry == nullptr)
        return;

    if (chosen == copyUrl)
        QApplication::clipboard()->setText(BuildUrl(*entry));
    else if (chosen == copyCurl)
        QApplication::clipboard()->setText(BuildCurl(*entry));
    else if (chosen == copyLua)
        QApplication::clipboard()->setText(BuildLuaStub(*entry));
}

void TrafficInspectorDialog::OnClearClicked() {
    if (mRecorder != nullptr)
        mRecorder->Clear();
    mSnapshot.clear();
    mSelectedId = 0;
    mLastRevision = mRecorder != nullptr ? mRecorder->GetRevision() : 0;
    RebuildTable();
    ShowEntry(nullptr);
}

void TrafficInspectorDialog::OnRecordToggled(bool enabled) {
    if (mRecorder != nullptr)
        mRecorder->SetEnabled(enabled);
    mRecordButton->setText(enabled ? "Recording" : "Record");
}

void TrafficInspectorDialog::OnFiltersChanged() {
    RebuildTable();
}

QString TrafficInspectorDialog::BuildUrl(const TrafficEntry &entry) const {
    QString host = QString::fromStdString(entry.Host);
    if (host.isEmpty())
        host = QStringLiteral("localhost");

    QString scheme = QStringLiteral("http");
    if (entry.IsHttps || host.endsWith(QStringLiteral(":%1").arg(mHttpsPort)) ||
        host.endsWith(QStringLiteral(":443")))
        scheme = QStringLiteral("https");

    QString uri = QString::fromStdString(entry.Uri.empty() ? entry.Path : entry.Uri);
    if (uri.isEmpty())
        uri = QStringLiteral("/");
    if (!uri.startsWith(QLatin1Char('/')))
        uri.prepend(QLatin1Char('/'));
    return scheme + QStringLiteral("://") + host + uri;
}

QString TrafficInspectorDialog::BuildCurl(const TrafficEntry &entry) const {
    const QString url = BuildUrl(entry);
    // The emulator's HTTPS certificate is self-signed, so a copied command needs -k to work.
    const QString insecure = url.startsWith(QStringLiteral("https://")) ? QStringLiteral(" -k") : QString();
    QString command = QStringLiteral("curl%1 -X %2 %3")
        .arg(insecure, QString::fromStdString(entry.Method), ShellQuote(url));

    for (const auto &[key, value] : entry.RequestHeaders) {
        QString lower = QString::fromStdString(key).toLower();
        if (lower == "host" || lower == "content-length" || lower == "connection" ||
            lower == "accept-encoding" || lower == "transfer-encoding")
            continue;
        command += QStringLiteral(" \\\n  -H %1")
            .arg(ShellQuote(QString::fromStdString(key + ": " + value)));
    }

    QStringList prefix;
    if (!entry.RequestBody.empty()) {
        if (entry.RequestBodyTruncated) {
            prefix << QStringLiteral("# Request body was truncated at 64 KiB; --data-raw omitted.");
        } else if (entry.RequestBody.find('\0') != std::string::npos) {
            prefix << QStringLiteral("# Request body is binary; --data-raw omitted.");
        } else {
            command += QStringLiteral(" \\\n  --data-raw %1")
                .arg(ShellQuote(QString::fromStdString(entry.RequestBody)));
        }
    }

    prefix << command;
    return prefix.join(QLatin1Char('\n'));
}

QString TrafficInspectorDialog::BuildLuaStub(const TrafficEntry &entry) const {
    QString route = QString::fromStdString(entry.MatchedRoute);
    if (route.isEmpty() || route.startsWith(QLatin1Char('<')))
        route = QString::fromStdString(entry.Path);
    if (route.isEmpty())
        route = QStringLiteral("/");
    route.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    route.replace(QLatin1Char('"'), QStringLiteral("\\\""));

    const QString status = entry.Completed ? QString::number(entry.StatusCode) : QStringLiteral("pending");
    QStringList lines;
    lines << QStringLiteral("-- Captured %1 %2 -> %3")
        .arg(QString::fromStdString(entry.Method),
             QString::fromStdString(entry.Uri),
             status);
    lines << QStringLiteral("emu:AddHandler(\"%1\", function(req)").arg(route);
    lines << QStringLiteral("    req:SendReplyString(200, \"OK\", \"TODO\")");
    lines << QStringLiteral("end)");
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}
