// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <cstdint>
#include <string>
#include <strsafe.h>
#include "helper/HelperClient.h"

namespace RAMFlux::Helper {

static std::string s_lastError;
static const wchar_t* PIPE_NAME = L"\\\\.\\pipe\\RAMFluxHelper";

std::string lastError() { return s_lastError; }

static bool verifyServerPipe(HANDLE hPipe) {
    DWORD serverPid = 0;
    if(!GetNamedPipeServerProcessId(hPipe, &serverPid) || serverPid == 0) return false;
    if(serverPid == GetCurrentProcessId()) return false;
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, serverPid);
    if(!hProc) return false;
    wchar_t imgPath[MAX_PATH]{};
    DWORD sz = MAX_PATH;
    bool ok = (QueryFullProcessImageNameW(hProc, 0, imgPath, &sz) != 0);
    CloseHandle(hProc);
    if(!ok) return false;
    wchar_t* name = wcsrchr(imgPath, L'\\');
    name = name ? name + 1 : imgPath;
    if(_wcsicmp(name, L"RAMFluxHelper.exe") != 0) return false;
    // Squatter defense: server must live in the same directory as this client.
    wchar_t selfPath[MAX_PATH]{};
    DWORD selfLen = GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
    if(selfLen == 0 || selfLen >= MAX_PATH) return false;
    wchar_t* selfSlash = wcsrchr(selfPath, L'\\');
    wchar_t* srvSlash = wcsrchr(imgPath, L'\\');
    if(!selfSlash || !srvSlash) return false;
    size_t selfDirLen = static_cast<size_t>(selfSlash - selfPath);
    size_t srvDirLen = static_cast<size_t>(srvSlash - imgPath);
    if(selfDirLen != srvDirLen) return false;
    return _wcsnicmp(selfPath, imgPath, selfDirLen) == 0;
}
static HANDLE connectPipe() {
    for(int retry = 0; retry < 3; ++retry) {
        HANDLE hPipe = CreateFileW(PIPE_NAME, GENERIC_READ | GENERIC_WRITE,
            0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if(hPipe != INVALID_HANDLE_VALUE) {
            if(verifyServerPipe(hPipe)) return hPipe;
            CloseHandle(hPipe);
            s_lastError = "Untrusted helper pipe (possible impersonation)";
            return INVALID_HANDLE_VALUE;
        }
        if(retry < 2) Sleep(200);
    }
    s_lastError = "Helper not running";
    return INVALID_HANDLE_VALUE;
}

static bool sendRaw(const wchar_t* cmd) {
    HANDLE hPipe = connectPipe();
    if(hPipe == INVALID_HANDLE_VALUE) return false;

    DWORD mode = PIPE_READMODE_MESSAGE;
    SetNamedPipeHandleState(hPipe, &mode, nullptr, nullptr);

    DWORD cmdLen = (DWORD)(wcslen(cmd) * sizeof(wchar_t));
    DWORD written = 0;
    OVERLAPPED writeOv{};
    writeOv.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if(!writeOv.hEvent) {
        s_lastError = "Event create failed";
        CloseHandle(hPipe);
        return false;
    }
    BOOL writeOk = WriteFile(hPipe, cmd, cmdLen, &written, &writeOv);
    if(!writeOk && GetLastError() == ERROR_IO_PENDING) {
        DWORD wait = WaitForSingleObject(writeOv.hEvent, 5000);
        if(wait == WAIT_TIMEOUT) {
            // Cancel and drain before the stack OVERLAPPED goes out of scope.
            CancelIoEx(hPipe, &writeOv);
            DWORD cancelled = 0;
            GetOverlappedResult(hPipe, &writeOv, &cancelled, TRUE);
            s_lastError = "Write timeout";
            CloseHandle(writeOv.hEvent);
            CloseHandle(hPipe);
            return false;
        }
        writeOk = GetOverlappedResult(hPipe, &writeOv, &written, FALSE);
    }
    CloseHandle(writeOv.hEvent);
    if(!writeOk || written != cmdLen) {
        s_lastError = "Write failed";
        CloseHandle(hPipe);
        return false;
    }

    wchar_t reply[64]{};
    DWORD bytesRead = 0;
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if(!ov.hEvent) {
        s_lastError = "Event create failed";
        CloseHandle(hPipe);
        return false;
    }
    BOOL ok = ReadFile(hPipe, reply, sizeof(reply) - sizeof(wchar_t), &bytesRead, &ov);
    if(!ok && GetLastError() == ERROR_IO_PENDING) {
        DWORD wait = WaitForSingleObject(ov.hEvent, 5000);
        if(wait == WAIT_TIMEOUT) {
            CancelIoEx(hPipe, &ov);
            DWORD cancelled = 0;
            GetOverlappedResult(hPipe, &ov, &cancelled, TRUE);
            s_lastError = "Response timeout";
            CloseHandle(ov.hEvent);
            CloseHandle(hPipe);
            return false;
        }
        if(!GetOverlappedResult(hPipe, &ov, &bytesRead, FALSE)) {
            CancelIoEx(hPipe, &ov);
            DWORD cancelled = 0;
            GetOverlappedResult(hPipe, &ov, &cancelled, TRUE);
            s_lastError = "Overlapped result failed";
            CloseHandle(ov.hEvent);
            CloseHandle(hPipe);
            return false;
        }
        ok = TRUE;
    }
    CloseHandle(ov.hEvent);
    CloseHandle(hPipe);

    if(!ok || bytesRead == 0) {
        s_lastError = "No response";
        return false;
    }
    reply[bytesRead / sizeof(wchar_t)] = L'\0';
    if(wcsncmp(reply, L"OK", 2) == 0) return true;
    s_lastError = "Command failed";
    return false;
}

bool isHelperRunning() {
    HANDLE hMutex = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\RAMFluxHelperMutex");
    if(hMutex) { CloseHandle(hMutex); return true; }
    return false;
}

bool sendCommand(Command cmd) {
    // Do not pay connect/retry latency when the helper is not running.
    if(!isHelperRunning()) return false;
    switch(cmd) {
        case Command::Ping:      return sendRaw(L"PING\n");
        case Command::Standby:   return sendRaw(L"STANDBY\n");
        case Command::Modified:  return sendRaw(L"MODIFIED\n");
        case Command::WorkingSet: return sendRaw(L"WORKINGSET\n");
        case Command::Combined:  return sendRaw(L"COMBINED\n");
        case Command::FileCache: return sendRaw(L"FILECACHE\n");
        case Command::Defrag:    return sendRaw(L"DEFRAG\n");
        case Command::TrimAll:   return sendRaw(L"TRIMALL\n");
    }
    return false;
}

bool trimProcess(uint32_t pid) {
    wchar_t buf[32];
    StringCchPrintfW(buf, 32, L"TRIM:%lu\n", (unsigned long)pid);
    return sendRaw(buf);
}

bool launchHelper() {
    wchar_t path[MAX_PATH];
    DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if(len == 0 || len >= MAX_PATH) {
        s_lastError = len >= MAX_PATH ? "Module path too long" : "Failed to get module path";
        return false;
    }
    wchar_t* lastSlash = wcsrchr(path, L'\\');
    if(!lastSlash) {
        s_lastError = "Failed to locate helper";
        return false;
    }
    StringCchCopyW(lastSlash + 1, MAX_PATH - static_cast<DWORD>(lastSlash + 1 - path), L"RAMFluxHelper.exe");

    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.lpVerb = L"runas";
    sei.lpFile = path;
    sei.nShow = SW_HIDE;
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    if(!ShellExecuteExW(&sei)) {
        s_lastError = "Failed to launch helper";
        return false;
    }
    if(!sei.hProcess) {
        s_lastError = "Helper launch cancelled (UAC denied?)";
        return false;
    }
    CloseHandle(sei.hProcess);
    for(int retry = 0; retry < 20; ++retry) {
        if(isHelperRunning()) return true;
        Sleep(250);
    }
    s_lastError = "Helper started but mutex not found";
    return false;
}

} // namespace RAMFlux::Helper
