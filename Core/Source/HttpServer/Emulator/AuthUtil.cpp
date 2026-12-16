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
// File: AuthUtil.cpp
// Started by: Hattozo
// Started on: 7/2/2026
// Description:
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/Email/EmailSender.h>
#include <NoobWarrior/EmuDb/EmuDb.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/Keychain/MasterKeychain.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/Log.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>

#include <openssl/crypto.h>
#include <openssl/rand.h>
#include <openssl/kdf.h>
#include <openssl/params.h>
#include <openssl/core_names.h>
#include <openssl/evp.h>

#include <algorithm>
#include <charconv>
#include <format>
#include <ctime>

namespace NoobWarrior {
namespace AuthUtil {

std::string ToHex(const unsigned char *bytes, size_t len) {
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; i++)
        out += std::format("{:02x}", bytes[i]);
    return out;
}

bool FromHex(const std::string &hex, std::vector<unsigned char> &out) {
    if (hex.size() % 2 != 0) return false;
    out.clear();
    out.reserve(hex.size() / 2);
    for (size_t i = 0; i < hex.size(); i += 2) {
        unsigned int byte = 0;
        auto [ptr, ec] = std::from_chars(hex.data() + i, hex.data() + i + 2, byte, 16);
        if (ec != std::errc() || ptr != hex.data() + i + 2) return false;
        out.push_back(static_cast<unsigned char>(byte));
    }
    return true;
}

static constexpr char kB64Url[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

std::string Base64UrlEncode(std::string_view data) {
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 3 <= data.size(); i += 3) {
        uint32_t n = (static_cast<unsigned char>(data[i]) << 16) |
                     (static_cast<unsigned char>(data[i + 1]) << 8) |
                     static_cast<unsigned char>(data[i + 2]);
        out += kB64Url[(n >> 18) & 63];
        out += kB64Url[(n >> 12) & 63];
        out += kB64Url[(n >> 6) & 63];
        out += kB64Url[n & 63];
    }
    if (size_t rem = data.size() - i; rem == 1) {
        uint32_t n = static_cast<unsigned char>(data[i]) << 16;
        out += kB64Url[(n >> 18) & 63];
        out += kB64Url[(n >> 12) & 63];
    } else if (rem == 2) {
        uint32_t n = (static_cast<unsigned char>(data[i]) << 16) |
                     (static_cast<unsigned char>(data[i + 1]) << 8);
        out += kB64Url[(n >> 18) & 63];
        out += kB64Url[(n >> 12) & 63];
        out += kB64Url[(n >> 6) & 63];
    }
    return out;
}

std::optional<std::string> Base64UrlDecode(std::string_view encoded) {
    auto value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '-') return 62;
        if (c == '_') return 63;
        return -1;
    };
    std::string out;
    out.reserve(encoded.size() / 4 * 3 + 2);
    uint32_t buf = 0;
    int bits = 0;
    for (char c : encoded) {
        int v = value(c);
        if (v < 0)
            return std::nullopt;
        buf = (buf << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += static_cast<char>((buf >> bits) & 0xFF);
        }
    }
    return out;
}

bool RandomBytes(unsigned char *out, size_t len) {
    return RAND_bytes(out, static_cast<int>(len)) == 1;
}

std::string RandomHex(size_t numBytes) {
    std::vector<unsigned char> bytes(numBytes);
    if (!RandomBytes(bytes.data(), numBytes))
        return "";
    return ToHex(bytes.data(), numBytes);
}

std::string HashPassword(const std::string &password, const std::vector<unsigned char> &salt) {
    if (salt.size() != kSaltLength)
        return "";

    unsigned char hash[kHashLength];
    uint32_t t_cost = 2, m_cost = 1u << 16, lanes = 1, threads = 1;
    EVP_KDF *kdf = EVP_KDF_fetch(nullptr, "ARGON2ID", nullptr);
    EVP_KDF_CTX *kctx = kdf ? EVP_KDF_CTX_new(kdf) : nullptr;
    EVP_KDF_free(kdf);
    OSSL_PARAM params[] = {
        OSSL_PARAM_octet_string(OSSL_KDF_PARAM_PASSWORD, const_cast<char*>(password.data()), password.size()),
        OSSL_PARAM_octet_string(OSSL_KDF_PARAM_SALT, const_cast<unsigned char*>(salt.data()), kSaltLength),
        OSSL_PARAM_uint32(OSSL_KDF_PARAM_ITER, &t_cost),
        OSSL_PARAM_uint32(OSSL_KDF_PARAM_ARGON2_MEMCOST, &m_cost),
        OSSL_PARAM_uint32(OSSL_KDF_PARAM_ARGON2_LANES, &lanes),
        OSSL_PARAM_uint32(OSSL_KDF_PARAM_THREADS, &threads),
        OSSL_PARAM_END
    };
    bool ok = kctx && EVP_KDF_derive(kctx, hash, kHashLength, params) > 0;
    EVP_KDF_CTX_free(kctx);
    if (!ok)
        return "";
    return ToHex(hash, kHashLength);
}

bool VerifyPassword(const std::string &password, const std::string &saltHex, const std::string &storedHashHex) {
    std::vector<unsigned char> salt;
    if (!FromHex(saltHex, salt) || salt.size() != kSaltLength)
        return false;

    std::string computed = HashPassword(password, salt);
    if (computed.empty() || computed.size() != storedHashHex.size())
        return false;
    return CRYPTO_memcmp(computed.data(), storedHashHex.data(), computed.size()) == 0;
}

std::string ExtractCookieValue(const char *cookieHeader, std::string_view name) {
    if (cookieHeader == nullptr) return "";
    std::string_view hdr(cookieHeader);
    size_t pos = 0;
    while (pos < hdr.size()) {
        while (pos < hdr.size() && (hdr[pos] == ' ' || hdr[pos] == ';')) pos++;
        size_t eq = hdr.find('=', pos);
        if (eq == std::string_view::npos) break;
        size_t end = hdr.find(';', eq);
        if (end == std::string_view::npos) end = hdr.size();
        if (hdr.substr(pos, eq - pos) == name)
            return std::string(hdr.substr(eq + 1, end - eq - 1));
        pos = end;
    }
    return "";
}

bool GenerateEd25519(std::string &privHex, std::string &pubHex) {
    EVP_PKEY *pkey = EVP_PKEY_Q_keygen(nullptr, nullptr, "ED25519");
    if (pkey == nullptr)
        return false;
    unsigned char priv[32], pub[32];
    size_t privLen = sizeof(priv), pubLen = sizeof(pub);
    bool ok = EVP_PKEY_get_raw_private_key(pkey, priv, &privLen) == 1 && privLen == 32 &&
              EVP_PKEY_get_raw_public_key(pkey, pub, &pubLen) == 1 && pubLen == 32;
    EVP_PKEY_free(pkey);
    if (!ok)
        return false;
    privHex = ToHex(priv, sizeof(priv));
    pubHex = ToHex(pub, sizeof(pub));
    return true;
}

std::string Ed25519Sign(const std::string &privHex, std::string_view message) {
    std::vector<unsigned char> priv;
    if (!FromHex(privHex, priv) || priv.size() != 32)
        return "";
    EVP_PKEY *pkey = EVP_PKEY_new_raw_private_key(EVP_PKEY_ED25519, nullptr, priv.data(), priv.size());
    if (pkey == nullptr)
        return "";
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    unsigned char sig[64];
    size_t sigLen = sizeof(sig);
    std::string out;
    if (ctx != nullptr && EVP_DigestSignInit(ctx, nullptr, nullptr, nullptr, pkey) == 1 &&
        EVP_DigestSign(ctx, sig, &sigLen, reinterpret_cast<const unsigned char *>(message.data()), message.size()) == 1 &&
        sigLen == 64)
        out = ToHex(sig, sigLen);
    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(pkey);
    return out;
}

bool Ed25519Verify(const std::string &pubHex, std::string_view message, const std::string &sigHex) {
    std::vector<unsigned char> pub, sig;
    if (!FromHex(pubHex, pub) || pub.size() != 32)
        return false;
    if (!FromHex(sigHex, sig) || sig.size() != 64)
        return false;
    EVP_PKEY *pkey = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, pub.data(), pub.size());
    if (pkey == nullptr)
        return false;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    bool ok = ctx != nullptr && EVP_DigestVerifyInit(ctx, nullptr, nullptr, nullptr, pkey) == 1 &&
              EVP_DigestVerify(ctx, sig.data(), sig.size(),
                               reinterpret_cast<const unsigned char *>(message.data()), message.size()) == 1;
    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(pkey);
    return ok;
}

static int64_t ResolveStoredRank(int64_t stored) {
    if (stored < kUserRankMin)
        return kUserRankDefault;
    return ClampUserRank(stored);
}

std::optional<SessionUser> CheckPassword(EmuDb *master, const std::string &name, const std::string &password) {
    if (master == nullptr || master->Fail() || name.empty() || password.empty())
        return std::nullopt;

    Statement stmt = master->PrepareStatement(
        "SELECT Id, Name, DisplayName, COALESCE(Rank, -1), PasswordHash, PasswordSalt FROM User "
        "WHERE Name = ? COLLATE NOCASE;"
    );
    stmt.Bind(1, name);
    if (stmt.Step() != SQLITE_ROW) {
        // Hash anyway, so a name that doesn't exist takes as long to refuse as a wrong password.
        VerifyPassword(password, std::string(kSaltLength * 2, '0'), "");
        return std::nullopt;
    }
    if (!VerifyPassword(password, stmt.GetStringFromColumnIndex(5), stmt.GetStringFromColumnIndex(4)))
        return std::nullopt;

    SessionUser user;
    user.id = stmt.GetInt64FromColumnIndex(0);
    user.name = stmt.GetStringFromColumnIndex(1);
    user.displayName = stmt.GetStringFromColumnIndex(2);
    if (user.displayName.empty())
        user.displayName = user.name;
    user.rank = ResolveStoredRank(stmt.GetInt64FromColumnIndex(3));
    return user;
}

std::optional<SessionUser> GetAccount(EmuDb *master, int64_t id) {
    if (master == nullptr || master->Fail())
        return std::nullopt;
    Statement stmt = master->PrepareStatement("SELECT Id, Name, DisplayName, COALESCE(Rank, -1) FROM User WHERE Id = ?;");
    stmt.Bind(1, id);
    if (stmt.Step() != SQLITE_ROW)
        return std::nullopt;
    SessionUser user;
    user.id = stmt.GetInt64FromColumnIndex(0);
    user.name = stmt.GetStringFromColumnIndex(1);
    user.displayName = stmt.GetStringFromColumnIndex(2);
    if (user.displayName.empty())
        user.displayName = user.name;
    user.rank = ResolveStoredRank(stmt.GetInt64FromColumnIndex(3));
    return user;
}

std::optional<SessionUser> ResolveSessionUser(EmuDb *master, const std::string &token, int64_t ttlSeconds) {
    if (master == nullptr || master->Fail() || token.empty())
        return std::nullopt;

    // ttlSeconds <= 0 disables expiry; otherwise a session idle longer than the TTL no longer resolves.
    Statement stmt = master->PrepareStatement(
        "SELECT u.Id, u.Name, u.DisplayName, COALESCE(u.Rank, -1) FROM LoginSession s "
        "JOIN User u ON u.Id = s.UserId "
        "WHERE s.Token = ? AND (? <= 0 OR (unixepoch() - s.LastUsedTimestamp) < ?) "
        "AND NOT EXISTS (SELECT 1 FROM UserBan b WHERE b.UserId = u.Id AND b.LiftedAt IS NULL "
        "AND (b.ExpiresAt IS NULL OR b.ExpiresAt > unixepoch()));"
    );
    stmt.Bind(1, token);
    stmt.Bind(2, ttlSeconds);
    stmt.Bind(3, ttlSeconds);
    if (stmt.Step() != SQLITE_ROW)
        return std::nullopt;

    SessionUser user;
    user.id = stmt.GetInt64FromColumnIndex(0);
    user.name = stmt.GetStringFromColumnIndex(1);
    user.displayName = stmt.GetStringFromColumnIndex(2);
    if (user.displayName.empty())
        user.displayName = user.name;
    // A NULL Rank column comes back as -1 (see the COALESCE above) and means the account predates
    // ranks, or was made by CreateLocalAccount, which does not set one. Resolve that to the lowest
    // logged-in rank rather than to 0, which is the rank of somebody with no account at all.
    user.rank = ResolveStoredRank(stmt.GetInt64FromColumnIndex(3));

    // Keep the session fresh so the idle-TTL check above (and ReapExpiredSessions) doesn't reap active players.
    Statement touch = master->PrepareStatement(
        "UPDATE LoginSession SET LastUsedTimestamp = unixepoch() WHERE Token = ?;"
    );
    touch.Bind(1, token);
    if (touch.Step() == SQLITE_DONE)
        master->MarkDirty();

    return user;
}

static constexpr const char *kActiveBanCondition =
    "LiftedAt IS NULL AND (ExpiresAt IS NULL OR ExpiresAt > unixepoch())";

std::optional<UserBan> GetActiveBan(EmuDb *db, int64_t userId) {
    if (db == nullptr || db->Fail())
        return std::nullopt;
    Statement stmt = db->PrepareStatement(std::format(
        "SELECT Id, Reason, CreatedAt, ExpiresAt FROM UserBan WHERE UserId = ? AND {} "
        "ORDER BY ExpiresAt IS NULL DESC, ExpiresAt DESC LIMIT 1;", kActiveBanCondition));
    stmt.Bind(1, userId);
    if (stmt.Step() != SQLITE_ROW)
        return std::nullopt;

    UserBan ban;
    ban.id = stmt.GetInt64FromColumnIndex(0);
    ban.reason = stmt.GetStringFromColumnIndex(1);
    ban.createdAt = stmt.GetInt64FromColumnIndex(2);
    if (!stmt.IsColumnIndexNull(3))
        ban.expiresAt = stmt.GetInt64FromColumnIndex(3);
    return ban;
}

std::string BanMessage(const UserBan &ban) {
    std::string length = "permanently";
    if (ban.expiresAt.has_value()) {
        const int64_t remaining = *ban.expiresAt - static_cast<int64_t>(std::time(nullptr));
        const int64_t hours = std::max<int64_t>(1, (remaining + 3599) / 3600);
        length = hours < 48 ? std::format("for {} more hour{}", hours, hours == 1 ? "" : "s")
                            : std::format("for {} more days", (hours + 23) / 24);
    }
    std::string message = "This account is banned " + length + ".";
    if (!ban.reason.empty())
        message += " Reason: " + ban.reason;
    return message;
}

static bool SessionExistsIn(EmuDb *db, const std::string &token) {
    if (db == nullptr || db->Fail())
        return false;
    Statement stmt = db->PrepareStatement(
        "SELECT 1 FROM LoginSession s JOIN User u ON u.Id = s.UserId WHERE s.Token = ?;"
    );
    stmt.Bind(1, token);
    return stmt.Step() == SQLITE_ROW;
}

EmuDb *FindSessionDatabase(EmuDbManager *mgr, Registry *reg, const std::string &token) {
    if (mgr == nullptr || token.empty())
        return nullptr;

    EmuDb *master = mgr->GetMasterDatabase();
    const bool allMounted = reg != nullptr &&
        reg->GetKeyValue<bool>("emu.auth.allow_accounts_from_all_mounted_databases").value_or(false);
    if (!allMounted)
        return master;
    
    if (SessionExistsIn(master, token))
        return master;
    for (EmuDb *db : mgr->GetMountedDatabases()) {
        if (db != master && SessionExistsIn(db, token))
            return db;
    }
    return master;
}

std::optional<SessionUser> ResolveSessionUser(EmuDbManager *mgr, Registry *reg, const std::string &token,
                                              int64_t ttlSeconds) {
    return ResolveSessionUser(FindSessionDatabase(mgr, reg, token), token, ttlSeconds);
}

int ReapExpiredSessions(EmuDb *master, int64_t ttlSeconds) {
    if (master == nullptr || master->Fail() || ttlSeconds <= 0)
        return 0;
    Statement stmt = master->PrepareStatement(
        "DELETE FROM LoginSession WHERE (unixepoch() - LastUsedTimestamp) >= ?;"
    );
    stmt.Bind(1, ttlSeconds);
    if (stmt.Step() != SQLITE_DONE)
        return 0;
    int reaped = sqlite3_changes(master->Get());
    if (reaped > 0)
        master->MarkDirty();
    return reaped;
}

std::string MintAuthTicket(EmuDb *master, int64_t userId, int64_t placeId) {
    if (master == nullptr || master->Fail())
        return "";

    std::string ticket = RandomHex(32);
    if (ticket.empty())
        return "";

    Statement stmt = master->PrepareStatement(
        "INSERT INTO AuthTicket (Ticket, UserId, PlaceId) VALUES (?, ?, ?);"
    );
    stmt.Bind(1, ticket);
    stmt.Bind(2, userId);
    stmt.Bind(3, placeId);
    if (stmt.Step() != SQLITE_DONE) {
        Out("AuthUtil", "Failed to mint auth ticket for user {}: {}", userId, master->GetLastErrorMsg());
        return "";
    }
    master->MarkDirty();
    return ticket;
}

std::optional<SessionUser> RedeemAuthTicket(EmuDb *master, const std::string &ticket, int64_t ttlSeconds) {
    if (master == nullptr || master->Fail() || ticket.empty())
        return std::nullopt;

    Statement stmt = master->PrepareStatement(
        "SELECT u.Id, u.Name, u.DisplayName, COALESCE(u.Rank, -1) FROM AuthTicket t "
        "JOIN User u ON u.Id = t.UserId "
        "WHERE t.Ticket = ? AND t.Redeemed = 0 AND (unixepoch() - t.CreatedTimestamp) < ?;"
    );
    stmt.Bind(1, ticket);
    stmt.Bind(2, ttlSeconds);
    if (stmt.Step() != SQLITE_ROW)
        return std::nullopt;

    SessionUser user;
    user.id = stmt.GetInt64FromColumnIndex(0);
    user.name = stmt.GetStringFromColumnIndex(1);
    user.displayName = stmt.GetStringFromColumnIndex(2);
    if (user.displayName.empty())
        user.displayName = user.name;
    user.rank = ResolveStoredRank(stmt.GetInt64FromColumnIndex(3));

    // single-use: only the caller that flips Redeemed 0->1 wins the ticket
    Statement redeem = master->PrepareStatement(
        "UPDATE AuthTicket SET Redeemed = 1 WHERE Ticket = ? AND Redeemed = 0;"
    );
    redeem.Bind(1, ticket);
    if (redeem.Step() != SQLITE_DONE || sqlite3_changes(master->Get()) == 0)
        return std::nullopt;
    master->MarkDirty();

    return user;
}

std::string CreateLoginSession(EmuDb *master, int64_t userId, const std::string &ip, const std::string &device) {
    if (master == nullptr || master->Fail())
        return "";

    std::string token = RandomHex(32);
    if (token.empty())
        return "";

    Statement stmt = master->PrepareStatement(
        "INSERT INTO LoginSession (Token, UserId, Ip, Device) VALUES (?, ?, ?, ?);"
    );
    stmt.Bind(1, token);
    stmt.Bind(2, userId);
    stmt.Bind(3, ip);
    stmt.Bind(4, device);
    if (stmt.Step() != SQLITE_DONE) {
        Out("AuthUtil", "Failed to create login session for user {}: {}", userId, master->GetLastErrorMsg());
        return "";
    }
    master->MarkDirty();
    return token;
}

int64_t EffectiveRank(Registry *reg, int64_t userId, int64_t rank) {
    int64_t effective = ClampUserRank(rank);
    if (reg == nullptr)
        return effective;

    const int64_t ownerId = reg->GetKeyValue<int64_t>("emu.ranks.owner_user_id").value_or(0);
    if (ownerId != 0 && userId == ownerId)
        return kUserRankMax;
    return effective;
}

std::optional<int64_t> PermissionFloor(Registry *reg, const std::string &permission) {
    if (reg == nullptr || permission.empty())
        return std::nullopt;

    const std::string key = "emu.permissions." + permission;
    // Registry.cpp seeds these with plain int literals, so accept either width rather than silently
    // failing to read a floor that is plainly there.
    if (std::optional<int64_t> wide = reg->GetKeyValue<int64_t>(key); wide.has_value())
        return wide;
    if (std::optional<int> narrow = reg->GetKeyValue<int>(key); narrow.has_value())
        return static_cast<int64_t>(*narrow);
    return std::nullopt;
}

bool HasPermission(Registry *reg, int64_t userId, int64_t rank, const std::string &permission) {
    const int64_t effective = EffectiveRank(reg, userId, rank);

    // Checked before the floor lookup on purpose: the top rank has to survive a permissions table
    // that is missing, malformed or set above every rank that exists.
    if (UserRankBypassesPermissions(effective))
        return true;

    const std::optional<int64_t> floor = PermissionFloor(reg, permission);
    if (!floor.has_value()) {
        Out("AuthUtil", "Denying \"{}\": no such key emu.permissions.{}", permission, permission);
        return false;
    }
    return effective >= *floor;
}

std::vector<LocalAccount> ListLocalAccounts(EmuDb *master) {
    std::vector<LocalAccount> out;
    if (master == nullptr || master->Fail())
        return out;
    Statement stmt = master->PrepareStatement(
        "SELECT Id, Name, DisplayName, COALESCE(JoinDate, 0) FROM User "
        "WHERE PasswordHash IS NOT NULL AND PasswordHash != '' ORDER BY Id ASC;"
    );
    while (stmt.Step() == SQLITE_ROW) {
        LocalAccount a;
        a.id = stmt.GetInt64FromColumnIndex(0);
        a.name = stmt.GetStringFromColumnIndex(1);
        a.displayName = stmt.GetStringFromColumnIndex(2);
        if (a.displayName.empty())
            a.displayName = a.name;
        a.joinDate = stmt.GetInt64FromColumnIndex(3);
        out.push_back(std::move(a));
    }
    return out;
}

bool LocalAccountExists(EmuDb *master, const std::string &name) {
    if (master == nullptr || master->Fail())
        return false;
    Statement stmt = master->PrepareStatement("SELECT 1 FROM User WHERE Name = ? COLLATE NOCASE;");
    stmt.Bind(1, name);
    return stmt.Step() == SQLITE_ROW;
}

std::optional<int64_t> CreateLocalAccount(EmuDb *master, const std::string &name,
                                          const std::string &password, const std::string &displayName) {
    if (master == nullptr || master->Fail() || name.empty() || password.empty())
        return std::nullopt;
    if (LocalAccountExists(master, name))
        return std::nullopt;

    std::vector<unsigned char> salt(kSaltLength);
    if (!RandomBytes(salt.data(), salt.size()))
        return std::nullopt;
    std::string saltHex = ToHex(salt.data(), salt.size());
    std::string hashHex = HashPassword(password, salt);
    if (hashHex.empty())
        return std::nullopt;

    Statement stmt = master->PrepareStatement(
        "INSERT INTO User (Name, DisplayName, PasswordHash, PasswordSalt, JoinDate) VALUES (?, ?, ?, ?, unixepoch());"
    );
    stmt.Bind(1, name);
    stmt.Bind(2, displayName.empty() ? name : displayName);
    stmt.Bind(3, hashHex);
    stmt.Bind(4, saltHex);
    if (stmt.Step() != SQLITE_DONE) {
        Out("AuthUtil", "Failed to create local account \"{}\": {}", name, master->GetLastErrorMsg());
        return std::nullopt;
    }
    int64_t id = sqlite3_last_insert_rowid(master->Get());
    master->MarkDirty();
    return id;
}

bool SetLocalAccountPassword(EmuDb *master, int64_t id, const std::string &password) {
    if (master == nullptr || master->Fail())
        return false;
    std::vector<unsigned char> salt(kSaltLength);
    if (!RandomBytes(salt.data(), salt.size()))
        return false;
    std::string hashHex = HashPassword(password, salt);
    if (hashHex.empty())
        return false;

    Statement stmt = master->PrepareStatement("UPDATE User SET PasswordHash = ?, PasswordSalt = ? WHERE Id = ?;");
    stmt.Bind(1, hashHex);
    stmt.Bind(2, ToHex(salt.data(), salt.size()));
    stmt.Bind(3, id);
    if (stmt.Step() != SQLITE_DONE || sqlite3_changes(master->Get()) == 0)
        return false;
    for (const char *sql : {"DELETE FROM LoginSession WHERE UserId = ?;", "DELETE FROM AuthTicket WHERE UserId = ?;"}) {
        Statement clear = master->PrepareStatement(sql);
        clear.Bind(1, id);
        clear.Step();
    }
    master->MarkDirty();
    return true;
}

bool DeleteLocalAccount(EmuDb *master, int64_t id) {
    if (master == nullptr || master->Fail())
        return false;
    for (const char *sql : {"DELETE FROM LoginSession WHERE UserId = ?;",
                            "DELETE FROM AuthTicket WHERE UserId = ?;",
                            "DELETE FROM UserBan WHERE UserId = ?;",
                            "DELETE FROM InviteKey WHERE CreatedBy = ? AND UsedBy IS NULL;",
                            "DELETE FROM User WHERE Id = ?;"}) {
        Statement stmt = master->PrepareStatement(sql);
        stmt.Bind(1, id);
        stmt.Step();
    }
    master->MarkDirty();
    return true;
}

std::string RegistrationMode(Registry *reg) {
    std::string mode = reg != nullptr ? reg->GetKeyValue<std::string>("emu.auth.registration").value_or("closed") : "closed";
    return mode == "open" || mode == "invite" ? mode : "closed";
}

std::string NormalizeInviteKey(const std::string &code) {
    std::string out;
    for (unsigned char c : code)
        if (std::isalnum(c))
            out += static_cast<char>(std::toupper(c));
    return out.size() > 64 ? out.substr(0, 64) : out;
}

std::string CheckInviteKey(EmuDb *master, const std::string &code) {
    std::string key = NormalizeInviteKey(code);
    if (key.empty())
        return "Enter your invite key.";
    if (master == nullptr || master->Fail())
        return "No usable master database is mounted.";
    Statement stmt = master->PrepareStatement(
        "SELECT k.CreatedBy, k.ExpiresAt, k.UsedBy, u.CanInvite, "
        "EXISTS (SELECT 1 FROM UserBan b WHERE b.UserId = k.CreatedBy AND b.LiftedAt IS NULL "
        "AND (b.ExpiresAt IS NULL OR b.ExpiresAt > unixepoch())) "
        "FROM InviteKey k LEFT JOIN User u ON u.Id = k.CreatedBy WHERE k.Code = ?;");
    if (stmt.Fail())
        return "Invite keys aren't set up in the master database.";
    stmt.Bind(1, key);
    if (stmt.Step() != SQLITE_ROW)
        return "That invite key doesn't exist.";
    if (!stmt.IsColumnIndexNull(2))
        return "That invite key has already been used.";
    if (!stmt.IsColumnIndexNull(1) && stmt.GetInt64FromColumnIndex(1) <= static_cast<int64_t>(std::time(nullptr)))
        return "That invite key has expired.";
    // A key made by staff from the shell or the host has no maker, and nothing can take it back.
    if (!stmt.IsColumnIndexNull(0)) {
        if (stmt.IsColumnIndexNull(3) || stmt.GetInt64FromColumnIndex(3) == 0 || stmt.GetInt64FromColumnIndex(4) != 0)
            return "The person who made that invite key can't invite people any more.";
    }
    return {};
}

bool UseInviteKey(EmuDb *master, const std::string &code, int64_t newUserId) {
    std::string key = NormalizeInviteKey(code);
    Statement use = master->PrepareStatement(
        "UPDATE InviteKey SET UsedBy = ?, UsedAt = unixepoch() WHERE Code = ? AND UsedBy IS NULL;");
    use.Bind(1, newUserId);
    use.Bind(2, key);
    if (use.Step() != SQLITE_DONE || sqlite3_changes(master->Get()) == 0)
        return false;
    Statement who = master->PrepareStatement(
        "UPDATE User SET InvitedBy = (SELECT CreatedBy FROM InviteKey WHERE Code = ?) WHERE Id = ?;");
    who.Bind(1, key);
    who.Bind(2, newUserId);
    who.Step();
    master->MarkDirty();
    return true;
}

// UserId = -1 - n, so the (negative) id alone reconstructs the whole guest and never hits a real account.
static SessionUser GuestFromNumber(int guestNumber) {
    SessionUser guest;
    guest.isGuest = true;
    guest.id = -1 - static_cast<int64_t>(guestNumber);
    guest.name = std::format("Guest {}", guestNumber);
    guest.displayName = std::format("Guest {}", guestNumber);
    return guest;
}

SessionUser LocalPlayer(Core *core) {
    ServerEmulator *emu = core != nullptr ? core->GetServerEmulator() : nullptr;
    const bool primaryIsEmulator = emu != nullptr && emu->IsPrimaryEmulator();
    const std::optional<SessionUser> account = primaryIsEmulator ? emu->GetPrimaryAccount() : std::nullopt;
    return LocalPlayer(core != nullptr ? core->GetRegistry() : nullptr, core != nullptr ? core->GetMasterKeychain() : nullptr,
        primaryIsEmulator, account ? &*account : nullptr);
}

SessionUser LocalPlayer(Registry *reg, MasterKeychain *keychain, bool primaryIsEmulator, const SessionUser *primaryAccount) {
    SessionUser player;
    player.id = reg != nullptr ? reg->GetKeyValue<int64_t>("user.id").value_or(1) : 1;
    player.name = reg != nullptr ? reg->GetKeyValue<std::string>("user.name").value_or("Player") : "Player";
    player.displayName = reg != nullptr ? reg->GetKeyValue<std::string>("user.display_name").value_or(player.name) : player.name;

    const std::string primary = reg != nullptr ? reg->GetKeyValue<std::string>("emu.primary_server").value_or("") : "";
    if (primary.empty())
        return player;
    std::optional<SessionUser> signedIn;
    if (primaryIsEmulator) {
        if (primaryAccount != nullptr)
            signedIn = *primaryAccount;
    } else if (Account *account = keychain != nullptr ? keychain->FindAccountByUrl(primary) : nullptr) {
        signedIn = MasterAccountUser(*account);
    }
    if (signedIn.has_value() && !signedIn->name.empty()) {
        player.name = signedIn->name;
        player.displayName = signedIn->displayName.empty() ? signedIn->name : signedIn->displayName;
    }
    return player;
}

SessionUser MasterAccountUser(const Account &account) {
    SessionUser user;
    user.id = account.Id;
    // The keychain holds the full name@domain identity; a Roblox username can't carry the domain.
    user.name = account.Name.substr(0, account.Name.rfind('@'));
    if (user.name.empty())
        user.name = account.Name;
    user.displayName = account.DisplayName.empty() ? user.name : account.DisplayName;
    user.isFederated = true;
    return user;
}

SessionUser MakeGuestUser() {
    unsigned char rnd[4] = {0};
    RandomBytes(rnd, sizeof(rnd));
    uint32_t n = (static_cast<uint32_t>(rnd[0]) << 24) | (static_cast<uint32_t>(rnd[1]) << 16) |
                 (static_cast<uint32_t>(rnd[2]) << 8)  | static_cast<uint32_t>(rnd[3]);
    return GuestFromNumber(static_cast<int>(n % 9999));
}

std::string EncodeGuestTicket(const SessionUser &guest) {
    return std::format("guest:{}", guest.id);
}

std::optional<SessionUser> DecodeGuestTicket(const std::string &ticket) {
    static constexpr std::string_view kPrefix = "guest:";
    if (ticket.size() <= kPrefix.size() || ticket.compare(0, kPrefix.size(), kPrefix) != 0)
        return std::nullopt;

    int64_t id = 0;
    const char *begin = ticket.data() + kPrefix.size();
    const char *end = ticket.data() + ticket.size();
    auto [ptr, ec] = std::from_chars(begin, end, id);
    if (ec != std::errc() || ptr != end || id >= 0)
        return std::nullopt;

    int guestNumber = static_cast<int>(-id - 1);
    if (guestNumber < 0)
        return std::nullopt;
    return GuestFromNumber(guestNumber);
}

// "fed:<id>:<b64url name>:<b64url displayName>". Self-contained so a federated user (no local
// User row) can be redeemed without a DB lookup, mirroring the guest ticket.
std::string EncodeFederatedTicket(const SessionUser &user) {
    return std::format("fed:{}:{}:{}", user.id, Base64UrlEncode(user.name), Base64UrlEncode(user.displayName));
}

std::optional<SessionUser> DecodeFederatedTicket(const std::string &ticket) {
    static constexpr std::string_view kPrefix = "fed:";
    if (ticket.compare(0, kPrefix.size(), kPrefix) != 0)
        return std::nullopt;

    std::string_view rest = std::string_view(ticket).substr(kPrefix.size());
    size_t idEnd = rest.find(':');
    if (idEnd == std::string_view::npos)
        return std::nullopt;
    size_t nameEnd = rest.find(':', idEnd + 1);
    if (nameEnd == std::string_view::npos)
        return std::nullopt;

    int64_t id = 0;
    auto [ptr, ec] = std::from_chars(rest.data(), rest.data() + idEnd, id);
    if (ec != std::errc() || ptr != rest.data() + idEnd || id <= 0)
        return std::nullopt;

    std::optional<std::string> name = Base64UrlDecode(rest.substr(idEnd + 1, nameEnd - idEnd - 1));
    std::optional<std::string> displayName = Base64UrlDecode(rest.substr(nameEnd + 1));
    if (!name || !displayName)
        return std::nullopt;

    SessionUser user;
    user.id = id;
    user.name = *name;
    user.displayName = displayName->empty() ? *name : *displayName;
    user.isFederated = true;
    return user;
}

// ---- Registration rules ----

const std::string &DefaultTosTemplate() {
    static const std::string kTos =
        "# Terms of Service\n\n"
        "Welcome to **{{site_name}}**. By creating an account or using this server, you agree to the following terms.\n\n"
        "## 1. Eligibility\n\n"
        "You must meet the minimum age requirement set by this server to create an account. If you are under the age of majority in your jurisdiction, you must have permission from a parent or legal guardian.\n\n"
        "## 2. Accounts and Security\n\n"
        "- You are responsible for keeping your login credentials secure and for all activity under your account.\n"
        "- Do not share your account or impersonate other players or server staff.\n"
        "- Server administrators reserve the right to reclaim, rename, or suspend accounts that violate these terms.\n\n"
        "## 3. Acceptable Conduct\n\n"
        "While using {{site_name}}, you agree not to:\n\n"
        "- Harass, threaten, or abuse other players.\n"
        "- Post or upload illegal, explicit, or malicious content.\n"
        "- Exploit bugs, cheat, disrupt games, or attempt unauthorized access to the server or other users' data.\n"
        "- Evade bans or moderation actions using alternate accounts.\n\n"
        "## 4. User Content\n\n"
        "You retain responsibility for any games, assets, forum posts, or messages you submit. By uploading content to {{site_name}}, you grant the server permission to host and display that content to other users as part of operating the service.\n\n"
        "## 5. Moderation and Termination\n\n"
        "Server staff may remove content, mute, suspend, or permanently ban accounts that violate these terms or the server's rules, with or without prior notice.\n\n"
        "## 6. Changes and Disclaimer\n\n"
        "This server is provided \"as is\" without warranties of any kind. The server operator may update these terms from time to time; continued use of your account requires accepting the updated terms.\n";
    return kTos;
}

const std::string &DefaultPrivacyTemplate() {
    static const std::string kPrivacy =
        "# Privacy Policy\n\n"
        "This Privacy Policy explains what information **{{site_name}}** collects when you register and use this server, and how that information is used.\n\n"
        "## 1. Information We Collect\n\n"
        "- **Account information**: Your username, display name, hashed password, join date, and (if provided) email address and date of birth.\n"
        "- **Activity and content**: Games, assets, avatar settings, forum posts, messages, and chat logs you create on the server.\n"
        "- **Technical data**: Login session tokens, IP addresses, and basic request logs used for security, rate limiting, and moderation.\n\n"
        "## 2. How We Use Information\n\n"
        "- To authenticate your account and keep you signed in.\n"
        "- To operate multiplayer games, profiles, forums, and chat features.\n"
        "- To send account-related emails (such as email confirmation or password resets) when configured.\n"
        "- To enforce server rules, investigate reports, and prevent abuse.\n\n"
        "## 3. Cookies and Sessions\n\n"
        "{{site_name}} uses essential cookies to maintain your login session and preferences. We do not use third-party advertising trackers.\n\n"
        "## 4. Moderation and Visibility\n\n"
        "Your username, profile, and public posts are visible to other users. Private messages and chat conversations are not end-to-end encrypted and may be reviewed by authorized moderators when handling reports or enforcing server rules.\n\n"
        "## 5. Data Retention and Deletion\n\n"
        "Your data is stored on this server for as long as your account remains active or as needed for moderation and security. Contact the server administrator if you have questions about your data or wish to request account deletion.\n\n"
        "## 6. Updates to This Policy\n\n"
        "The server operator may revise this Privacy Policy as the server changes. When updated, you may be asked to review and accept the new version.\n";
    return kPrivacy;
}

const std::string &DefaultRulesTemplate() {
    static const std::string kRules =
        "- Be respectful to other players and staff.\n"
        "- Do not spam, advertise, or post inappropriate content.\n"
        "- Do not cheat, exploit glitches, or disrupt games.\n"
        "- Follow instructions from server moderators.\n";
    return kRules;
}

const std::vector<std::string> &DefaultBlockedUsernames() {
    static const std::vector<std::string> kBlocked = {
        "admin", "administrator", "moderator", "mod", "staff",
        "system", "root", "support", "owner", "roblox", "noobwarrior", "guest"
    };
    return kBlocked;
}

static bool IsLeapYear(int year) {
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

static int DaysInMonth(int year, int month) {
    static constexpr int kDays[] = { 0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (month < 1 || month > 12) return 0;
    if (month == 2 && IsLeapYear(year)) return 29;
    return kDays[month];
}

static bool ParseIsoDate(const std::string &s, int &year, int &month, int &day) {
    if (s.size() != 10 || s[4] != '-' || s[7] != '-')
        return false;
    auto parsePart = [](std::string_view sv, int &out) -> bool {
        for (char c : sv)
            if (c < '0' || c > '9') return false;
        auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), out);
        return ec == std::errc() && ptr == sv.data() + sv.size();
    };
    if (!parsePart(std::string_view(s).substr(0, 4), year) ||
        !parsePart(std::string_view(s).substr(5, 2), month) ||
        !parsePart(std::string_view(s).substr(8, 2), day))
        return false;
    if (year < 1900 || year > 2100 || month < 1 || month > 12)
        return false;
    return day >= 1 && day <= DaysInMonth(year, month);
}

static std::string ToLowerAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv)
        out += static_cast<char>(std::tolower(c));
    return out;
}

RegistrationRules GetRegistrationRules(Registry *reg) {
    RegistrationRules rules;
    if (reg == nullptr) {
        rules.blockedUsernames = DefaultBlockedUsernames();
        return rules;
    }

    auto getInt = [&](const char *key, int def, int lo, int hi) -> int {
        int64_t v = reg->GetKeyValue<int64_t>(key).value_or(def);
        if (v < lo) v = lo;
        if (v > hi) v = hi;
        return static_cast<int>(v);
    };

    rules.minAge = getInt("emu.registration.min_age", 13, 0, 120);
    std::string ageVer = reg->GetKeyValue<std::string>("emu.registration.age_verification").value_or("checkbox");
    rules.ageVerification = (ageVer == "dob" || ageVer == "dob_store") ? ageVer : "checkbox";

    rules.usernameMinLength = getInt("emu.registration.username_min_length", 3, 1, 20);
    rules.usernameMaxLength = getInt("emu.registration.username_max_length", 20, 1, 20);
    if (rules.usernameMinLength > rules.usernameMaxLength)
        rules.usernameMinLength = rules.usernameMaxLength;

    std::string pat = reg->GetKeyValue<std::string>("emu.registration.username_pattern").value_or("alnum_underscore");
    rules.usernamePattern = (pat == "alnum_dash_underscore" || pat == "any") ? pat : "alnum_underscore";

    if (auto tbl = reg->GetKeyValue<sol::table>("emu.registration.blocked_usernames"); tbl.has_value()) {
        for (const auto &kv : *tbl) {
            if (kv.second.is<std::string>()) {
                std::string name = ToLowerAscii(kv.second.as<std::string>());
                if (!name.empty())
                    rules.blockedUsernames.push_back(std::move(name));
            }
        }
    } else {
        rules.blockedUsernames = DefaultBlockedUsernames();
    }

    rules.passwordMinLength = getInt("emu.registration.password_min_length", 8, 1, 128);
    rules.requireEmail = reg->GetKeyValue<bool>("emu.registration.require_email").value_or(false);
    rules.requireEmailVerification = reg->GetKeyValue<bool>("emu.registration.require_email_verification").value_or(false);

    rules.tosEnabled = reg->GetKeyValue<bool>("emu.registration.tos_enabled").value_or(false);
    rules.tosVersion = std::max<int64_t>(1, reg->GetKeyValue<int64_t>("emu.registration.tos_version").value_or(1));
    rules.privacyEnabled = reg->GetKeyValue<bool>("emu.registration.privacy_enabled").value_or(false);
    rules.privacyVersion = std::max<int64_t>(1, reg->GetKeyValue<int64_t>("emu.registration.privacy_version").value_or(1));
    rules.rulesEnabled = reg->GetKeyValue<bool>("emu.registration.rules_enabled").value_or(false);
    return rules;
}

std::string ValidateRegistration(const RegistrationRules &rules, const RegistrationInput &input,
                                 int todayYear, int todayMonth, int todayDay) {
    if (input.username.empty())
        return "Username cannot be empty.";
    if (static_cast<int>(input.username.size()) < rules.usernameMinLength)
        return std::format("Username must be at least {} character{} long.",
                           rules.usernameMinLength, rules.usernameMinLength == 1 ? "" : "s");
    if (static_cast<int>(input.username.size()) > rules.usernameMaxLength)
        return std::format("Username cannot be longer than {} characters.", rules.usernameMaxLength);

    for (unsigned char c : input.username) {
        bool ok = false;
        if (rules.usernamePattern == "alnum_underscore") {
            ok = std::isalnum(c) || c == '_';
        } else if (rules.usernamePattern == "alnum_dash_underscore") {
            ok = std::isalnum(c) || c == '-' || c == '_';
        } else {
            ok = (c >= 0x21 && c <= 0x7E);
        }
        if (!ok) {
            if (rules.usernamePattern == "alnum_underscore")
                return "Username can only contain letters, numbers, and underscores.";
            if (rules.usernamePattern == "alnum_dash_underscore")
                return "Username can only contain letters, numbers, hyphens, and underscores.";
            return "Username contains characters that aren't allowed.";
        }
    }

    const std::string lowerUser = ToLowerAscii(input.username);
    for (const std::string &blocked : rules.blockedUsernames) {
        if (lowerUser == ToLowerAscii(blocked))
            return "That username is not allowed.";
    }

    if (input.password.empty())
        return "Password cannot be empty.";
    if (static_cast<int>(input.password.size()) < rules.passwordMinLength)
        return std::format("Password must be at least {} character{} long.",
                           rules.passwordMinLength, rules.passwordMinLength == 1 ? "" : "s");
    if (input.password.size() > 128)
        return "Password cannot be longer than 128 characters.";

    if (rules.requireEmail) {
        if (input.email.empty())
            return "An email address is required to register.";
        if (!EmailSender::IsValidAddress(input.email))
            return "Enter a valid email address.";
    } else if (!input.email.empty() && !EmailSender::IsValidAddress(input.email)) {
        return "Enter a valid email address.";
    }

    if (rules.minAge > 0) {
        if (rules.ageVerification == "checkbox") {
            if (!input.ageConfirmed)
                return std::format("You must confirm you are at least {} years old.", rules.minAge);
        } else {
            int by = 0, bm = 0, bd = 0;
            if (!ParseIsoDate(input.birthDate, by, bm, bd))
                return "Enter a valid date of birth.";
            if (by > todayYear || (by == todayYear && (bm > todayMonth || (bm == todayMonth && bd > todayDay))))
                return "Enter a valid date of birth.";
            int age = todayYear - by;
            if (todayMonth < bm || (todayMonth == bm && todayDay < bd))
                age--;
            if (age < rules.minAge)
                return std::format("You must be at least {} years old to register.", rules.minAge);
        }
    }

    if (rules.tosEnabled && !input.tosAccepted)
        return "You must agree to the Terms of Service.";
    if (rules.privacyEnabled && !input.privacyAccepted)
        return "You must agree to the Privacy Policy.";
    if (rules.rulesEnabled && !input.rulesAccepted)
        return "You must agree to the server rules.";

    return "";
}

std::string ValidateRegistration(Registry *reg, const RegistrationInput &input) {
    std::time_t now = std::time(nullptr);
    std::tm utc {};
#ifdef _WIN32
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    return ValidateRegistration(GetRegistrationRules(reg), input,
                                utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday);
}

bool RecordRegistrationMetadata(EmuDb *master, int64_t userId, Registry *reg, const RegistrationInput &input) {
    if (master == nullptr || master->Fail() || userId <= 0)
        return false;
    const RegistrationRules rules = GetRegistrationRules(reg);

    std::string storedBirthDate;
    if (rules.minAge > 0 && rules.ageVerification == "dob_store") {
        int y = 0, m = 0, d = 0;
        if (ParseIsoDate(input.birthDate, y, m, d))
            storedBirthDate = input.birthDate;
    }

    const int64_t tosVer = (rules.tosEnabled && input.tosAccepted) ? rules.tosVersion : 0;
    const int64_t privVer = (rules.privacyEnabled && input.privacyAccepted) ? rules.privacyVersion : 0;
    const bool hasLegal = tosVer > 0 || privVer > 0;

    Statement stmt = master->PrepareStatement(
        "UPDATE User SET "
        "Email = CASE WHEN ? != '' THEN ? ELSE Email END, "
        "EmailVerified = CASE WHEN ? != '' THEN 0 ELSE EmailVerified END, "
        "BirthDate = CASE WHEN ? != '' THEN ? ELSE BirthDate END, "
        "TosAcceptedVersion = ?, "
        "PrivacyAcceptedVersion = ?, "
        "LegalAcceptedAt = CASE WHEN ? THEN unixepoch() ELSE LegalAcceptedAt END "
        "WHERE Id = ?;"
    );
    stmt.Bind(1, input.email);
    stmt.Bind(2, input.email);
    stmt.Bind(3, input.email);
    stmt.Bind(4, storedBirthDate);
    stmt.Bind(5, storedBirthDate);
    stmt.Bind(6, tosVer);
    stmt.Bind(7, privVer);
    stmt.Bind(8, hasLegal ? 1 : 0);
    stmt.Bind(9, userId);
    if (stmt.Step() != SQLITE_DONE)
        return false;
    master->MarkDirty();
    return true;
}

bool NeedsLegalReacceptance(EmuDb *master, Registry *reg, int64_t userId) {
    if (master == nullptr || master->Fail() || userId <= 0)
        return false;
    const RegistrationRules rules = GetRegistrationRules(reg);
    if (!rules.tosEnabled && !rules.privacyEnabled)
        return false;

    Statement stmt = master->PrepareStatement(
        "SELECT COALESCE(TosAcceptedVersion, 0), COALESCE(PrivacyAcceptedVersion, 0) FROM User WHERE Id = ?;"
    );
    stmt.Bind(1, userId);
    if (stmt.Step() != SQLITE_ROW)
        return false;

    const int64_t acceptedTos = stmt.GetInt64FromColumnIndex(0);
    const int64_t acceptedPrivacy = stmt.GetInt64FromColumnIndex(1);
    if (rules.tosEnabled && acceptedTos < rules.tosVersion)
        return true;
    if (rules.privacyEnabled && acceptedPrivacy < rules.privacyVersion)
        return true;
    return false;
}

bool AcceptCurrentLegal(EmuDb *master, Registry *reg, int64_t userId) {
    if (master == nullptr || master->Fail() || userId <= 0)
        return false;
    const RegistrationRules rules = GetRegistrationRules(reg);
    Statement stmt = master->PrepareStatement(
        "UPDATE User SET "
        "TosAcceptedVersion = CASE WHEN ? THEN ? ELSE TosAcceptedVersion END, "
        "PrivacyAcceptedVersion = CASE WHEN ? THEN ? ELSE PrivacyAcceptedVersion END, "
        "LegalAcceptedAt = unixepoch() "
        "WHERE Id = ?;"
    );
    stmt.Bind(1, rules.tosEnabled ? 1 : 0);
    stmt.Bind(2, rules.tosVersion);
    stmt.Bind(3, rules.privacyEnabled ? 1 : 0);
    stmt.Bind(4, rules.privacyVersion);
    stmt.Bind(5, userId);
    if (stmt.Step() != SQLITE_DONE)
        return false;
    master->MarkDirty();
    return true;
}

}
}
