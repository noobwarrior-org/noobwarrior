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
// File: ChangeHistory.h
// Started by: Hattozo
// Started on: 12/15/2026
// Description: Centralized ChangeHistoryService-style undo/redo recorder for the SDK.
#pragma once
#include <QObject>
#include <QString>

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace NoobWarrior {
enum class FinishRecordingOperation {
    Cancel,
    Commit
};

class ChangeHistory : public QObject {
    Q_OBJECT
public:
    explicit ChangeHistory(QObject* parent = nullptr);

    struct Action {
        std::function<bool()> Undo;
        std::function<bool()> Redo;
    };

    class ScopedRecording {
    public:
        ScopedRecording(ChangeHistory* history, const QString& displayName);
        ~ScopedRecording();
        ScopedRecording(const ScopedRecording&) = delete;
        ScopedRecording& operator=(const ScopedRecording&) = delete;
        ScopedRecording(ScopedRecording&& other) noexcept;
        ScopedRecording& operator=(ScopedRecording&& other) noexcept;

        bool IsActive() const { return mHistory != nullptr && mId != 0; }
        void AddAction(std::function<bool()> undo, std::function<bool()> redo);
        void Commit();
        void Cancel();
    private:
        ChangeHistory* mHistory { nullptr };
        uint64_t mId { 0 };
    };

    uint64_t TryBeginRecording(const QString& displayName);
    void AddAction(uint64_t recordingId, std::function<bool()> undo, std::function<bool()> redo);
    bool FinishRecording(uint64_t recordingId, FinishRecordingOperation op);
    bool IsRecording() const { return mActiveRecording.has_value(); }

    void Record(const QString& displayName, std::function<bool()> undo, std::function<bool()> redo);

    bool CanUndo() const { return !mUndoStack.empty() && !mActiveRecording.has_value(); }
    bool CanRedo() const { return !mRedoStack.empty() && !mActiveRecording.has_value(); }
    QString GetUndoName() const;
    QString GetRedoName() const;

    bool Undo();
    bool Redo();
    void Clear();

    void MarkSaved();
    void InvalidateSavedPoint();
    bool IsAtSavedPoint() const;
signals:
    void Changed();
private:
    struct Waypoint {
        uint64_t Id { 0 };
        QString DisplayName;
        std::vector<Action> Actions;
    };

    static constexpr size_t kMaxWaypoints = 100;

    uint64_t CurrentWaypointId() const;

    std::vector<Waypoint> mUndoStack;
    std::vector<Waypoint> mRedoStack;
    std::optional<Waypoint> mActiveRecording;
    uint64_t mBaseWaypointId { 0 };
    uint64_t mNextWaypointId { 1 };
    uint64_t mSavedWaypointId { 0 };
};
}
