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
// File: Bionic.h
// Started by: Hattozo
// Started on: 12/1/2026
// Description: Internal interfaces shared between the bionic shim modules.
#pragma once

#include "../Runtime.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

extern "C" SYSV void *bionic_malloc(size_t size);
extern "C" SYSV void bionic_free(void *ptr);

namespace NoobWarrior::Android {

std::string MapAndroidPath(const char *path);
bool IsHostAllocation(void *p);
bool SyntheticFileContents(const char *path, std::string *out);
void SetFilesystemRoot(const std::filesystem::path &root);

class ElfImage;
void SetLoadedImage(ElfImage *image);
ElfImage *LoadedImage();

struct ThreadRecord;
ThreadRecord *CurrentThreadRecord();
void InitThreadPointerSlots(uint32_t cookieSlot, uint32_t selfSlot);
void *StartElfThread(SYSV void *(*entry)(void *), void *arg, size_t stackSize);
void WaitElfThread(void *thread);

uint32_t FdActivitySeq();
void WaitFdActivity(uint32_t seen, unsigned long ms);
bool FdReadable(int fd);

void PrepareMainLooper();
bool WaitForAppThreadLooper(unsigned long timeoutMs);
void RunMainLooper();

}
