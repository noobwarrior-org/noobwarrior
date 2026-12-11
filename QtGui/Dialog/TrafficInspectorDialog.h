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
// File: TrafficInspectorDialog.h
// Started by: Hattozo
// Started on: 12/11/2026
// Description: Qt window that inspects the emulator's live HTTP request log.
#pragma once
#include <NoobWarrior/HttpServer/Base/TrafficRecorder.h>

#include <QDialog>
#include <QString>

#include <cstdint>
#include <vector>

class QCheckBox;
class QCloseEvent;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPoint;
class QPushButton;
class QSplitter;
class QTabWidget;
class QTableWidget;
class QTimer;

namespace NoobWarrior {
class TrafficInspectorDialog : public QDialog {
    Q_OBJECT
public:
    TrafficInspectorDialog(QWidget *parent = nullptr);
    ~TrafficInspectorDialog() override;

    void InitWidgets();

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void PollRecorder();
    void RefreshSnapshot();
    void RebuildTable();
    void UpdateDetails();
    void ShowEntry(const TrafficEntry *entry);
    void PopulateHeaders(QTableWidget *table,
                         const std::vector<std::pair<std::string, std::string>> &headers);
    bool MatchesFilters(const TrafficEntry &entry) const;
    const TrafficEntry *FindEntry(uint64_t id) const;
    const TrafficEntry *SelectedEntry() const;
    int FindRowById(uint64_t id) const;

    QString BuildUrl(const TrafficEntry &entry) const;
    QString BuildCurl(const TrafficEntry &entry) const;
    QString BuildLuaStub(const TrafficEntry &entry) const;

    void OnSelectionChanged();
    void OnContextMenuRequested(const QPoint &pos);
    void OnClearClicked();
    void OnRecordToggled(bool enabled);
    void OnFiltersChanged();

    TrafficRecorder *mRecorder { nullptr };

    QPushButton *mRecordButton { nullptr };
    QPushButton *mClearButton { nullptr };
    QLineEdit *mSearchEdit { nullptr };
    QComboBox *mStatusFilter { nullptr };
    QComboBox *mMethodFilter { nullptr };
    QCheckBox *mAutoScroll { nullptr };
    QCheckBox *mKeepRecording { nullptr };
    QLabel *mCountLabel { nullptr };

    QSplitter *mSplitter { nullptr };
    QTableWidget *mTable { nullptr };
    QTabWidget *mTabs { nullptr };
    QPlainTextEdit *mOverviewText { nullptr };
    QTableWidget *mRequestHeaders { nullptr };
    QPlainTextEdit *mRequestBody { nullptr };
    QTableWidget *mResponseHeaders { nullptr };
    QPlainTextEdit *mResponseBody { nullptr };

    QTimer *mPollTimer { nullptr };

    std::vector<TrafficEntry> mSnapshot;
    uint64_t mLastRevision { 0 };
    uint64_t mSelectedId { 0 };
    uint64_t mShownDetailId { 0 };
    bool mShownDetailCompleted { false };
    int mShownDetailStatus { 0 };
    std::string mShownDetailNote;
    size_t mShownDetailResponseBodySize { 0 };
    int mHttpsPort { 53640 };
};
}
