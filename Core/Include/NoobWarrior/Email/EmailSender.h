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
// File: EmailSender.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Sends email through the SMTP server in the email.* registry keys. Sending happens on a
//              worker thread, because an SMTP conversation can take seconds, and the result comes back
//              on the event loop.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace NoobWarrior {
class Core;

class EmailSender {
public:
    struct Message {
        std::string To;
        std::string Subject;
        std::string Text;
        std::string Html; // optional; sent alongside Text when set
    };

    struct Settings {
        bool Enabled { false };
        std::string Host;
        int Port { 587 };
        std::string Security { "starttls" }; // "starttls", "tls" or "none"
        std::string Username;
        std::string FromAddress;
        std::string FromName;
    };

    struct Record {
        int64_t Id { 0 };
        int64_t Time { 0 };
        std::string To;
        std::string Subject;
        bool Done { false };
        bool Ok { false };
        std::string Error;
    };

    enum class Response {
        Queued,
        Disabled,
        NotConfigured,
        BadAddress,
        Busy
    };

    using Callback = std::function<void(bool ok, const std::string &error)>;

    explicit EmailSender(Core *core);
    ~EmailSender();

    Settings ReadSettings();
    // Turned on, with a server and a from address.
    bool IsReady();
    Response Send(const Message &msg, Callback done = {});
    static const char *Describe(Response res);

    // The last few emails sent, newest first.
    std::vector<Record> GetRecent();

    // Keeps the SMTP password in the system keychain, or in email.smtp.password when there isn't one.
    // An empty password removes it. `where` is set to "keychain" or "registry".
    bool SetPassword(const std::string &password, std::string *where = nullptr, std::string *error = nullptr);
    bool HasPassword();

    static bool IsValidAddress(const std::string &address);
    static bool IsValidHost(const std::string &host);
    // The whole message as it goes over the wire, headers and CRLF line endings included.
    static std::string BuildMessage(const Settings &settings, const Message &msg, int64_t now, const std::string &messageId);

private:
    struct Job {
        Settings Config;
        std::string Password;
        std::string Data;
        std::string To;
        int64_t RecordId { 0 };
        Callback Done;
    };

    std::string ReadPassword();
    void Worker();
    void Finish(int64_t recordId, bool ok, const std::string &error, Callback done);

    Core *mCore;
    std::thread mThread;
    std::mutex mMutex;
    std::condition_variable mWake;
    std::deque<Job> mJobs;
    std::atomic<bool> mStop { false };
    std::shared_ptr<bool> mAlive;
    std::deque<Record> mRecent;
    int64_t mNextId { 1 };
};
}
