// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#pragma once
#include <string>
#include <vector>
#include <windows.h>
namespace RAMFlux::ProcessUtils {
inline bool verifyProcessName(HANDLE hProcess, const std::wstring& expectedName) {
    std::vector<wchar_t> name(32768);
    DWORD size = static_cast<DWORD>(name.size());
    if(!QueryFullProcessImageNameW(hProcess, 0, name.data(), &size))
        return false;
    std::wstring fullPath(name.data());
    auto pos = fullPath.find_last_of(L"\\/");
    std::wstring exeName = (pos != std::wstring::npos) ? fullPath.substr(pos + 1) : fullPath;
    return _wcsicmp(exeName.c_str(), expectedName.c_str()) == 0;
}
inline bool verifyProcessById(uint32_t pid, const std::wstring& expectedName) {
    if(pid <= 4) return false;
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if(!h) return false;
    bool ok = verifyProcessName(h, expectedName);
    CloseHandle(h);
    return ok;
}
inline bool isKnownCriticalProcess(const std::wstring& processName) {
    if(processName.empty()) return false;
    static const wchar_t* const crit[] = {
        L"lsass.exe", L"csrss.exe", L"winlogon.exe", L"services.exe",
        L"smss.exe", L"wininit.exe", L"svchost.exe", L"lsaiso.exe",
        L"lsm.exe", L"spoolsv.exe", L"audiodg.exe", L"dwm.exe",
        L"fontdrvhost.exe", L"explorer.exe", L"System", L"Registry",
        L"Memory Compression", L"MemCompression.exe",
    };
    for(const wchar_t* c : crit) {
        if(_wcsicmp(processName.c_str(), c) == 0) return true;
    }
    return false;
}
} // namespace RAMFlux::ProcessUtils