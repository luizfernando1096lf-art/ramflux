// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <tlhelp32.h>
#include <sddl.h>
#include <strsafe.h>
#include <shlobj.h>
#include <dbghelp.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>
#include <stdint.h>
#include <atomic>
#include <cstring>
#include <string>

static const wchar_t* PIPE_NAME = L"\\\\.\\pipe\\RAMFluxHelper";
static const wchar_t* TASK_NAME = L"RAMFluxHelper";
static const wchar_t* MUTEX_NAME = L"Local\\RAMFluxHelperMutex";
static HANDLE g_stopEvent = nullptr;
static wchar_t s_expectedClientPath[MAX_PATH];

static constexpr size_t HASH_SIZE = 32;
static uint8_t s_expectedClientHash[HASH_SIZE] = {};
static std::atomic<bool> s_hashValid{false};

// Cert pinning (V1 fix): SHA-256 thumbprint of the signer certificate of
// RAMFlux.exe captured at helper startup. Empty => boot binary was unsigned
// (dev build): fall back to hash-only check with a warning.
static constexpr size_t CERT_THUMB_SIZE = 32;
static uint8_t s_expectedCertThumb[CERT_THUMB_SIZE] = {};
static std::atomic<bool> s_certPinned{false};

static bool computeFileHash(const wchar_t* path, uint8_t outHash[HASH_SIZE]) {
    HANDLE hFile = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if(hFile == INVALID_HANDLE_VALUE) return false;
    HCRYPTPROV hProv = 0;
    if(!CryptAcquireContextW(&hProv, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) {
        CloseHandle(hFile);
        return false;
    }
    HCRYPTHASH hHash = 0;
    if(!CryptCreateHash(hProv, CALG_SHA_256, 0, 0, &hHash)) {
        CryptReleaseContext(hProv, 0);
        CloseHandle(hFile);
        return false;
    }
    BYTE buf[8192];
    DWORD read = 0;
    BOOL ok = TRUE;
    while(ok && ReadFile(hFile, buf, sizeof(buf), &read, nullptr) && read > 0) {
        ok = CryptHashData(hHash, buf, read, 0);
        if(!ok) break;
    }
    DWORD len = HASH_SIZE;
    BOOL got = CryptGetHashParam(hHash, HP_HASHVAL, outHash, &len, 0);
    CryptDestroyHash(hHash);
    CryptReleaseContext(hProv, 0);
    CloseHandle(hFile);
    return got && len == HASH_SIZE;
}

// Returns true + fills thumb with the SHA-256 of the signer's leaf certificate
// if 'path' carries a valid Authenticode signature; false otherwise.
static bool getSignerThumbprint(const wchar_t* path, uint8_t thumbOut[CERT_THUMB_SIZE]) {
    WINTRUST_FILE_INFO fileInfo{};
    fileInfo.cbStruct = sizeof(fileInfo);
    fileInfo.pcwszFilePath = path;
    GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    WINTRUST_DATA wd{};
    wd.cbStruct = sizeof(wd);
    wd.dwUIChoice = WTD_UI_NONE;
    wd.fdwRevocationChecks = WTD_REVOKE_NONE;
    wd.dwUnionChoice = WTD_CHOICE_FILE;
    wd.pFile = &fileInfo;
    wd.dwStateAction = WTD_STATEACTION_VERIFY;
    bool ok = false;
    PCCERT_CONTEXT signer = nullptr;
    if(WinVerifyTrust(nullptr, &policy, &wd) == ERROR_SUCCESS) {
        CRYPT_PROVIDER_DATA const* prov =
            WTHelperProvDataFromStateData(wd.hWVTStateData);
        if(prov && prov->csSigners > 0 && prov->pasSigners
            && prov->pasSigners[0].csCertChain > 0 && prov->pasSigners[0].pasCertChain) {
            signer = CertDuplicateCertificateContext(
                prov->pasSigners[0].pasCertChain[0].pCert);
        }
    }
    wd.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &policy, &wd);
    if(signer) {
        DWORD tlen = CERT_THUMB_SIZE;
        if(CertGetCertificateContextProperty(signer, CERT_HASH_PROP_ID,
            thumbOut, &tlen) && tlen == CERT_THUMB_SIZE) {
            ok = true;
        }
        CertFreeCertificateContext(signer);
    }
    return ok;
}

static PSECURITY_DESCRIPTOR createGlobalMutexSD() {
    // Allow SYSTEM/Administrators full control, and Everyone SYNCHRONIZE so that
    // non-elevated clients can detect the helper (OpenMutex(SYNCHRONIZE)) without being able to modify it.
    // Mandatory label Medium (NW) lets medium-integrity clients synchronize while blocking Low IL.
    PSECURITY_DESCRIPTOR sd = nullptr;
    if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(
        L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;0x100000;;;WD)S:(ML;;NW;;;ME)", SDDL_REVISION_1, &sd, nullptr))
        return nullptr;
    return sd;
}

static bool isProtectedInstallPath(const wchar_t* modulePath) {
    // Fail-closed: if we cannot resolve the protected roots, we must NOT register
    // an elevated logon task (that would allow privilege escalation from a
    // user-writable install directory).
    wchar_t progFiles[MAX_PATH]{};
    wchar_t progFilesX86[MAX_PATH]{};
    wchar_t winDir[MAX_PATH]{};
    bool ok = SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PROGRAM_FILES, nullptr, 0, progFiles))
        && SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PROGRAM_FILESX86, nullptr, 0, progFilesX86))
        && GetWindowsDirectoryW(winDir, MAX_PATH) > 0;
    if(!ok || progFiles[0] == L'\0' || progFilesX86[0] == L'\0' || winDir[0] == L'\0')
        return false;
    auto upcase = [](const std::wstring& s) {
        std::wstring r = s; for(auto& c : r) c = static_cast<wchar_t>(towupper(c)); return r;
    };
    // Require a whole-directory prefix ("C:\Program Files\" not "C:\Program Files2").
    auto isUnder = [](const std::wstring& path, const wchar_t* root) {
        std::wstring prefix = root;
        if(prefix.empty()) return false;
        while(!prefix.empty() && (prefix.back() == L'\\' || prefix.back() == L'/')) prefix.pop_back();
        if(prefix.empty()) return false;
        prefix += L'\\';
        return path.size() > prefix.size() && path.compare(0, prefix.size(), prefix) == 0;
    };
    std::wstring p = upcase(modulePath);
    return isUnder(p, upcase(std::wstring(progFiles)).c_str())
        || isUnder(p, upcase(std::wstring(progFilesX86)).c_str())
        || isUnder(p, upcase(std::wstring(winDir)).c_str());
}
static void ensureScheduledTask() {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    PSECURITY_DESCRIPTOR sd = createGlobalMutexSD();
    sa.lpSecurityDescriptor = sd;
    HANDLE hGlobalMutex = CreateMutexW(&sa, FALSE, L"Global\\RAMFluxHelperTaskCreated");
    DWORD mutexErr = GetLastError();
    if(sd) LocalFree(sd);
    if(mutexErr == ERROR_ALREADY_EXISTS) { CloseHandle(hGlobalMutex); return; }

    wchar_t sysDir[MAX_PATH];
    GetSystemDirectoryW(sysDir, MAX_PATH);
    wchar_t cmd[MAX_PATH * 2];

    StringCchPrintfW(cmd, MAX_PATH * 2, L"\"%s\\cmd.exe\" /c \"\"%s\\schtasks.exe\" /query /tn \"%s\" >nul 2>nul\"", sysDir, sysDir, TASK_NAME);
    DWORD code = 1;
    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    if(CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 10000);
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    if(code == 0) { CloseHandle(hGlobalMutex); return; }

    wchar_t helperPath[MAX_PATH];
    GetModuleFileNameW(nullptr, helperPath, MAX_PATH);

    // Only auto-register an elevated logon task when installed in a system-protected
    // directory. If the install dir is user-writable, doing so would allow silent
    // privilege escalation (an attacker replaces the binary, which then runs elevated at logon).
    if(!isProtectedInstallPath(helperPath)) {
        OutputDebugStringW(L"RAMFluxHelper: skipping elevated scheduled task (not in a protected directory).");
        CloseHandle(hGlobalMutex);
        return;
    }

    StringCchPrintfW(cmd, MAX_PATH * 2, L"\"%s\\schtasks.exe\" /create /tn \"%s\" /tr \"\\\"%s\\\"\" /sc onlogon /rl HIGHEST /f",
        sysDir, TASK_NAME, helperPath);
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    if(CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 10000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    CloseHandle(hGlobalMutex);
}

static bool enablePrivilege(const wchar_t* privName) {
    HANDLE hToken;
    if(!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken))
        return false;
    LUID luid;
    if(!LookupPrivilegeValueW(nullptr, privName, &luid)) { CloseHandle(hToken); return false; }
    TOKEN_PRIVILEGES tp;
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Luid = luid;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    BOOL ok = AdjustTokenPrivileges(hToken, FALSE, &tp, sizeof(tp), nullptr, nullptr);
    DWORD err = GetLastError();
    CloseHandle(hToken);
    return ok && err == ERROR_SUCCESS;
}

static void disablePrivilege(const wchar_t* privName) {
    HANDLE hToken;
    if(!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, &hToken))
        return;
    LUID luid;
    if(!LookupPrivilegeValueW(nullptr, privName, &luid)) { CloseHandle(hToken); return; }
    TOKEN_PRIVILEGES tp;
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Luid = luid;
    tp.Privileges[0].Attributes = 0x0;
    AdjustTokenPrivileges(hToken, FALSE, &tp, sizeof(tp), nullptr, nullptr);
    CloseHandle(hToken);
}

// SystemMemoryListInformation is guarded by SeProfileSingleProcessPrivilege.
// SeLockMemoryPrivilege is NOT assigned by default (and is the wrong right),
// which silently turned every STANDBY/MODIFIED/WORKINGSET request into a no-op.
static bool memoryListCommand(DWORD cmd) {
    if(!enablePrivilege(SE_PROF_SINGLE_PROCESS_NAME)) {
        wchar_t msg[160];
        StringCchPrintfW(msg, 160,
            L"RAMFluxHelper: SeProfileSingleProcessPrivilege unavailable (err=%lu)\n",
            GetLastError());
        OutputDebugStringW(msg);
        return false;
    }
    HMODULE hNt = GetModuleHandleW(L"ntdll.dll");
    if(!hNt) { disablePrivilege(SE_PROF_SINGLE_PROCESS_NAME); return false; }
    auto NtSet = (LONG(NTAPI*)(DWORD, PVOID, ULONG))GetProcAddress(hNt, "NtSetSystemInformation");
    if(!NtSet) { disablePrivilege(SE_PROF_SINGLE_PROCESS_NAME); return false; }
    struct { DWORD ListCommand; } c;
    c.ListCommand = cmd;
    LONG status = NtSet(0x50, &c, sizeof(c));
    disablePrivilege(SE_PROF_SINGLE_PROCESS_NAME);
    if(status != 0) {
        wchar_t msg[160];
        StringCchPrintfW(msg, 160,
            L"RAMFluxHelper: NtSetSystemInformation(0x50, %lu) failed: 0x%08lX\n",
            (unsigned long)cmd, (unsigned long)status);
        OutputDebugStringW(msg);
    }
    return status == 0;
}

// SYSTEM_MEMORY_LIST_COMMAND values:
//   0x02 EmptyWorkingSets, 0x03 FlushModifiedList, 0x04 PurgeStandbyList.
static bool clearStandbyList()      { return memoryListCommand(0x04); }
static bool clearModifiedPageList() { return memoryListCommand(0x03); }
static bool clearWorkingSet()       { return memoryListCommand(0x02); }
static bool clearCombinedPageList() {
    // Combined = flush modified (3) then purge standby (4).
    if(!clearModifiedPageList()) return false;
    return clearStandbyList();
}

// SYSTEM_FILECACHE_INFORMATION (64 bytes x64) under SystemFileCacheInformation (0x15).
struct HelperFileCacheInfo {
    SIZE_T CurrentSize;
    SIZE_T PeakSize;
    ULONG PageFaultCount;
    SIZE_T MinimumWorkingSet;
    SIZE_T MaximumWorkingSet;
    SIZE_T CurrentSizeIncludingTransitionInPages;
    SIZE_T PeakSizeIncludingTransitionInPages;
    ULONG TransitionRePurposeCount;
    ULONG Flags;
};
static_assert(sizeof(HelperFileCacheInfo) == 64, "SYSTEM_FILECACHE_INFORMATION size mismatch");
static bool clearSystemFileCache() {
    if(!enablePrivilege(SE_PROF_SINGLE_PROCESS_NAME)) return false;
    if(!enablePrivilege(SE_INCREASE_QUOTA_NAME)) {
        disablePrivilege(SE_PROF_SINGLE_PROCESS_NAME);
        return false;
    }
    HMODULE hNt = GetModuleHandleW(L"ntdll.dll");
    if(!hNt) {
        disablePrivilege(SE_INCREASE_QUOTA_NAME);
        disablePrivilege(SE_PROF_SINGLE_PROCESS_NAME);
        return false;
    }
    auto NtSet = (LONG(NTAPI*)(DWORD, PVOID, ULONG))GetProcAddress(hNt, "NtSetSystemInformation");
    if(!NtSet) {
        disablePrivilege(SE_INCREASE_QUOTA_NAME);
        disablePrivilege(SE_PROF_SINGLE_PROCESS_NAME);
        return false;
    }
    HelperFileCacheInfo info{};
    info.MinimumWorkingSet = (SIZE_T)-1;
    info.MaximumWorkingSet = (SIZE_T)-1;
    BOOL ok = NtSet(0x15, &info, sizeof(info)) == 0;
    disablePrivilege(SE_INCREASE_QUOTA_NAME);
    disablePrivilege(SE_PROF_SINGLE_PROCESS_NAME);
    return ok;
}

static bool isHelperCriticalProcess(HANDLE hProcess) {
    wchar_t path[MAX_PATH]{};
    DWORD sz = MAX_PATH;
    if(!QueryFullProcessImageNameW(hProcess, 0, path, &sz)) return true; // fail-closed
    const wchar_t* base = wcsrchr(path, L'\\');
    base = base ? base + 1 : path;
    static const wchar_t* const deny[] = {
        L"lsass.exe", L"csrss.exe", L"winlogon.exe", L"services.exe",
        L"smss.exe", L"svchost.exe", L"wininit.exe", L"System", L"Registry",
        L"Memory Compression", L"dwm.exe", L"fontdrvhost.exe"
    };
    for(const wchar_t* d : deny) {
        if(_wcsicmp(base, d) == 0) return true;
    }
    return false;
}
static bool trimProcess(DWORD pid) {
    if(pid <= 4 || pid == GetCurrentProcessId()) return false;
    HANDLE hProcess = OpenProcess(PROCESS_SET_QUOTA | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess) return false;
    if(isHelperCriticalProcess(hProcess)) { CloseHandle(hProcess); return false; }
    BOOL ok = SetProcessWorkingSetSize(hProcess, (SIZE_T)-1, (SIZE_T)-1);
    CloseHandle(hProcess);
    return ok != FALSE;
}

static bool trimAllProcesses() {
    HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if(hSnapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe32;
    pe32.dwSize = sizeof(pe32);
    if(Process32FirstW(hSnapshot, &pe32)) {
        do {
            if(pe32.th32ProcessID > 4 && pe32.th32ProcessID != GetCurrentProcessId())
                trimProcess(pe32.th32ProcessID);
        } while(Process32NextW(hSnapshot, &pe32));
    }
    CloseHandle(hSnapshot);
    return true;
}

static void sendResponse(HANDLE hPipe, const wchar_t* msg) {
    DWORD len = (DWORD)(wcslen(msg) * sizeof(wchar_t));
    DWORD written = 0;
    WriteFile(hPipe, msg, len, &written, nullptr);
}

static void processCommand(HANDLE hPipe, const wchar_t* cmd) {
    if(wcscmp(cmd, L"PING") == 0) {
        sendResponse(hPipe, L"OK\n");
    } else if(wcscmp(cmd, L"STANDBY") == 0) {
        sendResponse(hPipe, clearStandbyList() ? L"OK\n" : L"FAIL\n");
    } else if(wcscmp(cmd, L"MODIFIED") == 0) {
        sendResponse(hPipe, clearModifiedPageList() ? L"OK\n" : L"FAIL\n");
    } else if(wcscmp(cmd, L"WORKINGSET") == 0) {
        sendResponse(hPipe, clearWorkingSet() ? L"OK\n" : L"FAIL\n");
    } else if(wcscmp(cmd, L"COMBINED") == 0) {
        sendResponse(hPipe, clearCombinedPageList() ? L"OK\n" : L"FAIL\n");
    } else if(wcscmp(cmd, L"DEFRAG") == 0) {
        sendResponse(hPipe, clearCombinedPageList() ? L"OK\n" : L"FAIL\n");
    } else if(wcscmp(cmd, L"FILECACHE") == 0) {
        sendResponse(hPipe, clearSystemFileCache() ? L"OK\n" : L"FAIL\n");
    } else if(wcscmp(cmd, L"TRIMALL") == 0) {
        sendResponse(hPipe, trimAllProcesses() ? L"OK\n" : L"FAIL\n");
    } else if(wcsncmp(cmd, L"TRIM:", 5) == 0) {
        // Strict PID parsing: digits only, no suffix garbage, no zero/overflow.
        const wchar_t* num = cmd + 5;
        wchar_t* endPtr = nullptr;
        unsigned long pid = wcstoul(num, &endPtr, 10);
        bool valid = (num[0] != L'\0' && endPtr && *endPtr == L'\0' && pid > 4 && pid <= 0xFFFFFFFE);
        sendResponse(hPipe, (valid && trimProcess((DWORD)pid)) ? L"OK\n" : L"FAIL\n");
    } else if(wcscmp(cmd, L"QUIT") == 0) {
        // Remote shutdown removed: any authenticated client could DoS the
        // elevated helper. Stop only via SCM/service control or console.
        sendResponse(hPipe, L"FAIL:UNKNOWN\n");
    } else {
        sendResponse(hPipe, L"FAIL:UNKNOWN\n");
    }
}

static PSECURITY_DESCRIPTOR createPipeSecurity() {
    static wchar_t s_daclStr[256] = {};
    if(s_daclStr[0] == L'\0') {
        HANDLE hToken = nullptr;
        if(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
            DWORD size = 0;
            GetTokenInformation(hToken, TokenUser, nullptr, 0, &size);
            if(size > 0) {
                auto* tokenUser = reinterpret_cast<TOKEN_USER*>(malloc(size));
                if(tokenUser) {
                    if(GetTokenInformation(hToken, TokenUser, tokenUser, size, &size)) {
                        LPWSTR sidStr = nullptr;
                        if(ConvertSidToStringSidW(tokenUser->User.Sid, &sidStr)) {
                            HRESULT hr = StringCchPrintfW(s_daclStr, 256,
                                L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;%s)S:(ML;;NW;;;ME)", sidStr);
                            if(FAILED(hr)) s_daclStr[0] = L'\0';
                            LocalFree(sidStr);
                        }
                    }
                    free(tokenUser);
                }
            }
            CloseHandle(hToken);
        }
        if(s_daclStr[0] == L'\0')
            StringCchCopyW(s_daclStr, 256, L"D:(A;;GA;;;SY)(A;;GA;;;BA)S:(ML;;NW;;;ME)");
    }
    PSECURITY_DESCRIPTOR sd = nullptr;
    if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(
        s_daclStr, SDDL_REVISION_1, &sd, nullptr))
        return nullptr;
    return sd;
}

static bool verifyClient(HANDLE hPipe) {
    ULONG clientPid = 0;
    if(!GetNamedPipeClientProcessId(hPipe, &clientPid)) return false;

    DWORD clientSession = 0, ourSession = 0;
    if(!ProcessIdToSessionId(clientPid, &clientSession)) return false;
    if(!ProcessIdToSessionId(GetCurrentProcessId(), &ourSession)) return false;
    if(clientSession != ourSession) return false;

    if(!ImpersonateNamedPipeClient(hPipe)) return false;

    // Hardening: require real impersonation token at >= medium integrity.
    // Prevents anonymous/identification-level and Low-integrity callers.
    {
        HANDLE hThreadTok = nullptr;
        bool tokOk = false;
        if(OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, FALSE, &hThreadTok)) {
            SECURITY_IMPERSONATION_LEVEL lvl = SecurityAnonymous;
            DWORD retLen = 0;
            if(GetTokenInformation(hThreadTok, TokenImpersonationLevel, &lvl, sizeof(lvl), &retLen)
                && lvl == SecurityImpersonation) {
                DWORD ilSize = 0;
                GetTokenInformation(hThreadTok, TokenIntegrityLevel, nullptr, 0, &ilSize);
                if(ilSize > 0) {
                    auto* il = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(malloc(ilSize));
                    if(il) {
                        if(GetTokenInformation(hThreadTok, TokenIntegrityLevel, il, ilSize, &retLen)) {
                            DWORD rid = *GetSidSubAuthority(il->Label.Sid,
                                *GetSidSubAuthorityCount(il->Label.Sid) - 1);
                            if(rid >= SECURITY_MANDATORY_MEDIUM_RID) tokOk = true;
                        }
                        free(il);
                    }
                }
            }
            CloseHandle(hThreadTok);
        }
        if(!tokOk) { RevertToSelf(); return false; }
    }

    HANDLE hClient = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, clientPid);
    if(!hClient) { RevertToSelf(); return false; }

    wchar_t exePath[MAX_PATH];
    DWORD exeSize = MAX_PATH;
    if(!QueryFullProcessImageNameW(hClient, 0, exePath, &exeSize)) {
        CloseHandle(hClient); RevertToSelf(); return false;
    }
    CloseHandle(hClient);

    bool pathOk = (_wcsicmp(exePath, s_expectedClientPath) == 0);
    if(!pathOk) { RevertToSelf(); return false; }

    // Hash check — only if WinMain successfully computed expected hash.
    // If s_hashValid is false (RAMFlux.exe not found at startup) we fail closed.
    if(!s_hashValid.load(std::memory_order_acquire)) { RevertToSelf(); return false; }

    uint8_t clientHash[HASH_SIZE];
    if(!computeFileHash(exePath, clientHash)) { RevertToSelf(); return false; }

    bool match = true;
    for(size_t i = 0; i < HASH_SIZE; ++i) {
        if(clientHash[i] != s_expectedClientHash[i]) { match = false; break; }
    }
    if(!match) { RevertToSelf(); return false; }

    // Cert pinning: if the boot-time binary was signed, the connecting binary
    // must carry the SAME signer. This defeats hash-repin (replace exe +
    // restart helper) because the attacker cannot sign with our key.
    if(s_certPinned.load(std::memory_order_acquire)) {
        uint8_t clientThumb[CERT_THUMB_SIZE]{};
        bool thumbOk = getSignerThumbprint(exePath, clientThumb);
        if(!thumbOk) { RevertToSelf(); return false; }
        for(size_t i = 0; i < CERT_THUMB_SIZE; ++i) {
            if(clientThumb[i] != s_expectedCertThumb[i]) { match = false; break; }
        }
    }
    RevertToSelf();
    return match;
}
static DWORD WINAPI pipeThread(LPVOID) {
    PSECURITY_DESCRIPTOR sd = createPipeSecurity();
    if(!sd) {
        // Fail closed: never expose an unsecured pipe. Signal the main thread so
        // the elevated process exits instead of lingering as a zombie holding
        // the singleton mutex (availability + least privilege).
        OutputDebugStringW(L"RAMFluxHelper: pipe security descriptor failed, exiting.\n");
        if(g_stopEvent) SetEvent(g_stopEvent);
        return 1;
    }
    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = sd;
    sa.bInheritHandle = FALSE;

    for(;;) {
        DWORD flags = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE;
        HANDLE hPipe = CreateNamedPipeW(
            PIPE_NAME, flags,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
            1, 4096, 4096, 0, &sa);
        if(hPipe == INVALID_HANDLE_VALUE) {
            if(WaitForSingleObject(g_stopEvent, 1000) == WAIT_OBJECT_0) break;
            continue;
        }
        OVERLAPPED connOv{}; connOv.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if(!ConnectNamedPipe(hPipe, &connOv)) {
            DWORD err = GetLastError();
            if(err == ERROR_IO_PENDING) {
                if(WaitForSingleObject(connOv.hEvent, 5000) == WAIT_TIMEOUT) {
                    // Cancel and wait for completion before the stack OVERLAPPED dies.
                    CancelIoEx(hPipe, &connOv);
                    DWORD cancelled = 0;
                    GetOverlappedResult(hPipe, &connOv, &cancelled, TRUE);
                    CloseHandle(connOv.hEvent); CloseHandle(hPipe); continue;
                }
                DWORD dummy = 0;
                if(!GetOverlappedResult(hPipe, &connOv, &dummy, FALSE)) {
                    CloseHandle(connOv.hEvent); CloseHandle(hPipe); continue;
                }
            } else if(err != ERROR_PIPE_CONNECTED) {
                CloseHandle(connOv.hEvent); CloseHandle(hPipe); continue;
            }
        }
        CloseHandle(connOv.hEvent);
        if(!verifyClient(hPipe)) {
            // Rate-limit unauthenticated churn: hash-per-connect is expensive,
            // so back off after repeated failures (single-threaded server).
            static int failCount = 0;
            static ULONGLONG lastFailTick = 0;
            ULONGLONG nowTick = GetTickCount64();
            if(nowTick - lastFailTick < 60000) failCount++;
            else failCount = 1;
            lastFailTick = nowTick;
            DisconnectNamedPipe(hPipe);
            CloseHandle(hPipe);
            if(failCount >= 5) { Sleep(2000); failCount = 0; }
            continue;
        }
        wchar_t buf[4096];
        DWORD bytesRead = 0;
        OVERLAPPED ov{};
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        BOOL readOk = ReadFile(hPipe, buf, sizeof(buf) - sizeof(wchar_t), &bytesRead, &ov);
        if(!readOk && GetLastError() == ERROR_IO_PENDING) {
            if(WaitForSingleObject(ov.hEvent, 5000) == WAIT_TIMEOUT) {
                CancelIoEx(hPipe, &ov);
                DWORD cancelled = 0;
                GetOverlappedResult(hPipe, &ov, &cancelled, TRUE);
                CloseHandle(ov.hEvent);
                DisconnectNamedPipe(hPipe); CloseHandle(hPipe);
                continue;
            }
            if(!GetOverlappedResult(hPipe, &ov, &bytesRead, FALSE)) {
                CancelIoEx(hPipe, &ov);
                DWORD cancelled = 0;
                GetOverlappedResult(hPipe, &ov, &cancelled, TRUE);
                readOk = FALSE;
            }
        }
        CloseHandle(ov.hEvent);
        if(readOk && bytesRead > 0) {
            buf[bytesRead / sizeof(wchar_t)] = L'\0';
            wchar_t* nl = wcschr(buf, L'\n');
            if(nl) *nl = L'\0';
            processCommand(hPipe, buf);
            FlushFileBuffers(hPipe);
        }
        DisconnectNamedPipe(hPipe);
        CloseHandle(hPipe);
    }
    LocalFree(sa.lpSecurityDescriptor);
    return 0;
}

static LONG WINAPI helperCrashHandler(EXCEPTION_POINTERS* ex) {
    wchar_t tempPath[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tempPath);
    wchar_t logPath[MAX_PATH]{};
    StringCchPrintfW(logPath, MAX_PATH, L"%sRAMFluxHelper_crash.log", tempPath);
    FILE* crashLog = nullptr;
    _wfopen_s(&crashLog, logPath, L"w");
    if(crashLog) {
        fprintf(crashLog, "RAMFluxHelper CRASH\nException code: 0x%08lX\nException address: %p\n",
            (unsigned long)ex->ExceptionRecord->ExceptionCode, ex->ExceptionRecord->ExceptionAddress);
        fclose(crashLog);
    }
    wchar_t dmpPath[MAX_PATH]{};
    StringCchPrintfW(dmpPath, MAX_PATH, L"%sRAMFluxHelper_crash.dmp", tempPath);
    HANDLE hFile = CreateFileW(dmpPath, GENERIC_WRITE, 0, nullptr,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if(hFile != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mei{};
        mei.ThreadId = GetCurrentThreadId();
        mei.ExceptionPointers = ex;
        mei.ClientPointers = FALSE;
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(),
            hFile, MiniDumpNormal, &mei, nullptr, nullptr);
        CloseHandle(hFile);
    }
    TerminateProcess(GetCurrentProcess(), 1);
    return EXCEPTION_EXECUTE_HANDLER;
}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    SetUnhandledExceptionFilter(helperCrashHandler);
    SetErrorMode(SEM_FAILCRITICALERRORS);
    if(GetModuleFileNameW(nullptr, s_expectedClientPath, MAX_PATH) > 0) {
        wchar_t* lastSlash = wcsrchr(s_expectedClientPath, L'\\');
        if(lastSlash) {
            StringCchCopyW(lastSlash + 1, MAX_PATH - static_cast<DWORD>(lastSlash + 1 - s_expectedClientPath), L"RAMFlux.exe");
        }
    }
    // Pre-compute expected hash of RAMFlux.exe — fail closed if unavailable
    {
        uint8_t h[HASH_SIZE];
        if(computeFileHash(s_expectedClientPath, h)) {
            memcpy(s_expectedClientHash, h, HASH_SIZE);
            s_hashValid.store(true, std::memory_order_release);
        }
        // Opportunistic cert pinning: if the boot binary is Authenticode-signed,
        // pin its signer; unsigned dev builds keep hash-only check (with warning).
        uint8_t thumb[CERT_THUMB_SIZE]{};
        if(getSignerThumbprint(s_expectedClientPath, thumb)) {
            memcpy(s_expectedCertThumb, thumb, CERT_THUMB_SIZE);
            s_certPinned.store(true, std::memory_order_release);
        } else {
            OutputDebugStringW(L"RAMFluxHelper: client binary unsigned, cert pinning disabled (dev mode).");
        }
    }
    PSECURITY_DESCRIPTOR mutexSd = createGlobalMutexSD();
    SECURITY_ATTRIBUTES mutexSa{};
    mutexSa.nLength = sizeof(mutexSa);
    mutexSa.lpSecurityDescriptor = mutexSd;
    HANDLE hSingleton = CreateMutexW(&mutexSa, TRUE, MUTEX_NAME);
    DWORD singletonErr = GetLastError();
    if(mutexSd) LocalFree(mutexSd);
    if(!hSingleton) return 1;
    if(singletonErr == ERROR_ALREADY_EXISTS) { CloseHandle(hSingleton); return 0; }

    ensureScheduledTask();

    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE hThread = CreateThread(nullptr, 0, pipeThread, nullptr, 0, nullptr);
    if(!hThread) { CloseHandle(g_stopEvent); return 1; }

    WaitForSingleObject(g_stopEvent, INFINITE);
    WaitForSingleObject(hThread, 5000);
    CloseHandle(hThread);
    CloseHandle(g_stopEvent);
    CloseHandle(hSingleton);
    return 0;
}
