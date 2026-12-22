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
// File: OutputDockWidget.cpp
// Started by: Hattozo
// Started on: 12/16/2026
// Description: Dockable Output window displaying application stdout and stderr.
#include "OutputDockWidget.h"

#include <QApplication>
#include <QClipboard>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QMetaObject>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QTextCursor>
#include <QVBoxLayout>

#include <algorithm>
#include <deque>
#include <iostream>
#include <mutex>
#include <streambuf>
#include <string>
#include <vector>

using namespace NoobWarrior;

namespace {
struct OutputEntry {
    std::string Text;
    bool IsStderr { false };
};

class OutputHub {
public:
    static OutputHub &Instance() {
        static OutputHub hub;
        return hub;
    }

    ~OutputHub() {
        if (!mInstalled)
            return;
        std::cout.flush();
        std::cerr.flush();
        std::cout.rdbuf(mOriginalCout);
        std::cerr.rdbuf(mOriginalCerr);
        mInstalled = false;
    }

    void Install();
    void Publish(const char *data, std::streamsize count, bool isStderr);

    void AddListener(QObject *obj, std::function<void(const QString &, bool)> cb) {
        std::lock_guard<std::mutex> lock(mMutex);
        mListeners.push_back({ QPointer<QObject>(obj), std::move(cb) });
    }

    void RemoveListener(QObject *obj) {
        std::lock_guard<std::mutex> lock(mMutex);
        std::erase_if(mListeners, [&](const Listener &l) {
            return l.Target.isNull() || l.Target.data() == obj;
        });
    }

    std::vector<OutputEntry> Snapshot() {
        std::lock_guard<std::mutex> lock(mMutex);
        return std::vector<OutputEntry>(mBuffer.begin(), mBuffer.end());
    }

    void ClearBuffer() {
        std::lock_guard<std::mutex> lock(mMutex);
        mBuffer.clear();
        mBufferedBytes = 0;
    }

private:
    // Without a console the original stream always fails, and passing that on would silence std::cerr.
    class TeeStreamBuf : public std::streambuf {
    public:
        TeeStreamBuf(std::streambuf *original, bool isStderr) :
            mOriginal(original),
            mIsStderr(isStderr)
        {}

    protected:
        int_type overflow(int_type ch) override {
            if (traits_type::eq_int_type(ch, traits_type::eof()))
                return traits_type::not_eof(ch);
            char c = traits_type::to_char_type(ch);
            if (mOriginal != nullptr)
                mOriginal->sputc(c);
            OutputHub::Instance().Publish(&c, 1, mIsStderr);
            return ch;
        }

        std::streamsize xsputn(const char *s, std::streamsize count) override {
            if (mOriginal != nullptr)
                mOriginal->sputn(s, count);
            OutputHub::Instance().Publish(s, count, mIsStderr);
            return count;
        }

        int sync() override {
            if (mOriginal != nullptr)
                mOriginal->pubsync();
            return 0;
        }

    private:
        std::streambuf *mOriginal { nullptr };
        bool mIsStderr { false };
    };

    struct Listener {
        QPointer<QObject> Target;
        std::function<void(const QString &, bool)> Callback;
    };

    static constexpr size_t kMaxBufferedBytes = 256 * 1024;

    std::mutex mMutex;
    bool mInstalled { false };
    std::streambuf *mOriginalCout { nullptr };
    std::streambuf *mOriginalCerr { nullptr };
    std::unique_ptr<TeeStreamBuf> mCoutTee;
    std::unique_ptr<TeeStreamBuf> mCerrTee;
    std::deque<OutputEntry> mBuffer;
    size_t mBufferedBytes { 0 };
    std::vector<Listener> mListeners;
};

void OutputHub::Install() {
    std::lock_guard<std::mutex> lock(mMutex);
    if (mInstalled)
        return;
    mInstalled = true;
    mOriginalCout = std::cout.rdbuf();
    mOriginalCerr = std::cerr.rdbuf();
    mCoutTee = std::make_unique<TeeStreamBuf>(mOriginalCout, false);
    mCerrTee = std::make_unique<TeeStreamBuf>(mOriginalCerr, true);
    std::cout.rdbuf(mCoutTee.get());
    std::cerr.rdbuf(mCerrTee.get());
}

void OutputHub::Publish(const char *data, std::streamsize count, bool isStderr) {
    if (data == nullptr || count <= 0)
        return;

    std::string chunk(data, static_cast<size_t>(count));
    std::vector<Listener> targets;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (!mBuffer.empty() && mBuffer.back().IsStderr == isStderr && mBuffer.back().Text.size() < 4096) {
            mBuffer.back().Text += chunk;
        } else {
            mBuffer.push_back({ chunk, isStderr });
        }
        mBufferedBytes += chunk.size();
        while (mBufferedBytes > kMaxBufferedBytes && !mBuffer.empty()) {
            mBufferedBytes -= mBuffer.front().Text.size();
            mBuffer.pop_front();
        }
        std::erase_if(mListeners, [](const Listener &l) { return l.Target.isNull(); });
        targets = mListeners;
    }

    if (targets.empty() || QCoreApplication::instance() == nullptr)
        return;

    QString qText = QString::fromUtf8(chunk.data(), static_cast<qsizetype>(chunk.size()));
    for (const Listener &l : targets) {
        QPointer<QObject> guard = l.Target;
        auto cb = l.Callback;
        QMetaObject::invokeMethod(guard.data(), [guard, cb, qText, isStderr]() {
            if (!guard.isNull())
                cb(qText, isStderr);
        }, Qt::QueuedConnection);
    }
}
}

void OutputDockWidget::InstallStreamCapture() {
    OutputHub::Instance().Install();
}

OutputDockWidget::OutputDockWidget(QWidget *parent) : QDockWidget("Output", parent) {
    InstallStreamCapture();

    setObjectName("SdkOutputDock");
    setAllowedAreas(Qt::AllDockWidgetAreas);

    auto *container = new QWidget(this);
    auto *layout = new QVBoxLayout(container);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(4);

    auto *toolbar = new QHBoxLayout();
    toolbar->setContentsMargins(0, 0, 0, 0);
    auto *clearBtn = new QPushButton("Clear", container);
    auto *copyBtn = new QPushButton("Copy All", container);
    toolbar->addWidget(copyBtn);
    toolbar->addWidget(clearBtn);
    toolbar->addStretch();

    mView = new QPlainTextEdit(container);
    mView->setReadOnly(true);
    mView->setLineWrapMode(QPlainTextEdit::NoWrap);
    mView->setMaximumBlockCount(5000);
    mView->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));

    connect(clearBtn, &QPushButton::clicked, this, &OutputDockWidget::Clear);
    connect(copyBtn, &QPushButton::clicked, this, [this]() {
        if (QClipboard *cb = QApplication::clipboard(); cb != nullptr)
            cb->setText(mView->toPlainText());
    });

    layout->addLayout(toolbar);
    layout->addWidget(mView, 1);
    setWidget(container);

    // Replay buffered startup logs.
    for (const OutputEntry &entry : OutputHub::Instance().Snapshot())
        AppendChunk(QString::fromUtf8(entry.Text.data(), static_cast<qsizetype>(entry.Text.size())), entry.IsStderr);

    OutputHub::Instance().AddListener(this, [this](const QString &text, bool isStderr) {
        AppendChunk(text, isStderr);
    });
}

OutputDockWidget::~OutputDockWidget() {
    OutputHub::Instance().RemoveListener(this);
}

void OutputDockWidget::Clear() {
    mView->clear();
    OutputHub::Instance().ClearBuffer();
}

void OutputDockWidget::AppendChunk(const QString &text, bool /*isStderr*/) {
    QScrollBar *sb = mView->verticalScrollBar();
    const bool atBottom = sb == nullptr || sb->value() >= sb->maximum() - 4;

    QTextCursor cursor = mView->textCursor();
    cursor.movePosition(QTextCursor::End);
    cursor.insertText(text);

    if (atBottom && sb != nullptr)
        sb->setValue(sb->maximum());
}
