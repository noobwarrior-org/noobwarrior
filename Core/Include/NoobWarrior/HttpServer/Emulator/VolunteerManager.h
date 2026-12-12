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
// File: VolunteerManager.h
// Started by: Hattozo
// Started on: 12/9/2026
// Description: Polls a master server for workshop jobs and hosts them for players
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <thread>

#include <nlohmann/json.hpp>

namespace NoobWarrior {
class ServerEmulator;

class VolunteerManager {
public:
    explicit VolunteerManager(ServerEmulator *emulator);
    ~VolunteerManager();

    void Start();
    void Stop();

private:
    struct Job {
        std::string JobId;
        std::string MasterUrl;
        std::string MasterToken;
        std::string Hash;
        std::string Name;
        std::string UploaderIdentity;
        std::string DownloadUrl;
        std::string ManifestSignature;
        std::string ManifestCanonical;
        std::string MasterPublicKey;
        std::string Path;
        int64_t SubmissionId {0};
        int64_t SizeBytes {0};
        int64_t PlaceId {0};
        std::string EngineVersion;
        int MaxPlayers {16};
        int GamePort {0};
        int Players {0};
        bool Ready {false};
        time_t IdleSince {0};
        time_t StartedAt {0};
        nlohmann::json Dependencies;
    };

    ServerEmulator *mEmulator;
    std::thread mThread;
    std::atomic<bool> mRunning {false};
    std::mutex mMutex;
    std::condition_variable mCv;
    std::map<std::string, Job> mJobs;
    std::map<std::string, std::string> mPinnedMasterKeys;

    void Loop();
    void Tick();
    bool RegisterHost(const std::string &masterUrl, const std::string &token,
                      std::string &masterDomain, int localPort, int localHttpsPort);
    void Poll(const std::string &masterUrl, const std::string &token, const std::string &masterDomain);
    void AcceptJob(const std::string &masterUrl, const std::string &token,
                   const std::string &masterDomain, const nlohmann::json &payload);
    void ServiceJobs();
    void StopJob(const std::string &jobId, const char *state);
    void Report(const Job &job, const char *state, const std::string &error = {});
};
}
