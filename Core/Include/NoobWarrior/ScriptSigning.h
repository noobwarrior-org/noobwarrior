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
// File: ScriptSigning.h
// Started by: Hattozo
// Started on: 12/19/2026
// Description: Signs the scripts 2016-era engines download (Edit.ashx and the like). The hook swaps the
//              engine's built-in RSA key for this install's own, kept in <userdata>/ssl.
#pragma once
#include <filesystem>
#include <string>

namespace NoobWarrior::ScriptSigning {
// The public key as the base64 CryptoAPI PUBLICKEYBLOB the engine embeds, or "" if no key could be made.
std::string PublicKeyBlob(const std::filesystem::path &sslDir);

// "--rbxsig%<signature>%" followed by body. body should start with "\r\n", which the signature covers.
std::string Sign(const std::filesystem::path &sslDir, const std::string &body);
}
