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
// File: ChangeHistory.cpp
// Started by: Hattozo
// Started on: 12/15/2026
// Description:
#include "ChangeHistory.h"

#include <utility>

using namespace NoobWarrior;

ChangeHistory::ChangeHistory(QObject* parent) : QObject(parent) {}

ChangeHistory::ScopedRecording::ScopedRecording(ChangeHistory* history, const QString& displayName)
    : mHistory(history)
{
    if (mHistory != nullptr)
        mId = mHistory->TryBeginRecording(displayName);
}

ChangeHistory::ScopedRecording::~ScopedRecording() {
    Cancel();
}

ChangeHistory::ScopedRecording::ScopedRecording(ScopedRecording&& other) noexcept
    : mHistory(std::exchange(other.mHistory, nullptr)),
      mId(std::exchange(other.mId, 0))
{}

ChangeHistory::ScopedRecording& ChangeHistory::ScopedRecording::operator=(ScopedRecording&& other) noexcept {
    if (this != &other) {
        Cancel();
        mHistory = std::exchange(other.mHistory, nullptr);
        mId = std::exchange(other.mId, 0);
    }
    return *this;
}

void ChangeHistory::ScopedRecording::AddAction(std::function<bool()> undo, std::function<bool()> redo) {
    if (IsActive())
        mHistory->AddAction(mId, std::move(undo), std::move(redo));
}

void ChangeHistory::ScopedRecording::Commit() {
    if (IsActive()) {
        const uint64_t id = std::exchange(mId, 0);
        mHistory->FinishRecording(id, FinishRecordingOperation::Commit);
    }
}

void ChangeHistory::ScopedRecording::Cancel() {
    if (IsActive()) {
        const uint64_t id = std::exchange(mId, 0);
        mHistory->FinishRecording(id, FinishRecordingOperation::Cancel);
    }
}

uint64_t ChangeHistory::TryBeginRecording(const QString& displayName) {
    if (mActiveRecording.has_value())
        return 0;
    const uint64_t id = mNextWaypointId++;
    mActiveRecording = Waypoint { id, displayName, {} };
    return id;
}

void ChangeHistory::AddAction(uint64_t recordingId, std::function<bool()> undo, std::function<bool()> redo) {
    if (!mActiveRecording.has_value() || mActiveRecording->Id != recordingId)
        return;
    mActiveRecording->Actions.push_back(Action { std::move(undo), std::move(redo) });
}

bool ChangeHistory::FinishRecording(uint64_t recordingId, FinishRecordingOperation op) {
    if (!mActiveRecording.has_value() || mActiveRecording->Id != recordingId)
        return false;

    Waypoint recording = std::move(*mActiveRecording);
    mActiveRecording.reset();

    if (op == FinishRecordingOperation::Cancel || recording.Actions.empty()) {
        emit Changed();
        return true;
    }

    mRedoStack.clear();
    mUndoStack.push_back(std::move(recording));
    while (mUndoStack.size() > kMaxWaypoints) {
        mBaseWaypointId = mUndoStack.front().Id;
        mUndoStack.erase(mUndoStack.begin());
    }
    emit Changed();
    return true;
}

void ChangeHistory::Record(const QString& displayName, std::function<bool()> undo, std::function<bool()> redo) {
    if (mActiveRecording.has_value()) {
        mActiveRecording->Actions.push_back(Action { std::move(undo), std::move(redo) });
        return;
    }
    const uint64_t id = TryBeginRecording(displayName);
    if (id == 0)
        return;
    AddAction(id, std::move(undo), std::move(redo));
    FinishRecording(id, FinishRecordingOperation::Commit);
}

QString ChangeHistory::GetUndoName() const {
    return mUndoStack.empty() ? QString() : mUndoStack.back().DisplayName;
}

QString ChangeHistory::GetRedoName() const {
    return mRedoStack.empty() ? QString() : mRedoStack.back().DisplayName;
}

bool ChangeHistory::Undo() {
    if (!CanUndo())
        return false;

    Waypoint waypoint = std::move(mUndoStack.back());
    mUndoStack.pop_back();

    bool ok = true;
    for (auto it = waypoint.Actions.rbegin(); it != waypoint.Actions.rend(); ++it) {
        if (it->Undo && !it->Undo())
            ok = false;
    }

    mRedoStack.push_back(std::move(waypoint));
    emit Changed();
    return ok;
}

bool ChangeHistory::Redo() {
    if (!CanRedo())
        return false;

    Waypoint waypoint = std::move(mRedoStack.back());
    mRedoStack.pop_back();

    bool ok = true;
    for (auto& action : waypoint.Actions) {
        if (action.Redo && !action.Redo())
            ok = false;
    }

    mUndoStack.push_back(std::move(waypoint));
    emit Changed();
    return ok;
}

void ChangeHistory::Clear() {
    mActiveRecording.reset();
    mUndoStack.clear();
    mRedoStack.clear();
    mBaseWaypointId = mNextWaypointId++;
    emit Changed();
}

void ChangeHistory::MarkSaved() {
    mSavedWaypointId = CurrentWaypointId();
    emit Changed();
}

void ChangeHistory::InvalidateSavedPoint() {
    mSavedWaypointId = UINT64_MAX;
    emit Changed();
}

bool ChangeHistory::IsAtSavedPoint() const {
    return CurrentWaypointId() == mSavedWaypointId;
}

uint64_t ChangeHistory::CurrentWaypointId() const {
    return mUndoStack.empty() ? mBaseWaypointId : mUndoStack.back().Id;
}
