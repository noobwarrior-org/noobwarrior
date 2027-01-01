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
// File: Injector.cpp
// Started by: Hattozo
// Started on: 3/17/2025
// Description: Bootstrapper for launching Roblox w/ noobHook
#include <windows.h>

#include <string>
#include <vector>
#include <filesystem>
#include <cstdio>
#include <format>

// make sure this matches EngineLaunchResponse in NoobWarrior/Engine.h
enum class EngineLaunchResponse {
    Success,
    Failed,
    NotInstalled,
    NoValidExecutable,
    FailedToCreateProcess,
    InjectFailed,
    InjectDllMissing,
    InjectCannotAccessProcess,
    InjectWrongArchitecture,
    InjectCannotWriteToProcessMemory,
    InjectFailedToGetModuleHandle,
    InjectFailedToGetFunctionAddress,
    InjectCannotCreateThreadInProcess,
    InjectThreadTimedOut,
    InjectCouldNotGetReturnValueOfLoadLibrary,
    InjectFailedToLoadLibrary,
    InjectFailedToResumeProcess,
    WineMissing,
    FailedToLoadPlace
};

static std::string LastErrorStr(DWORD err = GetLastError()) {
    char buf[512] = {0};
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, err, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                   buf, (DWORD)sizeof(buf), nullptr);
    return std::string(buf);
}

static bool IsProcess64Bit(HANDLE hProcess) {
    BOOL isWow64 = FALSE;
    IsWow64Process(hProcess, &isWow64);
    SYSTEM_INFO si;
    GetNativeSystemInfo(&si);
    if (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64)
        return !isWow64;
    return false;
}

static int GetDllBitness(const wchar_t* dllPath) {
#if defined(_WIN32)
    HANDLE hFile = CreateFileW(dllPath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return -1;
    HANDLE hMap = CreateFileMapping(hFile, NULL, PAGE_READONLY, 0, 0, NULL);
    if (hMap == NULL) { CloseHandle(hFile); return -1; }
    LPVOID lpBase = MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, 0);
    if (lpBase == NULL) { CloseHandle(hMap); CloseHandle(hFile); return -1; }

    PIMAGE_DOS_HEADER pDosHeader = (PIMAGE_DOS_HEADER)lpBase;
    if (pDosHeader->e_magic != IMAGE_DOS_SIGNATURE) {
        UnmapViewOfFile(lpBase); CloseHandle(hMap); CloseHandle(hFile); return -1;
    }
    PIMAGE_NT_HEADERS pNtHeaders = (PIMAGE_NT_HEADERS)((BYTE*)lpBase + pDosHeader->e_lfanew);
    if (pNtHeaders->Signature != IMAGE_NT_SIGNATURE) {
        UnmapViewOfFile(lpBase); CloseHandle(hMap); CloseHandle(hFile); return -1;
    }
    int bitness = 0;
    switch (pNtHeaders->FileHeader.Machine) {
    case IMAGE_FILE_MACHINE_I386:  bitness = 32; break;
    case IMAGE_FILE_MACHINE_AMD64: bitness = 64; break;
    default:                       bitness = 0;  break;
    }
    UnmapViewOfFile(lpBase); CloseHandle(hMap); CloseHandle(hFile);
    return bitness;
#else
    return -1;
#endif
}

static std::filesystem::path GetExeDirectory() {
    wchar_t buffer[MAX_PATH];
    DWORD length = GetModuleFileNameW(NULL, buffer, MAX_PATH);
    if (length == 0) return "";
    return std::filesystem::path(buffer).parent_path();
}

static EngineLaunchResponse Inject(unsigned long pid, const wchar_t *dllPath) {
    EngineLaunchResponse res = EngineLaunchResponse::InjectFailed;

    if (!std::filesystem::exists(dllPath)) {
        printf("DLL does not exist: %ls\n", std::filesystem::path(dllPath).c_str());
        return EngineLaunchResponse::InjectDllMissing;
    }

    printf("Starting injection - PID: %lu, DLL: %ls\n", pid, std::filesystem::path(dllPath).c_str());
    HANDLE handle = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (handle == NULL) {
        DWORD err = GetLastError();
        printf("OpenProcess failed: %lu (%s)\n", err, LastErrorStr(err).c_str());
        return EngineLaunchResponse::InjectCannotAccessProcess;
    }

    BOOL is64Bit = IsProcess64Bit(handle);
    int dllBitness = GetDllBitness(dllPath);
    DWORD exitCode = 0;

    printf("Target 64 bit: %s, DLL bitness: %i\n", is64Bit ? "yes" : "no", dllBitness);
    if (is64Bit && dllBitness == 32) {
        printf("Error, architecture mismatch\n");
        CloseHandle(handle);
        return EngineLaunchResponse::InjectWrongArchitecture;
    }

    wchar_t absPath[MAX_PATH];
    GetFullPathNameW(dllPath, MAX_PATH, absPath, nullptr);

    void *mem = VirtualAllocEx(handle, NULL, MAX_PATH, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!mem) {
        printf("VirtualAllocEx failed: %lu\n", GetLastError());
        CloseHandle(handle);
        return EngineLaunchResponse::InjectCannotWriteToProcessMemory;
    }

    if (!WriteProcessMemory(handle, mem, absPath, MAX_PATH, NULL)) {
        printf("WriteProcessMemory failed: %lu\n", GetLastError());
        VirtualFreeEx(handle, mem, 0, MEM_RELEASE);
        CloseHandle(handle);
        return EngineLaunchResponse::InjectCannotWriteToProcessMemory;
    }

    HMODULE hKernel32 = GetModuleHandleW(L"kernel32.dll");
    if (!hKernel32) {
        printf("Failed to get kernel32 handle\n");
        VirtualFreeEx(handle, mem, 0, MEM_RELEASE);
        CloseHandle(handle);
        return EngineLaunchResponse::InjectFailedToGetModuleHandle;
    }

    FARPROC pLoadLibraryW = GetProcAddress(hKernel32, "LoadLibraryW");
    if (!pLoadLibraryW) {
        printf("Failed to get LoadLibraryW address\n");
        VirtualFreeEx(handle, mem, 0, MEM_RELEASE);
        CloseHandle(handle);
        return EngineLaunchResponse::InjectFailedToGetFunctionAddress;
    }

    HANDLE thread;
    thread = CreateRemoteThread(handle, nullptr, 0, (LPTHREAD_START_ROUTINE)pLoadLibraryW, mem, 0, nullptr);
    if (thread == nullptr) {
        res = EngineLaunchResponse::InjectCannotCreateThreadInProcess;
        goto cleanup;
    }
    if (WaitForSingleObject(thread, 120000) != WAIT_OBJECT_0) {
        res = EngineLaunchResponse::InjectThreadTimedOut;
        goto cleanup;
    }

    GetExitCodeThread(thread, &exitCode);
    printf("LoadLibraryW returned 0x%llX\n", (unsigned long long)exitCode);
    {
        bool looksValid = (exitCode != 0);
        if (looksValid) {
            ULONG_PTR addr = (ULONG_PTR)exitCode;
            if ((addr & 0xFFFF0000) == 0xC0000000 || (addr & 0xFFFF0000) == 0x80000000)
                looksValid = false;
        }
        if (!looksValid) {
            printf("LoadLibraryW returned error code 0x%llX\n", (unsigned long long)exitCode);
            res = EngineLaunchResponse::InjectFailedToLoadLibrary;
            goto cleanup;
        }
    }
    res = EngineLaunchResponse::Success;
cleanup:
    if (mem) VirtualFreeEx(handle, mem, 0, MEM_RELEASE);
    if (thread) CloseHandle(thread);
    CloseHandle(handle);
    return res;
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int showCmd) {
    std::filesystem::path exeDir = GetExeDirectory();

    std::filesystem::path logPath = exeDir / "noobhook_injector.log";
    {
        wchar_t configuredLog[4096] = {};
        constexpr DWORD kConfiguredLogCap = static_cast<DWORD>(sizeof(configuredLog) / sizeof(configuredLog[0]));
        DWORD configuredLogLength = GetEnvironmentVariableW(
            L"NOOBHOOK_INJECTOR_LOG_PATH", configuredLog, kConfiguredLogCap);
        if (configuredLogLength > 0 && configuredLogLength < kConfiguredLogCap)
            logPath = configuredLog;
    }

    std::filesystem::path dllx86Dir = exeDir / "noobhook_x86.dll";
    std::wstring dllx86DirStr = dllx86Dir.wstring();

    std::filesystem::path dllx64Dir = exeDir / "noobhook_x86-64.dll";
    std::wstring dllx64DirStr = dllx64Dir.wstring();

    // Keep consecutive Player and Studio launches in one trace. Studio may be
    // launched immediately after Player and previously erased the only record
    // of an early Player exit by reopening this file with "w".
    FILE* file = _wfreopen(logPath.wstring().c_str(), L"a", stdout);
    if (file != nullptr) {
        setvbuf(file, nullptr, _IONBF, 0);
        printf("\n=== noobHook Injector pid=%lu ===\n", GetCurrentProcessId());
    }

    int argc;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);

    if (argc == 1) {
        MessageBoxA(nullptr,
            R"(Note: This program is not meant to be used on its own.
Args:
--file: path to RobloxPlayerBeta.exe / RCCService.exe / RobloxStudioBeta.exe
--ip: server IP (default: 127.0.0.1)
--port: server port (default: 53640)
--placeid: place ID (default: 1818)
--emuhttp: emulator HTTP port
--emuhttps: emulator HTTPS port
--emucert: path to emulator CA cert
--side: "server", "client", or "studio"
--scheme: "new" (2023 --play) or "old" (legacy)
--authticket: launch auth ticket (defaults to "1")
--headless: start a game server hidden, see NOOBHOOK_HEADLESS in Hook.cpp
--flagsfile: JSON of fast flags for this process alone, see NOOBHOOK_FLAGS_FILE in Hook.cpp)",
            "noobHook Injector", MB_ICONINFORMATION | MB_OK);
        return 0;
    }

    std::wstring filePathStr, ipStr, portStr, placeIdStr;
    std::wstring emuHttpStr, emuHttpsStr, sideStr, schemeStr, emuCertStr, authTicketStr;
    std::wstring flagsFileStr;
    bool headless = false;
    for (int i = 0; i < argc; i++) {
        if (wcscmp(argv[i], L"--headless") == 0) headless = true;
        if (i + 1 >= argc) break;
        if (wcscmp(argv[i], L"--file") == 0)      filePathStr = argv[i + 1];
        if (wcscmp(argv[i], L"--ip") == 0)        ipStr = argv[i + 1];
        if (wcscmp(argv[i], L"--port") == 0)      portStr = argv[i + 1];
        if (wcscmp(argv[i], L"--placeid") == 0)   placeIdStr = argv[i + 1];
        if (wcscmp(argv[i], L"--emuhttp") == 0)   emuHttpStr = argv[i + 1];
        if (wcscmp(argv[i], L"--emuhttps") == 0)  emuHttpsStr = argv[i + 1];
        if (wcscmp(argv[i], L"--side") == 0)      sideStr = argv[i + 1];
        if (wcscmp(argv[i], L"--scheme") == 0)    schemeStr = argv[i + 1];
        if (wcscmp(argv[i], L"--emucert") == 0)   emuCertStr = argv[i + 1];
        if (wcscmp(argv[i], L"--authticket") == 0) authTicketStr = argv[i + 1];
        if (wcscmp(argv[i], L"--flagsfile") == 0) flagsFileStr = argv[i + 1];
    }

    std::filesystem::path filePath(filePathStr);
    if (filePathStr.empty()) { printf("No --file argument\n"); return 1; }

    std::filesystem::path fileName = filePath.filename();
    std::filesystem::path fileDir = filePath.parent_path();
    std::wstring fileDirStr = fileDir.wstring();

    std::wstring wargs = L"\"" + filePathStr + L"\"";
    if (fileName.compare("RCCService.exe") == 0) {
        std::wstring rccPlaceId = placeIdStr.empty() ? L"1818" : placeIdStr;
        wargs += std::format(L" -console -verbose -placeid:{} -port 53641 -localtest \"gameserver.json\" -settingsfile \"DevSettingsFile.json\"", rccPlaceId);
    } else if (fileName.compare("RobloxPlayerBeta.exe") == 0) {
        std::wstring ticket = authTicketStr.empty() ? L"1" : authTicketStr;
        if (schemeStr == L"new") {
            std::wstring placeId = placeIdStr.empty() ? L"1818" : placeIdStr;
            std::wstring ip = ipStr.empty() ? L"127.0.0.1" : ipStr;
            std::wstring port = portStr.empty() ? L"53640" : portStr;
            std::wstring placeLauncher = std::format(L"http://www.roblox.com/Game/PlaceLauncher.ashx?request=RequestGame&ip={}&port={}&placeId={}", ip, port, placeId);
            std::wstring deeplink = std::format(
                L"roblox://experiences/start?placeId={}", placeId);
            // The 2023 client requires the older protocol-launcher spelling.
            wargs += std::format(L" --play -b \"12345678\" -t \"{}\" --launchtime 1716000000000 --rloc en_us --gloc en_us --deeplink \"{}\" -j \"{}\"",
                                 ticket, deeplink, placeLauncher);
            printf("Player launch mode: --play, PlaceLauncher: %ls\n", placeLauncher.c_str());
        } else {
            wargs += std::format(L" -a \"http://www.roblox.com/Login/Negotiate.ashx\" -j \"http://www.roblox.com/Game/PlaceLauncher.ashx?ip={}&port={}&placeId={}\" -t \"{}\"", ipStr, portStr, placeIdStr, ticket);
        }
    } else if (fileName.compare("RobloxStudioBeta.exe") == 0 && sideStr == L"server") {
        std::wstring port = portStr.empty() ? L"53640" : portStr;
        std::wstring placeId = placeIdStr.empty() ? L"1818" : placeIdStr;
        wargs += std::format(L" -task StartServer -port {} -placeId {} -universeId 1 -creatorId 1 -creatorType 0 -placeVersion 1 -numTestServerPlayersUponStartup 0 -instanceId StudioServer -gameId Test -Console", port, placeId);
    }
    std::vector<wchar_t> wargs_vec(wargs.begin(), wargs.end()); wargs_vec.push_back(L'\0');
    std::vector<wchar_t> filedir_vec(fileDirStr.begin(), fileDirStr.end()); filedir_vec.push_back(L'\0');

    if (!emuHttpStr.empty())  SetEnvironmentVariableW(L"NOOBHOOK_HTTP_PORT", emuHttpStr.c_str());
    if (!emuHttpsStr.empty()) SetEnvironmentVariableW(L"NOOBHOOK_HTTPS_PORT", emuHttpsStr.c_str());
    if (!sideStr.empty())     SetEnvironmentVariableW(L"NOOBHOOK_SIDE", sideStr.c_str());
    if (!portStr.empty())     SetEnvironmentVariableW(L"NOOBHOOK_PORT", portStr.c_str());
    if (!placeIdStr.empty())  SetEnvironmentVariableW(L"NOOBHOOK_PLACEID", placeIdStr.c_str());
    if (!emuCertStr.empty())  SetEnvironmentVariableW(L"NOOBHOOK_EMU_CERT", emuCertStr.c_str());
    SetEnvironmentVariableW(L"NOOBHOOK_HEADLESS", headless ? L"1" : nullptr);
    SetEnvironmentVariableW(L"NOOBHOOK_FLAGS_FILE", flagsFileStr.empty() ? nullptr : flagsFileStr.c_str());

    PROCESS_INFORMATION pi {};
    STARTUPINFOW si = {}; si.cb = sizeof(si);

    auto createTargetProcess = [&](DWORD creationFlags) -> BOOL {
        return CreateProcessW(filePathStr.c_str(), wargs_vec.data(), nullptr, nullptr, FALSE,
                              creationFlags, nullptr, filedir_vec.data(), &si, &pi);
    };

        DWORD creationFlags = CREATE_SUSPENDED;
    // RCCService is a console program; this keeps its console but never shows it.
    if (headless && fileName.compare("RCCService.exe") == 0)
        creationFlags |= CREATE_NO_WINDOW;
    if (!createTargetProcess(creationFlags)) {
        printf("CreateProcessW failed: %lu (%s)\n", GetLastError(), LastErrorStr().c_str());
        return 7;
    }
    // The hook sets this once its network hooks are on. Resuming before that lets the engine's first
    // requests reach the real Roblox, and a rejected login there makes Studio delete its saved one.
    const std::wstring readyName = std::format(L"Local\\NoobHookReady-{}", GetProcessId(pi.hProcess));
    HANDLE hookReady = CreateEventW(nullptr, TRUE, FALSE, readyName.c_str());
    EngineLaunchResponse inject = Inject(GetProcessId(pi.hProcess), IsProcess64Bit(pi.hProcess) ? dllx64DirStr.c_str() : dllx86DirStr.c_str());
    if (inject != EngineLaunchResponse::Success) {
        printf("Failed to inject to target process: error %d\n", inject);
        TerminateProcess(pi.hProcess, 0xEEEEEEEE);
        WaitForSingleObject(pi.hProcess, 5000);
        CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
        if (hookReady != nullptr)
            CloseHandle(hookReady);
        return static_cast<int>(inject);
    }
    if (hookReady != nullptr) {
        if (WaitForSingleObject(hookReady, 10000) != WAIT_OBJECT_0)
            printf("Hook didn't report its hooks ready within 10 seconds; resuming anyway\n");
        CloseHandle(hookReady);
    }
    if (ResumeThread(pi.hThread) == -1) {
        printf("Can't resume thread of target process\n");
        TerminateProcess(pi.hProcess, 0xFFFFFFFF);
        WaitForSingleObject(pi.hProcess, 5000);
        CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
        return static_cast<int>(EngineLaunchResponse::InjectFailedToResumeProcess);
    }

    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    if (file != nullptr)
        fclose(file);
    return 0;
}
