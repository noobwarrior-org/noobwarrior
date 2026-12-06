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
// File: EmailSender.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Sends email through the SMTP server in the email.* registry keys.
#include <NoobWarrior/Email/EmailSender.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>
#include <NoobWarrior/Keychain/OsKeychain.h>

#include <curl/curl.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <format>
#include <string_view>

using namespace NoobWarrior;

namespace {
constexpr size_t kMaxQueued = 50;
constexpr size_t kRecentKept = 20;
const char *kKeychainPackage = "org.noobwarrior";
const char *kKeychainService = "smtp";
const char *kKeychainUser = "password";

std::string Base64(const std::string &data) {
    std::string out(4 * ((data.size() + 2) / 3), '\0');
    int n = EVP_EncodeBlock(reinterpret_cast<unsigned char *>(out.data()),
                            reinterpret_cast<const unsigned char *>(data.data()), static_cast<int>(data.size()));
    out.resize(n > 0 ? static_cast<size_t>(n) : 0);
    return out;
}

// Base64 in 76-character lines, as MIME wants for a body.
std::string Base64Body(const std::string &data) {
    std::string encoded = Base64(data), out;
    for (size_t i = 0; i < encoded.size(); i += 76)
        out += encoded.substr(i, 76) + "\r\n";
    return out;
}

std::string OneLine(std::string s) {
    for (char &c : s)
        if (c == '\r' || c == '\n' || c == '\t')
            c = ' ';
    return s;
}

bool IsAscii(const std::string &s) {
    for (unsigned char c : s)
        if (c >= 0x80 || c < 0x20)
            return false;
    return true;
}

// A header value that may hold any UTF-8, as RFC 2047 encoded words. Each word is short enough that
// its line, "Subject: " included, stays under 78 characters, and no character is split between two words.
std::string EncodeWords(const std::string &value) {
    std::string text = OneLine(value);
    if (IsAscii(text))
        return text;
    std::string out;
    size_t start = 0;
    while (start < text.size()) {
        size_t end = start;
        while (end < text.size()) {
            size_t len = 1;
            unsigned char c = static_cast<unsigned char>(text[end]);
            if (c >= 0xF0) len = 4;
            else if (c >= 0xE0) len = 3;
            else if (c >= 0xC0) len = 2;
            if (end + len - start > 39)
                break;
            end += len;
        }
        if (end == start)
            end = std::min(text.size(), start + 1);
        if (!out.empty())
            out += "\r\n ";
        out += "=?UTF-8?B?" + Base64(text.substr(start, end - start)) + "?=";
        start = end;
    }
    return out;
}

std::string RandomHex(size_t bytes) {
    std::vector<unsigned char> buf(bytes);
    if (RAND_bytes(buf.data(), static_cast<int>(buf.size())) != 1)
        for (auto &b : buf) b = static_cast<unsigned char>(std::rand());
    std::string out;
    for (unsigned char b : buf)
        out += std::format("{:02x}", b);
    return out;
}

struct Upload {
    const std::string *Data;
    size_t Pos;
};

size_t ReadUpload(char *buffer, size_t size, size_t count, void *userdata) {
    auto *upload = static_cast<Upload *>(userdata);
    size_t room = size * count;
    size_t left = upload->Data->size() - upload->Pos;
    size_t n = std::min(room, left);
    std::memcpy(buffer, upload->Data->data() + upload->Pos, n);
    upload->Pos += n;
    return n;
}

int CheckStop(void *userdata, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    return static_cast<std::atomic<bool> *>(userdata)->load() ? 1 : 0;
}
}

EmailSender::EmailSender(Core *core) : mCore(core), mAlive(std::make_shared<bool>(true)) {
    mThread = std::thread([this] { Worker(); });
}

EmailSender::~EmailSender() {
    *mAlive = false;
    mStop = true;
    mWake.notify_all();
    if (mThread.joinable())
        mThread.join();
}

EmailSender::Settings EmailSender::ReadSettings() {
    Settings s;
    Registry *reg = mCore->GetRegistry();
    if (reg == nullptr)
        return s;
    s.Enabled = reg->GetKeyValue<bool>("email.enabled").value_or(false);
    s.Host = reg->GetKeyValue<std::string>("email.smtp.host").value_or("");
    s.Port = static_cast<int>(reg->GetKeyValue<int64_t>("email.smtp.port").value_or(
        reg->GetKeyValue<int>("email.smtp.port").value_or(587)));
    s.Security = reg->GetKeyValue<std::string>("email.smtp.security").value_or("starttls");
    if (s.Security != "tls" && s.Security != "none")
        s.Security = "starttls";
    s.Username = reg->GetKeyValue<std::string>("email.smtp.username").value_or("");
    s.FromAddress = reg->GetKeyValue<std::string>("email.from.address").value_or("");
    s.FromName = reg->GetKeyValue<std::string>("email.from.name").value_or("");
    if (s.FromName.empty())
        s.FromName = reg->GetKeyValue<std::string>("emu.branding.title").value_or("noobWarrior");
    return s;
}

bool EmailSender::IsReady() {
    Settings s = ReadSettings();
    return s.Enabled && IsValidHost(s.Host) && s.Port > 0 && s.Port < 65536 && IsValidAddress(s.FromAddress);
}

const char *EmailSender::Describe(Response res) {
    switch (res) {
    case Response::Queued: return "Queued";
    case Response::Disabled: return "Email is turned off.";
    case Response::NotConfigured: return "Email isn't set up: it needs an SMTP server and a from address.";
    case Response::BadAddress: return "That isn't an email address.";
    case Response::Busy: return "Too many emails are waiting to be sent. Try again in a minute.";
    }
    return "Unknown";
}

bool EmailSender::IsValidAddress(const std::string &address) {
    if (address.empty() || address.size() > 254)
        return false;
    size_t at = address.find('@');
    if (at == std::string::npos || at == 0 || at != address.rfind('@') || at + 1 >= address.size())
        return false;
    for (unsigned char c : address) {
        if (c <= 0x20 || c == 0x7F || std::string_view("<>()[]\\,;:\"").find(static_cast<char>(c)) != std::string_view::npos)
            return false;
    }
    std::string domain = address.substr(at + 1);
    return domain.front() != '.' && domain.back() != '.' && domain.find("..") == std::string::npos;
}

bool EmailSender::IsValidHost(const std::string &host) {
    if (host.empty() || host.size() > 253)
        return false;
    for (unsigned char c : host)
        if (!std::isalnum(c) && c != '.' && c != '-' && c != ':' && c != '[' && c != ']')
            return false;
    return true;
}

std::string EmailSender::BuildMessage(const Settings &settings, const Message &msg, int64_t now, const std::string &messageId) {
    std::time_t t = static_cast<std::time_t>(now);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &t);
#else
    gmtime_r(&t, &utc);
#endif
    static const char *days[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    static const char *months[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    std::string date = std::format("{}, {:02} {} {} {:02}:{:02}:{:02} +0000", days[utc.tm_wday], utc.tm_mday,
                                   months[utc.tm_mon], utc.tm_year + 1900, utc.tm_hour, utc.tm_min, utc.tm_sec);

    std::string domain = settings.FromAddress.substr(settings.FromAddress.find('@') + 1);
    std::string from = settings.FromName.empty()
        ? "<" + settings.FromAddress + ">"
        : (IsAscii(settings.FromName) && settings.FromName.find_first_of("\"\\") == std::string::npos
            ? "\"" + settings.FromName + "\"" : EncodeWords(settings.FromName)) + " <" + settings.FromAddress + ">";

    std::string out;
    out += "Date: " + date + "\r\n";
    out += "From: " + from + "\r\n";
    out += "To: <" + OneLine(msg.To) + ">\r\n";
    out += "Subject: " + EncodeWords(msg.Subject) + "\r\n";
    out += "Message-ID: <" + messageId + "@" + domain + ">\r\n";
    out += "MIME-Version: 1.0\r\n";
    if (msg.Html.empty()) {
        out += "Content-Type: text/plain; charset=utf-8\r\n";
        out += "Content-Transfer-Encoding: base64\r\n\r\n";
        out += Base64Body(msg.Text);
    } else {
        std::string boundary = "nw-" + messageId;
        out += "Content-Type: multipart/alternative; boundary=\"" + boundary + "\"\r\n\r\n";
        out += "--" + boundary + "\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Transfer-Encoding: base64\r\n\r\n";
        out += Base64Body(msg.Text);
        out += "--" + boundary + "\r\nContent-Type: text/html; charset=utf-8\r\nContent-Transfer-Encoding: base64\r\n\r\n";
        out += Base64Body(msg.Html);
        out += "--" + boundary + "--\r\n";
    }
    return out;
}

EmailSender::Response EmailSender::Send(const Message &msg, Callback done) {
    Settings settings = ReadSettings();
    if (!settings.Enabled)
        return Response::Disabled;
    if (!IsReady())
        return Response::NotConfigured;
    if (!IsValidAddress(msg.To))
        return Response::BadAddress;

    Job job;
    job.Config = settings;
    job.Password = ReadPassword();
    job.To = msg.To;
    job.Data = BuildMessage(settings, msg, static_cast<int64_t>(std::time(nullptr)), RandomHex(16));
    job.Done = std::move(done);
    {
        std::lock_guard lock(mMutex);
        if (mJobs.size() >= kMaxQueued)
            return Response::Busy;
        Record record;
        record.Id = mNextId++;
        record.Time = static_cast<int64_t>(std::time(nullptr));
        record.To = msg.To;
        record.Subject = OneLine(msg.Subject);
        job.RecordId = record.Id;
        mRecent.push_front(record);
        while (mRecent.size() > kRecentKept)
            mRecent.pop_back();
        mJobs.push_back(std::move(job));
    }
    mWake.notify_one();
    return Response::Queued;
}

std::vector<EmailSender::Record> EmailSender::GetRecent() {
    std::lock_guard lock(mMutex);
    return { mRecent.begin(), mRecent.end() };
}

void EmailSender::Worker() {
    for (;;) {
        Job job;
        {
            std::unique_lock lock(mMutex);
            mWake.wait(lock, [this] { return mStop.load() || !mJobs.empty(); });
            if (mStop)
                return;
            job = std::move(mJobs.front());
            mJobs.pop_front();
        }

        CURL *curl = curl_easy_init();
        if (curl == nullptr) {
            Finish(job.RecordId, false, "Couldn't start curl.", std::move(job.Done));
            continue;
        }
        const Settings &s = job.Config;
        std::string url = std::format("{}://{}:{}", s.Security == "tls" ? "smtps" : "smtp", s.Host, s.Port);
        std::string from = "<" + s.FromAddress + ">";
        curl_slist *rcpt = curl_slist_append(nullptr, ("<" + job.To + ">").c_str());
        Upload upload { &job.Data, 0 };
        char errorBuffer[CURL_ERROR_SIZE] = {};

        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        if (s.Security == "starttls")
            curl_easy_setopt(curl, CURLOPT_USE_SSL, static_cast<long>(CURLUSESSL_ALL));
        curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, static_cast<long>(CURLSSLOPT_NATIVE_CA));
        if (!s.Username.empty()) {
            curl_easy_setopt(curl, CURLOPT_USERNAME, s.Username.c_str());
            curl_easy_setopt(curl, CURLOPT_PASSWORD, job.Password.c_str());
        }
        curl_easy_setopt(curl, CURLOPT_MAIL_FROM, from.c_str());
        curl_easy_setopt(curl, CURLOPT_MAIL_RCPT, rcpt);
        curl_easy_setopt(curl, CURLOPT_READFUNCTION, ReadUpload);
        curl_easy_setopt(curl, CURLOPT_READDATA, &upload);
        curl_easy_setopt(curl, CURLOPT_UPLOAD, 1L);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 60L);
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, CheckStop);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &mStop);
        curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errorBuffer);

        CURLcode res = curl_easy_perform(curl);
        std::string error;
        if (res != CURLE_OK) {
            error = errorBuffer[0] != '\0' ? errorBuffer : curl_easy_strerror(res);
            long code = 0;
            if (curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code) == CURLE_OK && code > 0)
                error += std::format(" (the server answered {})", code);
        }
        curl_slist_free_all(rcpt);
        curl_easy_cleanup(curl);
        Finish(job.RecordId, res == CURLE_OK, error, std::move(job.Done));
    }
}

void EmailSender::Finish(int64_t recordId, bool ok, const std::string &error, Callback done) {
    std::weak_ptr<bool> alive = mAlive;
    mCore->RunOnEventLoop([this, alive, recordId, ok, error, done = std::move(done)] {
        std::shared_ptr<bool> still = alive.lock();
        if (!still || !*still)
            return;
        {
            std::lock_guard lock(mMutex);
            for (Record &r : mRecent) {
                if (r.Id == recordId) {
                    r.Done = true;
                    r.Ok = ok;
                    r.Error = error;
                }
            }
        }
        if (ok)
            mCore->Out("Email", "Sent email #{}", recordId);
        else
            mCore->Out("Email", "Couldn't send email #{}: {}", recordId, error);
        if (done)
            done(ok, error);
    });
}

std::string EmailSender::ReadPassword() {
    OsKeychain::Error err;
    std::string password = OsKeychain::GetPassword(kKeychainPackage, kKeychainService, kKeychainUser, err);
    if (!err)
        return password;
    Registry *reg = mCore->GetRegistry();
    return reg != nullptr ? reg->GetKeyValue<std::string>("email.smtp.password").value_or("") : "";
}

bool EmailSender::HasPassword() {
    return !ReadPassword().empty();
}

bool EmailSender::SetPassword(const std::string &password, std::string *where, std::string *error) {
    Registry *reg = mCore->GetRegistry();
    OsKeychain::Error err;
    if (password.empty()) {
        OsKeychain::DeletePassword(kKeychainPackage, kKeychainService, kKeychainUser, err);
        if (reg != nullptr)
            reg->SetKeyValue<std::string>("email.smtp.password", "");
        return true;
    }
    OsKeychain::SetPassword(kKeychainPackage, kKeychainService, kKeychainUser, password, err);
    if (!err) {
        if (reg != nullptr)
            reg->SetKeyValue<std::string>("email.smtp.password", "");
        if (where) *where = "keychain";
        return true;
    }
    if (reg == nullptr) {
        if (error) *error = err.Message;
        return false;
    }
    reg->SetKeyValue<std::string>("email.smtp.password", password);
    reg->SetKeyComment("email.smtp.password", "The SMTP password, kept here only because the system keychain couldn't store it.");
    if (where) *where = "registry";
    return true;
}
