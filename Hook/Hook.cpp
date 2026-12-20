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
// File: Hook.cpp
// Started by: Hattozo
// Started on: 3/16/2025
// Description: Contains main entrypoint for noobWarrior Roblox hook
#include "Hook.h"
#include "Ping.h"
#include "Patch/Patches.h"
#include "ScriptExecutor/ScriptExecutor.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
#include <winhttp.h>

#define SECURITY_WIN32
#include <sspi.h>

#include <MinHook.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <strsafe.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#pragma comment(lib, "ole32.lib")

#include <atomic>
#include <string>
#include <format>

using namespace NoobHook;

FILE* NoobHook::gFile = nullptr;
uint16_t NoobHook::gEmuHttpsPort = 53640;
uint16_t NoobHook::gEmuHttpPort = 8080;

void NoobHook::Out(const char* category, const char* format, ...) {
    if (gFile) {
        fprintf(gFile, "[NoobHook::%s] ", category);
        va_list args;
        va_start(args, format);
        vfprintf(gFile, format, args);
        fprintf(gFile, "\n");
        fflush(gFile);
        va_end(args);
    }
}

enum RobloxVersion {
    VER_UNKNOWN,
    VER_0_449_0_411458,
    VER_0_463_0_417004
};

DWORD StrLength(PCHAR str) {
    DWORD length = 0;
    while (str[length] != '\0') {
        length++;
    }
    return length;
}

static char gVersionStringBuf[128] = {0};

char *GetProductVersion() {
    char exePathBuf[1024];
    GetModuleFileNameEx(GetCurrentProcess(), NULL, exePathBuf, sizeof(exePathBuf));

    DWORD handle = 0;
    DWORD fileVersionSize = GetFileVersionInfoSizeA(exePathBuf, &handle);
    if (fileVersionSize == 0)
        return nullptr;

    char *versionInfo = new char[fileVersionSize];
    LPBYTE buffer = nullptr;
    UINT bufferLength = 0;
    bool found = false;

    if (!GetFileVersionInfoA(exePathBuf, handle, fileVersionSize, versionInfo))
        goto cleanup;

    if (VerQueryValueA(versionInfo, "\\StringFileInfo\\040904E4\\ProductVersion", (LPVOID*)&buffer, &bufferLength) ||
        VerQueryValueA(versionInfo, "\\StringFileInfo\\040904B0\\ProductVersion", (LPVOID*)&buffer, &bufferLength) ||
        VerQueryValueA(versionInfo, "\\StringFileInfo\\000004B0\\ProductVersion", (LPVOID*)&buffer, &bufferLength)) {
        strncpy_s(gVersionStringBuf, sizeof(gVersionStringBuf), reinterpret_cast<char*>(buffer), _TRUNCATE);
        found = true;
    }

cleanup:
    delete[] versionInfo;
    return found ? gVersionStringBuf : nullptr;
}

RobloxVersion GetRobloxVersion() {
    char *ver = GetProductVersion();
    if (strncmp(ver, "0, 449, 0, 411458", strlen(ver)) == 0) {
        return VER_0_449_0_411458;
    } else if (strncmp(ver, "0, 463, 0, 417004", strlen(ver)) == 0) {
        return VER_0_463_0_417004;
    }
    return VER_UNKNOWN;
}

struct ProcWindow {
    unsigned long pid;
    HWND hwnd;
};

static BOOL CALLBACK EnumWindowsCallback(HWND handle, LPARAM lParam) {
    ProcWindow &data = *(ProcWindow*)lParam;
    unsigned long process_id = 0;
    GetWindowThreadProcessId(handle, &process_id);
    data.hwnd = handle;
    return TRUE;
}

static HWND GetWindow() {
    struct ProcWindow {
        unsigned long pid;
        HWND hwnd;
    } data;
    data.pid = GetCurrentProcessId();
    data.hwnd = NULL;
    EnumWindows(&EnumWindowsCallback, (LPARAM)&data);
    return data.hwnd;
}

// thank you Raymond Chen: https://devblogs.microsoft.com/oldnewthing/20060223-14/?p=32173
// And this guy: https://stackoverflow.com/a/16684288.
static void SuspendAllThreadsExceptMines(DWORD targetProcessId, DWORD targetThreadId) {
    HANDLE h = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (h != INVALID_HANDLE_VALUE)
    {
        THREADENTRY32 te;
        te.dwSize = sizeof(te);
        if (Thread32First(h, &te))
        {
            do
            {
                if (te.dwSize >= FIELD_OFFSET(THREADENTRY32, th32OwnerProcessID) + sizeof(te.th32OwnerProcessID)) 
                {
                    // Suspend all threads EXCEPT the one we want to keep running
                    if (te.th32ThreadID != targetThreadId && te.th32OwnerProcessID == targetProcessId)
                    {
                        HANDLE thread = ::OpenThread(THREAD_ALL_ACCESS, FALSE, te.th32ThreadID);
                        if (thread != NULL)
                        {
                            SuspendThread(thread);
                            CloseHandle(thread);
                        }
                    }
                }
                te.dwSize = sizeof(te);
            } while (Thread32Next(h, &te));
        }
        CloseHandle(h);    
    }
}

static void ResumeAllThreadsExceptMines(DWORD targetProcessId, DWORD targetThreadId) {
    HANDLE h = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (h != INVALID_HANDLE_VALUE)
    {
        THREADENTRY32 te;
        te.dwSize = sizeof(te);
        if (Thread32First(h, &te))
        {
            do
            {
                if (te.dwSize >= FIELD_OFFSET(THREADENTRY32, th32OwnerProcessID) + sizeof(te.th32OwnerProcessID)) 
                {
                    if (te.th32ThreadID != targetThreadId && te.th32OwnerProcessID == targetProcessId)
                    {
                        HANDLE thread = ::OpenThread(THREAD_ALL_ACCESS, FALSE, te.th32ThreadID);
                        if (thread != NULL)
                        {
                            ResumeThread(thread);
                            CloseHandle(thread);
                        }
                    }
                }
                te.dwSize = sizeof(te);
            } while (Thread32Next(h, &te));
        }
        CloseHandle(h);
    }
}

static bool RedirectConnectAddr(const char* api, SOCKET s, const sockaddr* name, sockaddr_in* out,
                                bool querySocketType = true) {

    if (name == nullptr || name->sa_family != AF_INET)
        return false;

    if (querySocketType) {
        int sockType = 0;
        int optLen = sizeof(sockType);
        getsockopt(s, SOL_SOCKET, SO_TYPE, reinterpret_cast<char*>(&sockType), &optLen);
        if (sockType != SOCK_STREAM)
            return false;
    }

    const sockaddr_in* in = reinterpret_cast<const sockaddr_in*>(name);
    int port = ntohs(in->sin_port);

    char origIp[INET_ADDRSTRLEN] = {0};
    inet_ntop(AF_INET, (void*)&in->sin_addr, origIp, sizeof(origIp));

    if (port != 80 && port != 443) {
        Out(api, "passthrough %s:%d (not HTTP/HTTPS)", origIp, port);
        return false;
    }

    *out = *in;
    out->sin_addr.S_un.S_addr = inet_addr("127.0.0.1");
    out->sin_port = htons(port == 80 ? gEmuHttpPort : gEmuHttpsPort);
    Out(api, "redirect %s:%d -> 127.0.0.1:%d", origIp, port, ntohs(out->sin_port));
    return true;
}

static int (WSAAPI* pOrigConnect)(SOCKET, const sockaddr*, int);
static int (WSAAPI* pOrigWSAConnect)(SOCKET, const sockaddr*, int,
                                     LPWSABUF, LPWSABUF, LPQOS, LPQOS);

static int WSAAPI MyConnect(SOCKET s, const sockaddr* name, int namelen) {
    sockaddr_in redirected;
    if (RedirectConnectAddr("connect", s, name, &redirected)) {
        const int result = pOrigConnect(s, (sockaddr*)&redirected, sizeof(redirected));
        if (result != 0) {
            const int error = WSAGetLastError();
            if (error != WSAEWOULDBLOCK)
                Out("connect", "redirected connect to 127.0.0.1:%d FAILED with WSA error %d",
                    ntohs(redirected.sin_port), error);
        }
        return result;
    }
    return pOrigConnect(s, name, namelen);
}

static int WSAAPI MyWSAConnect(SOCKET s, const sockaddr* name, int namelen,
                               LPWSABUF callerData, LPWSABUF calleeData, LPQOS sqos, LPQOS gqos) {
    sockaddr_in redirected;
    if (RedirectConnectAddr("WSAConnect", s, name, &redirected)) {
        return pOrigWSAConnect(s, (sockaddr*)&redirected, sizeof(redirected), callerData, calleeData, sqos, gqos);
    }
    return pOrigWSAConnect(s, name, namelen, callerData, calleeData, sqos, gqos);
}

// WinInet connects with ConnectEx, which is not exported, so the pointer is fetched from a socket.
static LPFN_CONNECTEX pOrigConnectEx;

static BOOL PASCAL MyConnectEx(SOCKET s, const sockaddr* name, int namelen, PVOID sendBuffer,
                               DWORD sendLength, LPDWORD bytesSent, LPOVERLAPPED overlapped) {
    sockaddr_in redirected;
    if (RedirectConnectAddr("ConnectEx", s, name, &redirected))
        return pOrigConnectEx(s, (sockaddr*)&redirected, sizeof(redirected), sendBuffer, sendLength, bytesSent, overlapped);
    return pOrigConnectEx(s, name, namelen, sendBuffer, sendLength, bytesSent, overlapped);
}

static void HookConnectEx() {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
        return;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        WSACleanup();
        return;
    }
    GUID guid = WSAID_CONNECTEX;
    LPFN_CONNECTEX connectEx = nullptr;
    DWORD bytes = 0;
    WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER, &guid, sizeof(guid), &connectEx, sizeof(connectEx),
             &bytes, nullptr, nullptr);
    closesocket(s);
    WSACleanup();
    if (connectEx == nullptr) {
        Out("MinHook", "ConnectEx pointer unavailable");
        return;
    }
    const MH_STATUS st = MH_CreateHook(reinterpret_cast<LPVOID>(connectEx), reinterpret_cast<LPVOID>(&MyConnectEx),
                                       reinterpret_cast<LPVOID*>(&pOrigConnectEx));
    Out("MinHook", "CreateHook(ConnectEx) = %d (%s)", (int)st, st == MH_OK ? "ok" : "FAILED");
}

static bool IsEmulatedHost(const char* host) {
    if (host == nullptr || *host == 0)
        return false;
    static const char* kDomains[] = {"roblox.com", "rbxcdn.com", "robloxlabs.com", "rbxinfra.com",
                                    "noobwarrior.org"}; // scripts reach the emulator here; HttpService refuses roblox.com
    const size_t hostLength = strlen(host);
    for (const char* domain : kDomains) {
        const size_t domainLength = strlen(domain);
        if (hostLength < domainLength)
            continue;
        if (_stricmp(host + (hostLength - domainLength), domain) != 0)
            continue;
        if (hostLength == domainLength || host[hostLength - domainLength - 1] == '.')
            return true;
    }
    return false;
}

// Scripts reach the emulator at noobwarrior.org. RCCService 0.463's HttpService looked the name up
// and then never connected when it resolved to 127.0.0.1, like every Roblox host here, so it gets
// an address of its own. The connect hooks send ports 80 and 443 to the emulator whatever the
// address, and 203.0.113.0/24 (TEST-NET-3) is never routed, so nothing leaves if one slips past.
static bool IsNoobWarriorHost(const char* host) {
    static const char kDomain[] = "noobwarrior.org";
    const size_t hostLength = strlen(host);
    const size_t domainLength = sizeof(kDomain) - 1;
    return hostLength >= domainLength && _stricmp(host + (hostLength - domainLength), kDomain) == 0
        && (hostLength == domainLength || host[hostLength - domainLength - 1] == '.');
}

static int (WSAAPI* pOrigGetAddrInfo)(PCSTR, PCSTR, const ADDRINFOA*, PADDRINFOA*);
static INT (WSAAPI* pOrigGetAddrInfoW)(PCWSTR, PCWSTR, const ADDRINFOW*, PADDRINFOW*);

static int WSAAPI MyGetAddrInfo(PCSTR node, PCSTR service, const ADDRINFOA* hints,
                                PADDRINFOA* result) {
    if (IsEmulatedHost(node)) {
        ADDRINFOA local {};
        if (hints != nullptr)
            local = *hints;
        local.ai_family = AF_INET;  // the emulator listens on IPv4 loopback only
        const char* address = IsNoobWarriorHost(node) ? "203.0.113.80" : "127.0.0.1";
        Out("getaddrinfo", "%s -> %s (resolved locally)", node, address);
        return pOrigGetAddrInfo(address, service, &local, result);
    }
    return pOrigGetAddrInfo(node, service, hints, result);
}

static INT WSAAPI MyGetAddrInfoW(PCWSTR node, PCWSTR service, const ADDRINFOW* hints,
                                 PADDRINFOW* result) {
    char narrow[256] = {0};
    if (node != nullptr)
        WideCharToMultiByte(CP_UTF8, 0, node, -1, narrow, sizeof(narrow) - 1, nullptr, nullptr);
    if (IsEmulatedHost(narrow)) {
        ADDRINFOW local {};
        if (hints != nullptr)
            local = *hints;
        local.ai_family = AF_INET;
        const bool own = IsNoobWarriorHost(narrow);
        Out("GetAddrInfoW", "%s -> %s (resolved locally)", narrow, own ? "203.0.113.80" : "127.0.0.1");
        return pOrigGetAddrInfoW(own ? L"203.0.113.80" : L"127.0.0.1", service, &local, result);
    }
    return pOrigGetAddrInfoW(node, service, hints, result);
}

static INT (WSAAPI* pOrigGetAddrInfoExW)(PCWSTR, PCWSTR, DWORD, LPGUID, const ADDRINFOEXW*, PADDRINFOEXW*,
                                         timeval*, LPOVERLAPPED, LPLOOKUPSERVICE_COMPLETION_ROUTINE, LPHANDLE);

static INT WSAAPI MyGetAddrInfoExW(PCWSTR name, PCWSTR service, DWORD nameSpace, LPGUID nspId,
                                   const ADDRINFOEXW* hints, PADDRINFOEXW* result, timeval* timeout,
                                   LPOVERLAPPED overlapped, LPLOOKUPSERVICE_COMPLETION_ROUTINE completion,
                                   LPHANDLE handle) {
    char narrow[256] = {0};
    if (name != nullptr)
        WideCharToMultiByte(CP_UTF8, 0, name, -1, narrow, sizeof(narrow) - 1, nullptr, nullptr);
    if (IsEmulatedHost(narrow)) {
        const bool own = IsNoobWarriorHost(narrow);
        Out("GetAddrInfoExW", "%s -> %s (resolved locally)", narrow, own ? "203.0.113.80" : "127.0.0.1");
        if (overlapped != nullptr || completion != nullptr) {
            const ADDRINFOEXW* passHints = (hints != nullptr && (hints->ai_family == AF_UNSPEC || hints->ai_family == AF_INET))
                ? hints : nullptr;
            return pOrigGetAddrInfoExW(own ? L"203.0.113.80" : L"127.0.0.1", service, nameSpace, nspId, passHints,
                                       result, timeout, overlapped, completion, handle);
        }
        ADDRINFOEXW local {};
        if (hints != nullptr)
            local = *hints;
        local.ai_family = AF_INET;
        return pOrigGetAddrInfoExW(own ? L"203.0.113.80" : L"127.0.0.1", service, nameSpace, nspId, &local,
                                   result, timeout, overlapped, completion, handle);
    }
    return pOrigGetAddrInfoExW(name, service, nameSpace, nspId, hints, result, timeout, overlapped, completion, handle);
}

static HINTERNET (WINAPI* pOrigInternetConnectW)(HINTERNET, LPCWSTR, INTERNET_PORT, LPCWSTR, LPCWSTR, DWORD, DWORD, DWORD_PTR);
static HINTERNET WINAPI MyInternetConnectW(HINTERNET hInternet, LPCWSTR lpszServerName, INTERNET_PORT nServerPort, LPCWSTR lpszUserName, LPCWSTR lpszPassword, DWORD dwService, DWORD dwFlags, DWORD_PTR dwContext) {
    Out("InternetConnectW", "InternetConnectW to %ws:%d\n", lpszServerName, nServerPort);

    if (nServerPort == 80 || nServerPort == 443) {
        return pOrigInternetConnectW(hInternet, L"127.0.0.1",
            nServerPort == 80 ? gEmuHttpPort : gEmuHttpsPort,
            lpszUserName, lpszPassword, dwService, dwFlags, dwContext);
    }
    return pOrigInternetConnectW(hInternet, lpszServerName, nServerPort, lpszUserName, lpszPassword, dwService, dwFlags, dwContext);
}

static HINTERNET (WINAPI* pOrigWinHttpConnect)(HINTERNET, LPCWSTR, INTERNET_PORT, DWORD);
static HINTERNET WINAPI MyWinHttpConnect(HINTERNET hSession, LPCWSTR pswzServerName, INTERNET_PORT nServerPort, DWORD dwReserved) {
    Out("WinHttpConnect", "WinHttpConnect to %ws:%d", pswzServerName, nServerPort);

    if (nServerPort == 80 || nServerPort == 443) {
        return pOrigWinHttpConnect(hSession, L"127.0.0.1",
            nServerPort == 80 ? gEmuHttpPort : gEmuHttpsPort, dwReserved);
    }
    return pOrigWinHttpConnect(hSession, pswzServerName, nServerPort, dwReserved);
}

static BOOL (WINAPI* pOrigWinHttpSendRequest)(HINTERNET, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, DWORD_PTR);
static BOOL WINAPI MyWinHttpSendRequest(HINTERNET hRequest, LPCWSTR lpszHeaders, DWORD dwHeadersLength, LPVOID lpOptional, DWORD dwOptionalLength, DWORD dwTotalLength, DWORD_PTR dwContext) {
    DWORD secFlags = SECURITY_FLAG_IGNORE_UNKNOWN_CA
                   | SECURITY_FLAG_IGNORE_CERT_CN_INVALID
                   | SECURITY_FLAG_IGNORE_CERT_DATE_INVALID
                   | SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
    WinHttpSetOption(hRequest, WINHTTP_OPTION_SECURITY_FLAGS, &secFlags, sizeof(secFlags));
    return pOrigWinHttpSendRequest(hRequest, lpszHeaders, dwHeadersLength, lpOptional, dwOptionalLength, dwTotalLength, dwContext);
}

static BOOL (WINAPI* pOrigCertVerifyChainPolicy)(LPCSTR, PCCERT_CHAIN_CONTEXT, PCERT_CHAIN_POLICY_PARA, PCERT_CHAIN_POLICY_STATUS);
static BOOL WINAPI MyCertVerifyCertificateChainPolicy(LPCSTR pszPolicyOID, PCCERT_CHAIN_CONTEXT pChainContext,
                                                      PCERT_CHAIN_POLICY_PARA pPolicyPara,
                                                      PCERT_CHAIN_POLICY_STATUS pPolicyStatus) {
    BOOL r = pOrigCertVerifyChainPolicy(pszPolicyOID, pChainContext, pPolicyPara, pPolicyStatus);
    DWORD wasError = pPolicyStatus ? pPolicyStatus->dwError : 0;
    if (pPolicyStatus) pPolicyStatus->dwError = 0; // ERROR_SUCCESS == trusted
    Out("CertVerify", "CertVerifyCertificateChainPolicy oid=%Iu ret=%d dwError=0x%lx -> forced success",
        (size_t)(ULONG_PTR)pszPolicyOID, r, (unsigned long)wasError);
    return TRUE;
}

static BOOL (WINAPI* pOrigCertGetCertificateChain)(HCERTCHAINENGINE, PCCERT_CONTEXT, LPFILETIME, HCERTSTORE,
                                                   PCERT_CHAIN_PARA, DWORD, LPVOID, PCCERT_CHAIN_CONTEXT*);
static BOOL WINAPI MyCertGetCertificateChain(HCERTCHAINENGINE hChainEngine, PCCERT_CONTEXT pCertContext, LPFILETIME pTime,
                                             HCERTSTORE hAdditionalStore, PCERT_CHAIN_PARA pChainPara, DWORD dwFlags,
                                             LPVOID pvReserved, PCCERT_CHAIN_CONTEXT* ppChainContext) {
    static int n = 0;
    BOOL r = pOrigCertGetCertificateChain(hChainEngine, pCertContext, pTime, hAdditionalStore,
                                          pChainPara, dwFlags, pvReserved, ppChainContext);
    if (n < 20) { n++; Out("CertVerify", "CertGetCertificateChain ret=%d (schannel cert path active)", r); }
    return r;
}

static wchar_t gMergedCaBundle[MAX_PATH] = {0};
static std::atomic<bool> gMergedCaReady { false };
static CRITICAL_SECTION gCaLock;
// Identify the thread doing the merge so its own ntdll file operations do not recurse. A global bool
// would also let unrelated threads bypass the redirect, so track the owning thread instead.
static std::atomic<DWORD> gCaResolverThreadId { 0 };

static HANDLE (WINAPI* pOrigCreateFileW)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
static HANDLE (WINAPI* pOrigCreateFileA)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);

static bool PathEndsWith(const wchar_t* path, const wchar_t* suffix) {
    if (!path) return false;
    size_t pl = wcslen(path), sl = wcslen(suffix);
    return pl >= sl && _wcsicmp(path + (pl - sl), suffix) == 0;
}

// Read a whole file via the original CreateFileW so we never re-enter our own hook.
static bool ReadWholeFileOrig(LPCWSTR path, std::string& out) {
    if (!pOrigCreateFileW)
        return false;
    HANDLE h = pOrigCreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    out.clear();
    char buf[8192];
    DWORD read = 0;
    while (ReadFile(h, buf, sizeof(buf), &read, nullptr) && read > 0)
        out.append(buf, read);
    CloseHandle(h);
    return true;
}

// Build the merged bundle once. originalCacert is whatever path the engine asked for.
static bool BuildMergedCaBundle(LPCWSTR originalCacert) {
    wchar_t emuCert[MAX_PATH] = {0};
    if (GetEnvironmentVariableW(L"NOOBHOOK_EMU_CERT", emuCert, MAX_PATH) == 0) {
        Out("CaBundle", "NOOBHOOK_EMU_CERT not set -- leaving cacert.pem untouched");
        return false;
    }

    std::string original, emu;
    ReadWholeFileOrig(originalCacert, original); // may be empty; we still want the emu CA
    if (!ReadWholeFileOrig(emuCert, emu) || emu.empty()) {
        Out("CaBundle", "Failed to read emulator cert at %ws", emuCert);
        return false;
    }

    std::string merged = original;
    if (!merged.empty() && merged.back() != '\n') merged += '\n';
    merged += emu;
    if (merged.back() != '\n') merged += '\n';

    wchar_t tempDir[MAX_PATH] = {0};
    GetTempPathW(MAX_PATH, tempDir);
    swprintf(gMergedCaBundle, MAX_PATH, L"%snoobhook_ca_%lu.pem", tempDir, GetCurrentProcessId());

    HANDLE h = pOrigCreateFileW(gMergedCaBundle, GENERIC_WRITE, 0, nullptr,
                                CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        Out("CaBundle", "Failed to create merged bundle at %ws", gMergedCaBundle);
        gMergedCaBundle[0] = L'\0';
        return false;
    }
    DWORD written = 0;
    bool writeOk = WriteFile(h, merged.data(), static_cast<DWORD>(merged.size()), &written, nullptr)
        && written == merged.size();
    CloseHandle(h);
    if (!writeOk) {
        DeleteFileW(gMergedCaBundle);
        Out("CaBundle", "Failed to write complete merged bundle at %ws", gMergedCaBundle);
        gMergedCaBundle[0] = L'\0';
        return false;
    }
    Out("CaBundle", "Merged emulator CA into %ws (%zu bytes)", gMergedCaBundle, merged.size());
    return true;
}

// Returns the merged-bundle path to open instead, or nullptr to pass through.
static const wchar_t* ResolveCaRedirect(LPCWSTR requested) {
    if (!PathEndsWith(requested, L"cacert.pem"))
        return nullptr;
    if (gMergedCaBundle[0] && _wcsicmp(requested, gMergedCaBundle) == 0)
        return nullptr; // already our merged file

    EnterCriticalSection(&gCaLock);
    bool ready = gMergedCaReady.load();
    if (!ready) {
        gCaResolverThreadId.store(GetCurrentThreadId(), std::memory_order_release);
        ready = BuildMergedCaBundle(requested);
        gCaResolverThreadId.store(0, std::memory_order_release);
        gMergedCaReady.store(ready);
    }
    LeaveCriticalSection(&gCaLock);
    return ready ? gMergedCaBundle : nullptr;
}

// NOOBHOOK_HEADLESS (set by the injector's --headless) marks a game server noobWarrior shows its
// own status window for, so the engine's window must never appear.
static bool gHeadless = false;
static HMODULE gSelfModule = nullptr;

static const wchar_t* PathFileName(const wchar_t* path) {
    const wchar_t* name = path;
    for (const wchar_t* p = path; *p; p++)
        if (*p == L'\\' || *p == L'/')
            name = p + 1;
    return name;
}

// Studio opens a second place by starting another copy of itself, which would otherwise run unhooked.
static bool IsStudioChild(LPCWSTR application, LPCWSTR commandLine) {
    std::wstring target;
    if (application != nullptr && *application) {
        target = application;
    } else if (commandLine != nullptr) {
        const wchar_t* p = commandLine;
        while (*p == L' ') p++;
        const wchar_t end = *p == L'"' ? L'"' : L' ';
        if (*p == L'"') p++;
        while (*p && *p != end) target += *p++;
    }
    return !target.empty() && _wcsicmp(PathFileName(target.c_str()), L"RobloxStudioBeta.exe") == 0;
}

static bool InjectSelf(HANDLE process, DWORD pid) {
    wchar_t dllPath[MAX_PATH] = {};
    if (gSelfModule == nullptr || GetModuleFileNameW(gSelfModule, dllPath, MAX_PATH) == 0)
        return false;
    wchar_t readyName[64];
    swprintf(readyName, 64, L"Local\\NoobHookReady-%lu", pid);
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, readyName);

    bool ok = false;
    const SIZE_T bytes = (wcslen(dllPath) + 1) * sizeof(wchar_t);
    if (void* remote = VirtualAllocEx(process, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)) {
        if (WriteProcessMemory(process, remote, dllPath, bytes, nullptr)) {
            auto loadLibrary = reinterpret_cast<LPTHREAD_START_ROUTINE>(
                GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"));
            if (HANDLE thread = CreateRemoteThread(process, nullptr, 0, loadLibrary, remote, 0, nullptr)) {
                ok = WaitForSingleObject(thread, 15000) == WAIT_OBJECT_0;
                CloseHandle(thread);
            }
        }
        VirtualFreeEx(process, remote, 0, MEM_RELEASE);
    }
    if (ready != nullptr) {
        if (ok && WaitForSingleObject(ready, 10000) != WAIT_OBJECT_0)
            Out("CreateProcessW", "child %lu didn't report its hooks ready; resuming anyway", pid);
        CloseHandle(ready);
    }
    return ok;
}

static BOOL (WINAPI* pOrigCreateProcessW)(LPCWSTR, LPWSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL,
                                          DWORD, LPVOID, LPCWSTR, LPSTARTUPINFOW, LPPROCESS_INFORMATION);
static BOOL WINAPI MyCreateProcessW(LPCWSTR application, LPWSTR commandLine, LPSECURITY_ATTRIBUTES processAttributes,
                                    LPSECURITY_ATTRIBUTES threadAttributes, BOOL inheritHandles, DWORD flags,
                                    LPVOID environment, LPCWSTR directory, LPSTARTUPINFOW startup,
                                    LPPROCESS_INFORMATION info) {
    if (info == nullptr || !IsStudioChild(application, commandLine))
        return pOrigCreateProcessW(application, commandLine, processAttributes, threadAttributes, inheritHandles,
                                   flags, environment, directory, startup, info);
    if (!pOrigCreateProcessW(application, commandLine, processAttributes, threadAttributes, inheritHandles,
                             flags | CREATE_SUSPENDED, environment, directory, startup, info))
        return FALSE;
    const bool injected = InjectSelf(info->hProcess, info->dwProcessId);
    Out("CreateProcessW", "Studio child %lu: %s", info->dwProcessId, injected ? "hooked" : "injection FAILED");
    if (!(flags & CREATE_SUSPENDED))
        ResumeThread(info->hThread);
    return TRUE;
}

// NOOBHOOK_FLAGS_FILE (the injector's --flagsfile) is a JSON object of fast flags meant for this
// process alone, such as a hosting Studio's RbxTransport port or the no-graphics flag of a headless
// one. They are merged into this process's copy of ClientSettings/ClientAppSettings.json, so the
// file on disk, which every other Studio reads too, stays untouched.
static wchar_t gFlagsFile[MAX_PATH] = {0};
static wchar_t gMergedFlagsFile[MAX_PATH] = {0};
static std::atomic<bool> gMergedFlagsTried { false };

static bool IsStudioProcess() {
    wchar_t exePath[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, exePath, MAX_PATH);
    return PathEndsWith(exePath, L"\\RobloxStudioBeta.exe");
}

// The members of a JSON object, without its braces; empty if it has none.
static std::string ObjectMembers(const std::string& json) {
    size_t open = json.find('{');
    size_t close = json.rfind('}');
    if (open == std::string::npos || close == std::string::npos || close <= open)
        return {};
    size_t first = json.find_first_not_of(" \t\r\n", open + 1);
    size_t last = json.find_last_not_of(" \t\r\n", close - 1);
    if (first == std::string::npos || first >= close)
        return {};
    return json.substr(first, last - first + 1);
}

static bool BuildMergedFlagsFile(LPCWSTR original) {
    std::string ours;
    if (!ReadWholeFileOrig(gFlagsFile, ours) || ObjectMembers(ours).empty()) {
        Out("Flags", "No fast flags in %ws", gFlagsFile);
        return false;
    }
    std::string text;
    ReadWholeFileOrig(original, text);

    // Ours go last, so they win if Studio keeps the last of a duplicated key.
    std::string merged;
    size_t close = text.rfind('}');
    if (text.find('{') == std::string::npos || close == std::string::npos) {
        merged = "{" + ObjectMembers(ours) + "}\n";
    } else {
        merged = text.substr(0, close) + (ObjectMembers(text).empty() ? "" : ",") +
            ObjectMembers(ours) + text.substr(close);
    }

    wchar_t tempDir[MAX_PATH] = {0};
    GetTempPathW(MAX_PATH, tempDir);
    swprintf(gMergedFlagsFile, MAX_PATH, L"%snoobhook_flags_%lu.json", tempDir, GetCurrentProcessId());
    HANDLE h = pOrigCreateFileW(gMergedFlagsFile, GENERIC_WRITE, 0, nullptr,
                                CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        gMergedFlagsFile[0] = L'\0';
        return false;
    }
    DWORD written = 0;
    bool ok = WriteFile(h, merged.data(), static_cast<DWORD>(merged.size()), &written, nullptr)
        && written == merged.size();
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(gMergedFlagsFile);
        gMergedFlagsFile[0] = L'\0';
        return false;
    }
    Out("Flags", "Fast flags for this process are in %ws", gMergedFlagsFile);
    return true;
}

static const wchar_t* ResolveFlagsRedirect(LPCWSTR requested) {
    if (!gFlagsFile[0] || !PathEndsWith(requested, L"\\ClientSettings\\ClientAppSettings.json"))
        return nullptr;
    EnterCriticalSection(&gCaLock);
    if (!gMergedFlagsTried.exchange(true) && IsStudioProcess()) {
        gCaResolverThreadId.store(GetCurrentThreadId(), std::memory_order_release);
        if (!BuildMergedFlagsFile(requested))
            Out("Flags", "Could not merge this process's fast flags; Studio starts with the served ones only");
        gCaResolverThreadId.store(0, std::memory_order_release);
    }
    LeaveCriticalSection(&gCaLock);
    return gMergedFlagsFile[0] ? gMergedFlagsFile : nullptr;
}

static HANDLE WINAPI MyCreateFileW(LPCWSTR lpFileName, DWORD access, DWORD share,
                                   LPSECURITY_ATTRIBUTES sec, DWORD disp, DWORD flags, HANDLE tmpl) {
    if (const wchar_t* redir = ResolveCaRedirect(lpFileName)) {
        Out("CreateFileW", "redirect %ws -> %ws", lpFileName, redir);
        return pOrigCreateFileW(redir, access, share, sec, disp, flags, tmpl);
    }
    return pOrigCreateFileW(lpFileName, access, share, sec, disp, flags, tmpl);
}

static HANDLE WINAPI MyCreateFileA(LPCSTR lpFileName, DWORD access, DWORD share,
                                   LPSECURITY_ATTRIBUTES sec, DWORD disp, DWORD flags, HANDLE tmpl) {
    if (lpFileName) {
        wchar_t wide[MAX_PATH] = {0};
        if (MultiByteToWideChar(CP_ACP, 0, lpFileName, -1, wide, MAX_PATH) > 0) {
            if (const wchar_t* redir = ResolveCaRedirect(wide)) {
                Out("CreateFileA", "redirect %s -> %ws", lpFileName, redir);
                return pOrigCreateFileW(redir, access, share, sec, disp, flags, tmpl);
            }
        }
    }
    return pOrigCreateFileA(lpFileName, access, share, sec, disp, flags, tmpl);
}

// Studio 0.729 opens ssl/cacert.pem below kernel32 (its statically-linked OpenSSL/curl calls straight
// into ntdll), so MyCreateFileW/A never see it and the CA merge never happens -- the self-signed
// emulator cert is then rejected and the splash hangs. Hook the syscall stubs that every file open
// funnels through and apply the same redirect there. This is API-independent, so it also covers older
// builds without changing their behaviour (their kernel32 opens still get redirected, just one layer
// deeper), and it keeps the engine's own ssl/cacert.pem untouched on disk.
typedef NTSTATUS (NTAPI* NtCreateFile_t)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PVOID /*PIO_STATUS_BLOCK*/,
                                         PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
typedef NTSTATUS (NTAPI* NtOpenFile_t)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PVOID /*PIO_STATUS_BLOCK*/,
                                       ULONG, ULONG);
static NtCreateFile_t pOrigNtCreateFile = nullptr;
static NtOpenFile_t   pOrigNtOpenFile   = nullptr;

// If this open targets a cacert.pem, resolve the merged bundle and fill an OBJECT_ATTRIBUTES pointing
// at it (NT path form "\??\<win32 path>"); returns false to pass the open through untouched. The
// caller owns ntBuf/usOut/oaOut, which must outlive the following NtCreateFile/NtOpenFile call.
static bool CaRedirectNt(POBJECT_ATTRIBUTES in, wchar_t* ntBuf, size_t ntBufCch,
                         UNICODE_STRING* usOut, OBJECT_ATTRIBUTES* oaOut) {
    if (gCaResolverThreadId.load(std::memory_order_acquire) == GetCurrentThreadId())
        return false;                               // a read/write issued by the merge itself
    if (!in || !in->ObjectName || !in->ObjectName->Buffer) return false;
    const UNICODE_STRING* nm = in->ObjectName;
    size_t chars = nm->Length / sizeof(wchar_t);
    static const wchar_t kFlagsName[] = L"ClientAppSettings.json";
    const size_t flagsChars = _countof(kFlagsName) - 1;
    const bool flagsOpen = gFlagsFile[0] && chars >= flagsChars &&
        _wcsnicmp(nm->Buffer + (chars - flagsChars), kFlagsName, flagsChars) == 0;
    if (!flagsOpen && (chars < 10 || _wcsnicmp(nm->Buffer + (chars - 10), L"cacert.pem", 10) != 0))
        return false;                               // fast reject: neither file

    // Null-terminated copy for the merge read; drop the NT "\??\" device prefix so it's a plain
    // Win32 path CreateFileW can open.
    wchar_t full[MAX_PATH];
    size_t cc = chars < MAX_PATH ? chars : MAX_PATH - 1;
    wmemcpy(full, nm->Buffer, cc);
    full[cc] = L'\0';
    const wchar_t* win32 = full;
    if (wcsncmp(win32, L"\\??\\", 4) == 0) win32 += 4;

    const wchar_t* merged = flagsOpen ? ResolveFlagsRedirect(win32) : ResolveCaRedirect(win32);
    if (!merged) return false;

    swprintf(ntBuf, ntBufCch, L"\\??\\%s", merged);
    usOut->Buffer = ntBuf;
    usOut->Length = (USHORT)(wcslen(ntBuf) * sizeof(wchar_t));
    usOut->MaximumLength = (USHORT)(usOut->Length + sizeof(wchar_t));
    *oaOut = *in;                                   // keep Attributes/SecurityDescriptor/RootDirectory flags
    oaOut->ObjectName = usOut;
    oaOut->RootDirectory = nullptr;                 // ntBuf is an absolute \??\ path
    Out("NtFile", "redirect %ws -> %ws", full, ntBuf);
    return true;
}

static NTSTATUS NTAPI MyNtCreateFile(PHANDLE FileHandle, ACCESS_MASK Access, POBJECT_ATTRIBUTES ObjectAttributes,
                                     PVOID /*PIO_STATUS_BLOCK*/ IoStatusBlock, PLARGE_INTEGER AllocationSize,
                                     ULONG FileAttributes, ULONG ShareAccess, ULONG CreateDisposition,
                                     ULONG CreateOptions, PVOID EaBuffer, ULONG EaLength) {
    wchar_t ntBuf[MAX_PATH + 8];
    UNICODE_STRING us;
    OBJECT_ATTRIBUTES oa;
    if (CaRedirectNt(ObjectAttributes, ntBuf, _countof(ntBuf), &us, &oa))
        return pOrigNtCreateFile(FileHandle, Access, &oa, IoStatusBlock, AllocationSize, FileAttributes,
                                 ShareAccess, CreateDisposition, CreateOptions, EaBuffer, EaLength);
    return pOrigNtCreateFile(FileHandle, Access, ObjectAttributes, IoStatusBlock, AllocationSize, FileAttributes,
                             ShareAccess, CreateDisposition, CreateOptions, EaBuffer, EaLength);
}

static NTSTATUS NTAPI MyNtOpenFile(PHANDLE FileHandle, ACCESS_MASK Access, POBJECT_ATTRIBUTES ObjectAttributes,
                                   PVOID /*PIO_STATUS_BLOCK*/ IoStatusBlock, ULONG ShareAccess, ULONG OpenOptions) {
    wchar_t ntBuf[MAX_PATH + 8];
    UNICODE_STRING us;
    OBJECT_ATTRIBUTES oa;
    if (CaRedirectNt(ObjectAttributes, ntBuf, _countof(ntBuf), &us, &oa))
        return pOrigNtOpenFile(FileHandle, Access, &oa, IoStatusBlock, ShareAccess, OpenOptions);
    return pOrigNtOpenFile(FileHandle, Access, ObjectAttributes, IoStatusBlock, ShareAccess, OpenOptions);
}

// A headless server's top-level windows are never shown. Dialog boxes (#32770, which MessageBox
// uses) still are, so a fatal error cannot leave a hidden process waiting on a click.
static bool IsDialogClass(LPCWSTR cls) {
    if (cls == nullptr)
        return false;
    if (IS_INTRESOURCE(cls))
        return reinterpret_cast<ULONG_PTR>(cls) == 0x8002;
    return _wcsicmp(cls, L"#32770") == 0;
}

static bool ShouldHideWindow(HWND hwnd) {
    if (!gHeadless || hwnd == nullptr)
        return false;
    if (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CHILD)
        return false;
    wchar_t cls[16] = {0};
    GetClassNameW(hwnd, cls, _countof(cls));
    return !IsDialogClass(cls);
}

static BOOL (WINAPI* pOrigShowWindow)(HWND, int);
static BOOL WINAPI MyShowWindow(HWND hwnd, int cmd) {
    return pOrigShowWindow(hwnd, cmd != SW_HIDE && ShouldHideWindow(hwnd) ? SW_HIDE : cmd);
}

static BOOL (WINAPI* pOrigShowWindowAsync)(HWND, int);
static BOOL WINAPI MyShowWindowAsync(HWND hwnd, int cmd) {
    return pOrigShowWindowAsync(hwnd, cmd != SW_HIDE && ShouldHideWindow(hwnd) ? SW_HIDE : cmd);
}

static BOOL (WINAPI* pOrigSetWindowPos)(HWND, HWND, int, int, int, int, UINT);
static BOOL WINAPI MySetWindowPos(HWND hwnd, HWND after, int x, int y, int cx, int cy, UINT flags) {
    if ((flags & SWP_SHOWWINDOW) && ShouldHideWindow(hwnd))
        flags &= ~SWP_SHOWWINDOW;
    return pOrigSetWindowPos(hwnd, after, x, y, cx, cy, flags);
}

static HWND (WINAPI* pOrigCreateWindowExW)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int,
                                           HWND, HMENU, HINSTANCE, LPVOID);
static HWND WINAPI MyCreateWindowExW(DWORD exStyle, LPCWSTR cls, LPCWSTR name, DWORD style,
                                     int x, int y, int w, int h, HWND parent, HMENU menu,
                                     HINSTANCE instance, LPVOID param) {
    if (gHeadless && !(style & WS_CHILD) && !IsDialogClass(cls))
        style &= ~WS_VISIBLE;
    return pOrigCreateWindowExW(exStyle, cls, name, style, x, y, w, h, parent, menu, instance, param);
}

static HWND (WINAPI* pOrigCreateWindowExA)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int,
                                           HWND, HMENU, HINSTANCE, LPVOID);
static HWND WINAPI MyCreateWindowExA(DWORD exStyle, LPCSTR cls, LPCSTR name, DWORD style,
                                     int x, int y, int w, int h, HWND parent, HMENU menu,
                                     HINSTANCE instance, LPVOID param) {
    bool dialog = IS_INTRESOURCE(cls) ? reinterpret_cast<ULONG_PTR>(cls) == 0x8002
                                      : cls != nullptr && _stricmp(cls, "#32770") == 0;
    if (gHeadless && !(style & WS_CHILD) && !dialog)
        style &= ~WS_VISIBLE;
    return pOrigCreateWindowExA(exStyle, cls, name, style, x, y, w, h, parent, menu, instance, param);
}

// A headless Studio still plays its sounds, with no window to mute it from. Every render buffer is
// released as silence instead of muting the audio session, which Windows would remember for every
// later Studio launched from the same path.
static HRESULT (STDMETHODCALLTYPE* pOrigReleaseBuffer)(IAudioRenderClient*, UINT32, DWORD);
static HRESULT STDMETHODCALLTYPE MyReleaseBuffer(IAudioRenderClient* self, UINT32 frames, DWORD flags) {
    return pOrigReleaseBuffer(self, frames, flags | AUDCLNT_BUFFERFLAGS_SILENT);
}

// Every IAudioRenderClient shares audioses.dll's vtable, so a throwaway one reveals ReleaseBuffer.
static void InstallSilentAudio() {
    const HRESULT comInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioClient* client = nullptr;
    IAudioRenderClient* render = nullptr;
    WAVEFORMATEX* format = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))
        && SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device))
        && SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client)))
        && SUCCEEDED(client->GetMixFormat(&format))
        && SUCCEEDED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 10000000, 0, format, nullptr))
        && SUCCEEDED(client->GetService(IID_PPV_ARGS(&render)))) {
        void** vtable = *reinterpret_cast<void***>(render);
        const MH_STATUS st = MH_CreateHook(vtable[4], reinterpret_cast<LPVOID>(&MyReleaseBuffer),
                                           reinterpret_cast<LPVOID*>(&pOrigReleaseBuffer));
        Out("Headless", "Silencing audio output: %s", st == MH_OK ? "ok" : "FAILED");
    } else {
        Out("Headless", "No audio output device, nothing to silence");
    }
    if (render) render->Release();
    if (client) client->Release();
    if (device) device->Release();
    if (enumerator) enumerator->Release();
    if (format) CoTaskMemFree(format);
    if (SUCCEEDED(comInit))
        CoUninitialize();
}

static std::atomic<bool> gGoodbyeSent { false };
static void EmitGoodbyeOnce() {
    bool expected = false;
    if (!gGoodbyeSent.compare_exchange_strong(expected, true))
        return;
    NoobHook::SendGoodbye(static_cast<int>(GetCurrentProcessId()));
    Out("Exit", "Sent Goodbye ping");
}

static void (WINAPI* pOrigExitProcess)(UINT);
static void WINAPI MyExitProcess(UINT exitCode) {
    Patches::InstallCrashDiagnostics_LogBacktrace();
    EmitGoodbyeOnce();
    pOrigExitProcess(exitCode);
}

static void (WINAPI* pOrigRtlExitUserProcess)(NTSTATUS);
static void WINAPI MyRtlExitUserProcess(NTSTATUS exitStatus) {
    Patches::InstallCrashDiagnostics_LogBacktrace();
    EmitGoodbyeOnce();
    pOrigRtlExitUserProcess(exitStatus);
}

static NoobHook::ProcessInfo gProcessInfo;

static DWORD WINAPI HeartbeatThread(LPVOID) {
    while (!gGoodbyeSent.load()) {
        Sleep(5000);
        if (gGoodbyeSent.load()) break;
        NoobHook::SendHeartbeat(gProcessInfo);
    }
    return 0;
}

DWORD WINAPI Thread(LPVOID param) {
 	Out("Main", "Initializing noobHook");

    char portBuf[16];
    if (GetEnvironmentVariableA("NOOBHOOK_HTTP_PORT", portBuf, sizeof(portBuf)) > 0)
        gEmuHttpPort = static_cast<uint16_t>(atoi(portBuf));
    if (GetEnvironmentVariableA("NOOBHOOK_HTTPS_PORT", portBuf, sizeof(portBuf)) > 0)
        gEmuHttpsPort = static_cast<uint16_t>(atoi(portBuf));
    Out("Main", "Emulator ports: HTTP=%d HTTPS=%d", gEmuHttpPort, gEmuHttpsPort);
    
    {
        wchar_t wv2Args[512];
        swprintf(wv2Args, 512,
            L"--host-resolver-rules=\"MAP *.roblox.com 127.0.0.1:%u,MAP roblox.com 127.0.0.1:%u\" --ignore-certificate-errors",
            (unsigned)gEmuHttpsPort, (unsigned)gEmuHttpsPort);
        SetEnvironmentVariableW(L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS", wv2Args);
        Out("Main", "Routed WebView2 -> emulator :%d via WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS", gEmuHttpsPort);
    }

    gProcessInfo = NoobHook::CollectProcessInfo();
    Out("Main", "Process info: pid=%d side=%d version=%s port=%d placeId=%lld",
        gProcessInfo.Pid, (int)gProcessInfo.Side, gProcessInfo.Version ? gProcessInfo.Version : "",
        gProcessInfo.Port, (long long)gProcessInfo.PlaceId);

    Out("Main", "Initializing MinHook");
    InitializeCriticalSection(&gCaLock);
    MH_Initialize();
    auto hook = [](const wchar_t* mod, const char* fn, LPVOID detour, LPVOID* orig) -> bool {
        Out("MinHook", "CreateHookApi(%ls!%s) START", mod, fn);
        MH_STATUS st = MH_CreateHookApi(mod, fn, detour, orig);
        Out("MinHook", "CreateHookApi(%ls!%s) = %d (%s)", mod, fn, (int)st,
            st == MH_OK ? "ok" : "FAILED");
        return st == MH_OK;
    };
    Out("Main", "Installing hooks...");
    hook(L"ws2_32", "connect", MyConnect, (LPVOID*)&pOrigConnect);
    hook(L"ws2_32", "WSAConnect", MyWSAConnect, (LPVOID*)&pOrigWSAConnect);
    hook(L"ws2_32", "getaddrinfo", MyGetAddrInfo, (LPVOID*)&pOrigGetAddrInfo);
    hook(L"ws2_32", "GetAddrInfoW", MyGetAddrInfoW, (LPVOID*)&pOrigGetAddrInfoW);
    hook(L"ws2_32", "GetAddrInfoExW", MyGetAddrInfoExW, (LPVOID*)&pOrigGetAddrInfoExW);
    HookConnectEx();
    hook(L"wininet", "InternetConnectW", MyInternetConnectW, (LPVOID*)&pOrigInternetConnectW);
    hook(L"winhttp", "WinHttpConnect", MyWinHttpConnect, (LPVOID*)&pOrigWinHttpConnect);
    hook(L"winhttp", "WinHttpSendRequest", MyWinHttpSendRequest, (LPVOID*)&pOrigWinHttpSendRequest);
    hook(L"kernel32", "CreateFileW", MyCreateFileW, (LPVOID*)&pOrigCreateFileW);
    hook(L"kernel32", "CreateFileA", MyCreateFileA, (LPVOID*)&pOrigCreateFileA);
    hook(L"ntdll", "NtCreateFile", MyNtCreateFile, (LPVOID*)&pOrigNtCreateFile);
    hook(L"ntdll", "NtOpenFile", MyNtOpenFile, (LPVOID*)&pOrigNtOpenFile);
    {
        wchar_t self[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        if (_wcsicmp(PathFileName(self), L"RobloxStudioBeta.exe") == 0)
            hook(L"kernel32", "CreateProcessW", MyCreateProcessW, (LPVOID*)&pOrigCreateProcessW);
    }
    hook(L"kernel32", "ExitProcess", MyExitProcess, (LPVOID*)&pOrigExitProcess);
    hook(L"ntdll", "RtlExitUserProcess", MyRtlExitUserProcess, (LPVOID*)&pOrigRtlExitUserProcess);
    LoadLibraryW(L"crypt32.dll");
    hook(L"crypt32", "CertVerifyCertificateChainPolicy", MyCertVerifyCertificateChainPolicy, (LPVOID*)&pOrigCertVerifyChainPolicy);
    hook(L"crypt32", "CertGetCertificateChain", MyCertGetCertificateChain, (LPVOID*)&pOrigCertGetCertificateChain);
    if (gHeadless) {
        Out("Main", "Headless server: hiding top-level windows");
        LoadLibraryW(L"user32.dll");
        hook(L"user32", "ShowWindow", MyShowWindow, (LPVOID*)&pOrigShowWindow);
        hook(L"user32", "ShowWindowAsync", MyShowWindowAsync, (LPVOID*)&pOrigShowWindowAsync);
        hook(L"user32", "SetWindowPos", MySetWindowPos, (LPVOID*)&pOrigSetWindowPos);
        hook(L"user32", "CreateWindowExW", MyCreateWindowExW, (LPVOID*)&pOrigCreateWindowExW);
        hook(L"user32", "CreateWindowExA", MyCreateWindowExA, (LPVOID*)&pOrigCreateWindowExA);
        InstallSilentAudio();
    }
#if defined(_M_IX86)
    Patches::InstallCsgHeapGuard(); // b2: swallow the corrupt CSG temp-buffer free (0.574) so load survives
#endif
    Out("Main", "Hooks created.");

    Out("Main", "Enabling hooks in-process...");
    MH_EnableHook(MH_ALL_HOOKS);
    Out("Main", "All hooks enabled");

    // The injector keeps the engine suspended until this is set (see Injector.cpp).
    {
        wchar_t readyName[64];
        swprintf(readyName, 64, L"Local\\NoobHookReady-%lu", GetCurrentProcessId());
        if (HANDLE ready = OpenEventW(EVENT_MODIFY_STATE, FALSE, readyName)) {
            SetEvent(ready);
            CloseHandle(ready);
        }
    }

    // After the hooks, because the emulator can take a while to answer and the engine is
    // running by then.
    if (NoobHook::SendHello(gProcessInfo))
        Out("Main", "Sent Hello ping to server emulator");
    else
        Out("Main", "Failed to send Hello ping (server emulator unreachable?)");

    HANDLE hbThread = CreateThread(0, 0, HeartbeatThread, nullptr, 0, nullptr);
    if (hbThread) CloseHandle(hbThread);

#if defined(_WIN64)
    char exePath[MAX_PATH] = {0};
    GetModuleFileNameA(NULL, exePath, MAX_PATH);
    const char* exeName = strrchr(exePath, '\\');
    exeName = exeName ? exeName + 1 : exePath;
    if (_stricmp(exeName, "RobloxStudioBeta.exe") == 0) {
        char dllDir[MAX_PATH] = {0};
        DWORD n = GetModuleFileNameA(reinterpret_cast<HMODULE>(param), dllDir, MAX_PATH);
        if (n > 0) {
            char* slash = strrchr(dllDir, '\\');
            if (slash) *slash = '\0';
            std::string path = std::string(dllDir) + "\\noobhook_x86-64_localrcc.dll";
            Out("Main", "Studio binary detected -- loading %s", path.c_str());
            HMODULE localRcc = LoadLibraryA(path.c_str());
            if (localRcc == nullptr) {
                Out("Main", "Failed to load noobhook_x86-64_localrcc.dll (err=%lu)", GetLastError());
            } else {
                using LocalRccInitialize = DWORD (WINAPI*)(LPVOID);
                auto initialize = reinterpret_cast<LocalRccInitialize>(
                    GetProcAddress(localRcc, "NoobLocalRccInitialize"));
                if (initialize == nullptr) {
                    Out("Main", "noobhook_x86-64_localrcc.dll has no initializer (err=%lu)",
                        GetLastError());
                } else {
                    const DWORD result = initialize(localRcc);
                    if (result == ERROR_SUCCESS)
                        Out("Main", "noobhook_x86-64_localrcc.dll initialized");
                    else
                        Out("Main", "noobhook_x86-64_localrcc.dll initialization failed: %lu",
                            result);
                }
            }
        }
    }
#endif

    Patches::InstallCrashDiagnostics();

    Out("Main", "Done");
    //fclose(file);

    return 0;
}

BOOL APIENTRY DllMain(HINSTANCE hModule, DWORD reason, LPVOID lpReserved) {
    HANDLE hThread = NULL;
    switch (reason) {
    case DLL_PROCESS_ATTACH:
        gSelfModule = hModule;
        {
            wchar_t configuredLog[MAX_PATH] = {};
            DWORD configuredLogLength = GetEnvironmentVariableW(
                L"NOOBHOOK_LOG_PATH", configuredLog, _countof(configuredLog));
            if (configuredLogLength > 0 && configuredLogLength < _countof(configuredLog))
                gFile = _wfreopen(configuredLog, L"w", stdout);
            else
                gFile = freopen("noobhook.log", "w", stdout);
        }
        if (gFile == nullptr) {
            MessageBoxA(NULL, "Failed to open log file for writing.", "noobHook", MB_ICONWARNING | MB_OK);
        }
        {
            wchar_t headless[4] = {};
            gHeadless = GetEnvironmentVariableW(L"NOOBHOOK_HEADLESS", headless, _countof(headless)) == 1
                && headless[0] == L'1';
            const DWORD length = GetEnvironmentVariableW(L"NOOBHOOK_FLAGS_FILE", gFlagsFile, _countof(gFlagsFile));
            if (length == 0 || length >= _countof(gFlagsFile))
                gFlagsFile[0] = 0;
        }

#if defined(_M_IX86)
        Patches::InstallClusterNullGuard(); // survive the player's corrupt-union cluster crashes
        Patches::InstallUnionRenderUnlock(); // experiment: un-gate the new-vertex-format render path so 2026 unions display
#endif
        Out("DllMain", "Applying patches...");
        Patches::RemoveTrustCheck();
        Patches::RemoveSignatureCheck();
        Patches::AllowLocalRccClients();
        Patches::RemoveTLSVerification();
        Patches::FixSettingsKeyMustBeDefined();
        Patches::FixInsertObjects();
        Patches::InstallCarryScriptSource();
        Patches::InstallCompileReplicatedScripts();
#if defined(_M_X64)
        Patches::InstallTrampolineIntegrityBypass();
#endif

        DisableThreadLibraryCalls(hModule);

        // Run in a real thread (needed for LoadLibrary from DllMain to not deadlock).
        {
            HANDLE hThread = CreateThread(0, 0, Thread, hModule, CREATE_SUSPENDED, 0);
            SetThreadPriority(hThread, THREAD_PRIORITY_TIME_CRITICAL);
            ResumeThread(hThread);
            CloseHandle(hThread);
        }
        break;
    case DLL_PROCESS_DETACH:
        EmitGoodbyeOnce();
        MH_Uninitialize();
        if (lpReserved != nullptr)
            break;
        break;
    default:
        break;
    }
    return TRUE;
}
