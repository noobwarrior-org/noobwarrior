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
// File: ShellWidget.cpp
// Started by: Hattozo
// Started on: 12/16/2026
// Description: Terminal-style noobWarrior shell that drives a Core Console directly.
#include "ShellWidget.h"
#include "Application.h"

#include <NoobWarrior/Console/Console.h>
#include <NoobWarrior/NoobWarrior.h>

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QStringDecoder>
#include <QTextBlock>
#include <QThread>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <mutex>
#include <streambuf>
#include <string>

using namespace NoobWarrior;

namespace {
#ifdef Q_OS_MACOS
constexpr Qt::KeyboardModifier kTermModifier = Qt::MetaModifier;
#else
constexpr Qt::KeyboardModifier kTermModifier = Qt::ControlModifier;
#endif

constexpr int kMaxBlocks = 5000;

const QColor kAnsiColors[8] = {
    QColor("#768390"), QColor("#e5534b"), QColor("#57ab5a"), QColor("#c69026"),
    QColor("#539bf5"), QColor("#b083f0"), QColor("#39c5cf"), QColor()
};
const QColor kAnsiBrightColors[8] = {
    QColor("#8b949e"), QColor("#f47067"), QColor("#6bc46d"), QColor("#daaa3f"),
    QColor("#6cb6ff"), QColor("#dcbdfb"), QColor("#56d4dd"), QColor()
};
}

namespace NoobWarrior {
class ShellOutputBuf : public std::streambuf {
public:
    explicit ShellOutputBuf(std::function<void(std::string_view)> sink) : mSink(std::move(sink)) {}

protected:
    int_type overflow(int_type ch) override {
        if (!traits_type::eq_int_type(ch, traits_type::eof())) {
            const char c = traits_type::to_char_type(ch);
            mSink(std::string_view(&c, 1));
        }
        return traits_type::not_eof(ch);
    }

    std::streamsize xsputn(const char *s, std::streamsize count) override {
        if (count > 0)
            mSink(std::string_view(s, static_cast<size_t>(count)));
        return count;
    }

private:
    std::function<void(std::string_view)> mSink;
};

class ShellTerminal : public QPlainTextEdit {
public:
    std::function<bool(const QString &)> OnSubmit;
    std::function<void()> OnInterrupt;
    std::function<void()> OnEndOfInput;

    explicit ShellTerminal(QWidget *parent) : QPlainTextEdit(parent) {
        setUndoRedoEnabled(false);
        setLineWrapMode(QPlainTextEdit::NoWrap);
        setAcceptDrops(false);
        setTabChangesFocus(false);
        setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    }

    void AppendOutput(std::string_view bytes) {
        const QString text = mDecoder.decode(QByteArrayView(bytes.data(), static_cast<qsizetype>(bytes.size())));
        QString plain;
        for (QChar ch : text) {
            if (mInEscape) {
                mEscape += ch;
                if (mEscape.size() == 1) {
                    if (ch != QLatin1Char('[')) {
                        mInEscape = false;
                        mEscape.clear();
                    }
                    continue;
                }
                const ushort u = ch.unicode();
                if (u >= 0x40 && u <= 0x7e) {
                    if (ch == QLatin1Char('m')) {
                        InsertStyled(plain);
                        plain.clear();
                        ApplySgr(mEscape.mid(1, mEscape.size() - 2));
                    }
                    mInEscape = false;
                    mEscape.clear();
                } else if (mEscape.size() > 32) {
                    mInEscape = false;
                    mEscape.clear();
                }
                continue;
            }
            if (ch.unicode() == 0x1b) {
                mInEscape = true;
                mEscape.clear();
                continue;
            }
            if (ch == QLatin1Char('\r') || ch.unicode() == 0x07)
                continue;
            plain += ch;
        }
        InsertStyled(plain);
    }

    void ResetOutputState() {
        mDecoder.resetState();
        mInEscape = false;
        mEscape.clear();
        mFormat = QTextCharFormat();
    }

    void CommitLine(const QString &suffix) {
        QTextCursor c(document());
        c.movePosition(QTextCursor::End);
        c.insertText(suffix, QTextCharFormat());
        mInputStart = c.position();
        setTextCursor(c);
        ScrollToBottom();
    }

    void ClearKeepingInputLine() {
        const QTextBlock block = document()->findBlock(mInputStart);
        const QString prompt = block.text().left(mInputStart - block.position());
        const QString input = InputText();
        clear();
        QTextCursor c(document());
        c.insertText(prompt, QTextCharFormat());
        mInputStart = c.position();
        c.insertText(input, QTextCharFormat());
        setTextCursor(c);
    }

    void ResetHistoryCursor() {
        mHistoryIndex = mHistory.size();
        mDraft.clear();
    }

protected:
    void keyPressEvent(QKeyEvent *e) override {
        const Qt::KeyboardModifiers mods = e->modifiers() & ~Qt::KeypadModifier;
        const bool term = mods == kTermModifier;

        if (e->matches(QKeySequence::Copy) && textCursor().hasSelection()) {
            copy();
            return;
        }
        if (term && e->key() == Qt::Key_C) {
            CommitLine(QStringLiteral("^C\n"));
            ResetHistoryCursor();
            if (OnInterrupt)
                OnInterrupt();
            return;
        }
        if (term && e->key() == Qt::Key_D) {
            if (InputText().isEmpty()) {
                CommitLine(QStringLiteral("\n"));
                if (OnEndOfInput)
                    OnEndOfInput();
            }
            return;
        }
        if (term && e->key() == Qt::Key_L) {
            ClearKeepingInputLine();
            return;
        }
        if (e->matches(QKeySequence::Paste)) {
            paste();
            return;
        }
        if (e->matches(QKeySequence::Cut)) {
            if (SelectionTouchesOutput())
                copy();
            else
                QPlainTextEdit::keyPressEvent(e);
            return;
        }
        if (e->matches(QKeySequence::Undo) || e->matches(QKeySequence::Redo))
            return;
        if (e->matches(QKeySequence::MoveToStartOfLine) || e->matches(QKeySequence::MoveToStartOfBlock)) {
            QTextCursor c = textCursor();
            c.setPosition(mInputStart);
            setTextCursor(c);
            return;
        }
        if (e->matches(QKeySequence::SelectStartOfLine) || e->matches(QKeySequence::SelectStartOfBlock)) {
            QTextCursor c = textCursor();
            if (c.position() >= mInputStart) {
                c.setPosition(mInputStart, QTextCursor::KeepAnchor);
                setTextCursor(c);
            }
            return;
        }
        if (e->matches(QKeySequence::DeleteStartOfWord)) {
            DeleteStartOfWordClamped();
            return;
        }
        if (e->matches(QKeySequence::DeleteEndOfWord)) {
            DeleteEndOfWordClamped();
            return;
        }
        if (e->matches(QKeySequence::DeleteEndOfLine)) {
            DeleteEndOfLineClamped();
            return;
        }
        if (e->matches(QKeySequence::DeleteCompleteLine)) {
            SetInputText(QString());
            return;
        }

        switch (e->key()) {
        case Qt::Key_Return:
        case Qt::Key_Enter:
            SubmitCurrent();
            return;
        case Qt::Key_Up:
            StepHistory(-1);
            return;
        case Qt::Key_Down:
            StepHistory(1);
            return;
        case Qt::Key_Tab:
        case Qt::Key_Backtab:
            return;
        case Qt::Key_Backspace: {
            const QTextCursor c = textCursor();
            if (SelectionTouchesOutput() || (!c.hasSelection() && c.position() <= mInputStart)) {
                if (c.position() < mInputStart || SelectionTouchesOutput())
                    MoveCursorIntoInput();
                return;
            }
#ifdef Q_OS_MACOS
            if (mods == Qt::ControlModifier) {
                QTextCursor del = c;
                if (!del.hasSelection())
                    del.setPosition(mInputStart, QTextCursor::KeepAnchor);
                del.removeSelectedText();
                setTextCursor(del);
                return;
            }
#endif
            break;
        }
        case Qt::Key_Delete: {
            const QTextCursor c = textCursor();
            if (SelectionTouchesOutput() || c.position() < mInputStart) {
                MoveCursorIntoInput();
                return;
            }
            break;
        }
        case Qt::Key_Left: {
            const QTextCursor c = textCursor();
            if (!c.hasSelection() && c.position() == mInputStart && !(mods & Qt::ShiftModifier))
                return;
            break;
        }
        default:
            break;
        }

        const QString text = e->text();
        if (!text.isEmpty() && text.at(0).isPrint() && !(mods & (Qt::ControlModifier | Qt::MetaModifier))) {
            InsertTyped(text);
            return;
        }
        QPlainTextEdit::keyPressEvent(e);
    }

    void inputMethodEvent(QInputMethodEvent *e) override {
        if (textCursor().position() < mInputStart || SelectionTouchesOutput())
            MoveCursorIntoInput();
        QPlainTextEdit::inputMethodEvent(e);
    }

    bool canInsertFromMimeData(const QMimeData *source) const override {
        return source != nullptr && source->hasText();
    }

    void insertFromMimeData(const QMimeData *source) override {
        if (source == nullptr || !source->hasText())
            return;
        QString text = source->text();
        text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
        text.replace(QLatin1Char('\t'), QStringLiteral("    "));
        const QStringList lines = text.split(QLatin1Char('\n'));
        QPointer<ShellTerminal> guard(this);
        for (qsizetype i = 0; i < lines.size(); ++i) {
            if (guard.isNull())
                break;
            InsertTyped(lines[i]);
            if (i + 1 < lines.size() && !SubmitCurrent())
                break;
        }
    }

    void contextMenuEvent(QContextMenuEvent *e) override {
        QMenu menu(this);
        QAction *copyAct = menu.addAction("Copy", this, &QPlainTextEdit::copy);
        copyAct->setEnabled(textCursor().hasSelection());
        QAction *pasteAct = menu.addAction("Paste", this, &QPlainTextEdit::paste);
        const QClipboard *cb = QApplication::clipboard();
        pasteAct->setEnabled(cb != nullptr && !cb->text().isEmpty());
        menu.addAction("Select All", this, &QPlainTextEdit::selectAll);
        menu.addSeparator();
        menu.addAction("Clear", this, [this]() { ClearKeepingInputLine(); });
        menu.exec(e->globalPos());
    }

private:
    QString InputText() const {
        QTextCursor c(document());
        c.setPosition(mInputStart);
        c.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
        return c.selectedText();
    }

    void SetInputText(const QString &text) {
        QTextCursor c(document());
        c.setPosition(mInputStart);
        c.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
        c.insertText(text, QTextCharFormat());
        setTextCursor(c);
        ScrollToBottom();
    }

    bool SelectionTouchesOutput() const {
        const QTextCursor c = textCursor();
        return c.hasSelection() && c.selectionStart() < mInputStart;
    }

    void MoveCursorIntoInput() {
        QTextCursor c = textCursor();
        c.movePosition(QTextCursor::End);
        setTextCursor(c);
    }

    void InsertTyped(const QString &text) {
        QTextCursor c = textCursor();
        if (c.position() < mInputStart || SelectionTouchesOutput()) {
            c.clearSelection();
            c.movePosition(QTextCursor::End);
        }
        c.insertText(text, QTextCharFormat());
        setTextCursor(c);
        ScrollToBottom();
    }

    void DeleteStartOfWordClamped() {
        QTextCursor c = textCursor();
        if (SelectionTouchesOutput() || (!c.hasSelection() && c.position() <= mInputStart)) {
            if (c.position() < mInputStart || SelectionTouchesOutput())
                MoveCursorIntoInput();
            return;
        }
        if (!c.hasSelection()) {
            const int anchor = c.position();
            c.movePosition(QTextCursor::PreviousWord);
            const int target = std::max(c.position(), mInputStart);
            c.setPosition(anchor);
            c.setPosition(target, QTextCursor::KeepAnchor);
        }
        c.removeSelectedText();
        setTextCursor(c);
    }

    void DeleteEndOfWordClamped() {
        QTextCursor c = textCursor();
        if (SelectionTouchesOutput() || c.position() < mInputStart) {
            MoveCursorIntoInput();
            return;
        }
        if (!c.hasSelection())
            c.movePosition(QTextCursor::NextWord, QTextCursor::KeepAnchor);
        c.removeSelectedText();
        setTextCursor(c);
    }

    void DeleteEndOfLineClamped() {
        QTextCursor c = textCursor();
        if (SelectionTouchesOutput() || c.position() < mInputStart) {
            MoveCursorIntoInput();
            return;
        }
        if (!c.hasSelection())
            c.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
        c.removeSelectedText();
        setTextCursor(c);
    }

    bool SubmitCurrent() {
        const QString line = InputText();
        CommitLine(QStringLiteral("\n"));
        if (!line.trimmed().isEmpty() && (mHistory.isEmpty() || mHistory.back() != line))
            mHistory.push_back(line);
        ResetHistoryCursor();
        bool keepOpen = true;
        if (OnSubmit)
            keepOpen = OnSubmit(line);
        ScrollToBottom();
        return keepOpen;
    }

    void StepHistory(int delta) {
        if (mHistory.isEmpty())
            return;
        if (mHistoryIndex == mHistory.size() && delta < 0)
            mDraft = InputText();
        const qsizetype next = std::clamp<qsizetype>(mHistoryIndex + delta, 0, mHistory.size());
        if (next == mHistoryIndex)
            return;
        mHistoryIndex = next;
        SetInputText(mHistoryIndex == mHistory.size() ? mDraft : mHistory[mHistoryIndex]);
    }

    void InsertStyled(const QString &text) {
        if (text.isEmpty())
            return;
        const QTextCursor view = textCursor();
        const bool followInput = !view.hasSelection() && view.position() >= mInputStart;
        const int offset = view.position() - mInputStart;

        QTextCursor c(document());
        c.setPosition(mInputStart);
        c.insertText(text, mFormat);
        mInputStart = c.position();
        TrimHistory();

        if (followInput) {
            QTextCursor moved(document());
            moved.setPosition(std::min(mInputStart + offset, document()->characterCount() - 1));
            setTextCursor(moved);
        }
        ScrollToBottom();
    }

    void TrimHistory() {
        const int excess = document()->blockCount() - kMaxBlocks;
        if (excess <= 0)
            return;
        QTextCursor c(document());
        c.movePosition(QTextCursor::Start);
        c.movePosition(QTextCursor::NextBlock, QTextCursor::KeepAnchor, excess);
        const int removed = c.selectionEnd() - c.selectionStart();
        c.removeSelectedText();
        mInputStart = std::max(0, mInputStart - removed);
    }

    void ApplySgr(const QString &params) {
        const QStringList parts = params.isEmpty() ? QStringList { QStringLiteral("0") } : params.split(QLatin1Char(';'));
        for (qsizetype i = 0; i < parts.size(); ++i) {
            const QString &part = parts[i];
            bool ok = false;
            const int n = part.isEmpty() ? 0 : part.toInt(&ok);
            if (!ok)
                continue;
            if ((n == 38 || n == 48) && i + 1 < parts.size()) {
                bool modeOk = false;
                const int mode = parts[i + 1].toInt(&modeOk);
                if (modeOk && mode == 5) {
                    i += 2;
                    continue;
                }
                if (modeOk && mode == 2) {
                    i += 4;
                    continue;
                }
            }
            if (n == 0) {
                mFormat = QTextCharFormat();
            } else if (n == 1) {
                mFormat.setFontWeight(QFont::Bold);
            } else if (n == 22) {
                mFormat.setFontWeight(QFont::Normal);
            } else if (n == 39) {
                mFormat.clearForeground();
            } else if ((n >= 30 && n <= 37) || (n >= 90 && n <= 97)) {
                const QColor color = n >= 90 ? kAnsiBrightColors[n - 90] : kAnsiColors[n - 30];
                if (color.isValid())
                    mFormat.setForeground(color);
                else
                    mFormat.clearForeground();
            }
        }
    }

    void ScrollToBottom() {
        if (QScrollBar *sb = verticalScrollBar(); sb != nullptr)
            sb->setValue(sb->maximum());
    }

    int mInputStart { 0 };
    QStringDecoder mDecoder { QStringDecoder::Utf8 };
    bool mInEscape { false };
    QString mEscape;
    QTextCharFormat mFormat;
    QStringList mHistory;
    qsizetype mHistoryIndex { 0 };
    QString mDraft;
};
}

struct ShellWidget::OutputState {
    std::mutex Mutex;
    ShellWidget *Widget { nullptr };
};

ShellWidget::ShellWidget(QWidget *parent) : QWidget(parent) {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(4);

    auto *toolbar = new QHBoxLayout();
    toolbar->setContentsMargins(0, 0, 0, 0);
    auto *clearBtn = new QPushButton("Clear", this);
    auto *restartBtn = new QPushButton("Restart", this);
    restartBtn->setToolTip("Close this shell and start a fresh one.");
    toolbar->addWidget(clearBtn);
    toolbar->addWidget(restartBtn);
    toolbar->addStretch();

    mTerminal = new ShellTerminal(this);
    mTerminal->OnSubmit = [this](const QString &line) { return Submit(line); };
    mTerminal->OnInterrupt = [this]() { Interrupt(); };
    mTerminal->OnEndOfInput = [this]() { EndOfInput(); };

    layout->addLayout(toolbar);
    layout->addWidget(mTerminal, 1);

    connect(clearBtn, &QPushButton::clicked, this, &ShellWidget::Clear);
    connect(restartBtn, &QPushButton::clicked, this, &ShellWidget::Restart);
    setFocusProxy(mTerminal);

    if (QCoreApplication *app = QCoreApplication::instance(); app != nullptr) {
        connect(app, &QCoreApplication::aboutToQuit, this, [this]() {
            mClosing = true;
            mConsole.reset();
        });
    }

    mOutputState = std::make_shared<OutputState>();
    mOutputState->Widget = this;
    std::shared_ptr<OutputState> state = mOutputState;
    mOutBuf = std::make_unique<ShellOutputBuf>([state](std::string_view bytes) {
        std::unique_lock<std::mutex> lock(state->Mutex);
        ShellWidget *widget = state->Widget;
        if (widget == nullptr)
            return;
        if (QThread::currentThread() == widget->thread()) {
            lock.unlock();
            widget->WriteOutput(bytes);
            return;
        }
        std::string copy(bytes);
        QMetaObject::invokeMethod(widget, [state, copy = std::move(copy)]() {
            ShellWidget *target = nullptr;
            {
                std::lock_guard<std::mutex> innerLock(state->Mutex);
                target = state->Widget;
            }
            if (target != nullptr)
                target->WriteOutput(copy);
        }, Qt::QueuedConnection);
    });
    mOut = std::make_unique<std::ostream>(mOutBuf.get());

    StartConsole();
}

ShellWidget::~ShellWidget() {
    mClosing = true;
    mConsole.reset();
    if (mOutputState) {
        std::lock_guard<std::mutex> lock(mOutputState->Mutex);
        mOutputState->Widget = nullptr;
    }
    mOut.reset();
    mOutBuf.reset();
}

void ShellWidget::Clear() {
    mTerminal->ClearKeepingInputLine();
    mTerminal->setFocus();
}

void ShellWidget::Restart() {
    if (mClosing)
        return;
    mConsole.reset();
    mTerminal->ResetOutputState();
    mTerminal->ResetHistoryCursor();
    mTerminal->CommitLine(QStringLiteral("\n"));
    StartConsole();
    mTerminal->setFocus();
}

void ShellWidget::StartConsole() {
    if (mClosing)
        return;
    if (gApp == nullptr || gApp->GetCore() == nullptr) {
        WriteOutput("\x1b[31mThe shell isn't available until noobWarrior finishes starting.\x1b[0m\n");
        return;
    }
    mConsole = std::make_unique<Console>(gApp->GetCore(), mOut.get(), nullptr);
    mConsole->SetInteractive(true);
    mConsole->Start();
    mOut->flush();
}

bool ShellWidget::Submit(const QString &line) {
    if (mClosing)
        return false;
    if (!mConsole)
        StartConsole();
    if (!mConsole)
        return false;
    mConsole->SubmitLine(line.toStdString());
    mOut->flush();
    if (!mConsole->IsRunning())
        ReportClosed();
    return !mClosing;
}

void ShellWidget::Interrupt() {
    if (mClosing)
        return;
    if (mConsole && mConsole->IsRunning()) {
        mConsole->Interrupt();
        mOut->flush();
    }
}

void ShellWidget::EndOfInput() {
    if (mClosing || !mConsole || !mConsole->IsRunning())
        return;
    mConsole->EndOfInput();
    mOut->flush();
    if (!mConsole->IsRunning())
        ReportClosed();
}

void ShellWidget::ReportClosed() {
    mConsole.reset();
    if (isWindow()) {
        mClosing = true;
        close();
        return;
    }
    mTerminal->ResetOutputState();
    WriteOutput("\x1b[33mThe shell closed, so a new one was started.\x1b[0m\n\n");
    StartConsole();
}

void ShellWidget::WriteOutput(std::string_view bytes) {
    mTerminal->AppendOutput(bytes);
}
