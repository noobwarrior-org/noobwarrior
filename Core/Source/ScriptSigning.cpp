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
// File: ScriptSigning.cpp
// Started by: Hattozo
// Started on: 12/19/2026
// Description: RSA-SHA1 signing for 2016-era engine scripts.
#include <NoobWarrior/ScriptSigning.h>

#include <openssl/bio.h>
#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/pem.h>

#include <fstream>
#include <iterator>
#include <mutex>
#include <vector>

using namespace NoobWarrior;

namespace {
constexpr const char *kKeyFileName = "script_signing_key.pem";

std::mutex gKeyMutex;
EVP_PKEY *gKey = nullptr;
std::filesystem::path gKeyDir;

std::string Base64(const unsigned char *data, size_t size) {
    std::string out(4 * ((size + 2) / 3), '\0');
    const int written = EVP_EncodeBlock(reinterpret_cast<unsigned char *>(out.data()), data, static_cast<int>(size));
    out.resize(written > 0 ? static_cast<size_t>(written) : 0);
    return out;
}

// The engine's key is 1024-bit, and the hook can only swap a key of the same length.
EVP_PKEY *LoadOrCreateKey(const std::filesystem::path &sslDir) {
    if (gKey != nullptr && gKeyDir == sslDir)
        return gKey;
    if (gKey != nullptr) {
        EVP_PKEY_free(gKey);
        gKey = nullptr;
    }

    const std::filesystem::path keyPath = sslDir / kKeyFileName;
    std::ifstream in(keyPath, std::ios::binary);
    if (in) {
        const std::string pem((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (BIO *bio = BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size()))) {
            gKey = PEM_read_bio_PrivateKey(bio, nullptr, nullptr, nullptr);
            BIO_free(bio);
        }
        if (gKey != nullptr && EVP_PKEY_get_bits(gKey) != 1024) {
            EVP_PKEY_free(gKey);
            gKey = nullptr;
        }
    }

    if (gKey == nullptr) {
        gKey = EVP_RSA_gen(1024);
        if (gKey == nullptr)
            return nullptr;
        BIO *bio = BIO_new(BIO_s_mem());
        if (bio != nullptr && PEM_write_bio_PrivateKey(bio, gKey, nullptr, nullptr, 0, nullptr, nullptr) == 1) {
            char *data = nullptr;
            const long length = BIO_get_mem_data(bio, &data);
            std::error_code ec;
            std::filesystem::create_directories(sslDir, ec);
            std::filesystem::path tmpPath = keyPath;
            tmpPath += ".tmp";
            bool wrote = false;
            {
                std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
                out.write(data, length);
                wrote = out.good();
            }
            if (wrote)
                std::filesystem::rename(tmpPath, keyPath, ec);
            if (!wrote || ec)
                std::filesystem::remove(tmpPath, ec);
        }
        BIO_free(bio);
    }
    gKeyDir = sslDir;
    return gKey;
}
}

std::string ScriptSigning::PublicKeyBlob(const std::filesystem::path &sslDir) {
    std::lock_guard lock(gKeyMutex);
    EVP_PKEY *key = LoadOrCreateKey(sslDir);
    if (key == nullptr)
        return "";

    BIGNUM *n = nullptr;
    BIGNUM *e = nullptr;
    std::string blob;
    if (EVP_PKEY_get_bn_param(key, OSSL_PKEY_PARAM_RSA_N, &n) == 1
            && EVP_PKEY_get_bn_param(key, OSSL_PKEY_PARAM_RSA_E, &e) == 1) {
        // BLOBHEADER (PUBLICKEYBLOB, version 2, CALG_RSA_KEYX), RSAPUBKEY ("RSA1", bits, exponent),
        // then the modulus little-endian.
        std::vector<unsigned char> bytes = { 0x06, 0x02, 0x00, 0x00, 0x00, 0xA4, 0x00, 0x00, 'R', 'S', 'A', '1' };
        const uint32_t bits = 1024;
        const uint32_t exponent = static_cast<uint32_t>(BN_get_word(e));
        for (int i = 0; i < 4; i++) bytes.push_back(static_cast<unsigned char>(bits >> (8 * i)));
        for (int i = 0; i < 4; i++) bytes.push_back(static_cast<unsigned char>(exponent >> (8 * i)));
        std::vector<unsigned char> modulus(bits / 8);
        if (BN_bn2lebinpad(n, modulus.data(), static_cast<int>(modulus.size())) == static_cast<int>(modulus.size())) {
            bytes.insert(bytes.end(), modulus.begin(), modulus.end());
            blob = Base64(bytes.data(), bytes.size());
        }
    }
    BN_free(n);
    BN_free(e);
    return blob;
}

std::string ScriptSigning::Sign(const std::filesystem::path &sslDir, const std::string &body) {
    std::lock_guard lock(gKeyMutex);
    EVP_PKEY *key = LoadOrCreateKey(sslDir);
    if (key == nullptr)
        return body;

    std::string signature;
    if (EVP_MD_CTX *ctx = EVP_MD_CTX_new()) {
        size_t length = 0;
        if (EVP_DigestSignInit(ctx, nullptr, EVP_sha1(), nullptr, key) == 1
                && EVP_DigestSignUpdate(ctx, body.data(), body.size()) == 1
                && EVP_DigestSignFinal(ctx, nullptr, &length) == 1) {
            std::vector<unsigned char> raw(length);
            if (EVP_DigestSignFinal(ctx, raw.data(), &length) == 1)
                signature = Base64(raw.data(), length);
        }
        EVP_MD_CTX_free(ctx);
    }
    if (signature.empty())
        return body;
    return "--rbxsig%" + signature + "%" + body;
}
