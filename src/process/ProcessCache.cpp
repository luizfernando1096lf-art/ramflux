// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "ProcessCache.h"
#include "shared/Constants.h"
#include <windows.h>
#include <wtsapi32.h>
#include <tlhelp32.h>
#include <psapi.h>
#include "shared/ProcessUtils.h"
namespace RAMFlux::Process {
ProcessCache& ProcessCache::instance() {
    static ProcessCache cache;
    return cache;
}
static void wtsQuickScan(std::vector<ProcessEntry>& out) {
    PWTS_PROCESS_INFOW info = nullptr;
    DWORD count = 0;
    if(!WTSEnumerateProcessesW(WTS_CURRENT_SERVER_HANDLE, 0, 1, &info, &count) || !info)
        return;
    try {
        out.reserve(count);
        for(DWORD i = 0; i < count; ++i) {
            ProcessEntry e;
            e.pid = info[i].ProcessId;
            e.name = info[i].pProcessName ? info[i].pProcessName : L"";
            e.sessionId = info[i].SessionId;
            out.push_back(std::move(e));
        }
    } catch(...) {
        WTSFreeMemory(info);
        throw;
    }
    WTSFreeMemory(info);
}
static void toolhelpSupplement(std::vector<ProcessEntry>& entries) {
    HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if(hSnapshot == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe32;
    pe32.dwSize = sizeof(pe32);
    if(Process32FirstW(hSnapshot, &pe32)) {
        do {
            for(auto& e : entries) {
                if(e.pid == pe32.th32ProcessID) {
                    e.threadCount = pe32.cntThreads;
                    break;
                }
            }
        } while(Process32NextW(hSnapshot, &pe32));
    }
    CloseHandle(hSnapshot);
}
void ProcessCache::loadDetails(std::vector<ProcessEntry>& entries) {
    for(auto& e : entries) {
        HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, e.pid);
        if(!hProcess) continue;
        if(!ProcessUtils::verifyProcessName(hProcess, e.name)) { CloseHandle(hProcess); continue; }
        PROCESS_MEMORY_COUNTERS_EX pmc;
        pmc.cb = sizeof(pmc);
        if(GetProcessMemoryInfo(hProcess, reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&pmc), sizeof(pmc))) {
            e.workingSet = pmc.WorkingSetSize;
            e.privateUsage = pmc.PrivateUsage;
            e.peakWorkingSet = pmc.PeakWorkingSetSize;
            e.pageFileUsage = pmc.PagefileUsage;
            e.pageFaults = pmc.PageFaultCount;
        }
        if(e.workingSet > 100ULL * 1024 * 1024) {
            // Build address list via VirtualQueryEx, then query attributes
            std::vector<PSAPI_WORKING_SET_EX_INFORMATION> wsInfo;
            wsInfo.reserve(4096);
            SYSTEM_INFO si; GetSystemInfo(&si);
            uintptr_t addr = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
            uintptr_t maxAddr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);
            MEMORY_BASIC_INFORMATION mbi{};
            while(addr < maxAddr && wsInfo.size() < 4096) {
                if(VirtualQueryEx(hProcess, reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == 0) break;
                if(mbi.State == MEM_COMMIT) {
                    uintptr_t page = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
                    uintptr_t end = page + mbi.RegionSize;
                    for(; page < end && wsInfo.size() < 4096; page += si.dwPageSize) {
                        PSAPI_WORKING_SET_EX_INFORMATION ex{};
                        ex.VirtualAddress = reinterpret_cast<PVOID>(page);
                        wsInfo.push_back(ex);
                    }
                }
                uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
                if(next <= addr) break;
                addr = next;
            }
            DWORD pagesQueried = static_cast<DWORD>(wsInfo.size());
            if(pagesQueried > 0 && QueryWorkingSetEx(hProcess, wsInfo.data(), static_cast<DWORD>(wsInfo.size() * sizeof(PSAPI_WORKING_SET_EX_INFORMATION)))) {
                uint64_t sharedPresent = 0;
                for(DWORD i = 0; i < pagesQueried; ++i) {
                    if(wsInfo[i].VirtualAttributes.Valid && wsInfo[i].VirtualAttributes.Shared)
                        sharedPresent++;
                }
                e.totalSnapshotPages = pagesQueried;
                if(!e.wsSnapshot.empty()) {
                    std::sort(e.wsSnapshot.begin(), e.wsSnapshot.end());
                    uint64_t commonShared = 0;
                    for(DWORD i = 0; i < pagesQueried; ++i) {
                        if(wsInfo[i].VirtualAttributes.Valid && wsInfo[i].VirtualAttributes.Shared) {
                            if(std::binary_search(e.wsSnapshot.begin(), e.wsSnapshot.end(),
                                reinterpret_cast<uintptr_t>(wsInfo[i].VirtualAddress)))
                                commonShared++;
                        }
                    }
                    e.coldPageBytes = commonShared * si.dwPageSize;
                }
                e.wsSnapshot.clear();
                e.wsSnapshot.reserve(pagesQueried);
                for(DWORD i = 0; i < pagesQueried; ++i) {
                    if(wsInfo[i].VirtualAttributes.Valid && wsInfo[i].VirtualAttributes.Shared)
                        e.wsSnapshot.push_back(reinterpret_cast<uintptr_t>(wsInfo[i].VirtualAddress));
                }
            }
        } else {
            e.coldPageBytes = 0;
            e.wsSnapshot.clear();
            e.totalSnapshotPages = 0;
        }
        CloseHandle(hProcess);
    }
}
void ProcessCache::update() {
    std::vector<ProcessEntry> fresh;
    wtsQuickScan(fresh);
    toolhelpSupplement(fresh);
    bool fullDetail = (++m_detailCounter % DETAIL_INTERVAL == 0);
    std::lock_guard<std::mutex> lock(m_mutex);
    auto now = std::chrono::steady_clock::now();
    // Merge previous state first (so wsSnapshot/cold data feed loadDetails),
    // rejecting PID reuse where the process name changed.
    for(auto& e : fresh) {
        const ProcessEntry* old = nullptr;
        for(const auto& prev : m_entries) {
            if(prev.pid == e.pid) {
                if(_wcsicmp(prev.name.c_str(), e.name.c_str()) == 0) old = &prev;
                break;
            }
        }
        if(!old) {
            // First sighting: age from now; a zero timestamp must not look idle since boot.
            e.lastWsChangeTime = now;
            continue;
        }
        e.prevWorkingSet = old->workingSet;
        e.lastWsChangeTime = old->lastWsChangeTime;
        if(e.lastWsChangeTime.time_since_epoch().count() <= 0) e.lastWsChangeTime = now;
        if(!fullDetail) {
            e.workingSet = old->workingSet;
            e.privateUsage = old->privateUsage;
            e.peakWorkingSet = old->peakWorkingSet;
            e.pageFileUsage = old->pageFileUsage;
            e.pageFaults = old->pageFaults;
            e.coldPageBytes = old->coldPageBytes;
            e.totalSnapshotPages = old->totalSnapshotPages;
        }
        // Preserve previous shared-page snapshot for the cold-page diff in loadDetails.
        e.wsSnapshot = old->wsSnapshot;
    }
    if(fullDetail) loadDetails(fresh);
    // Activity must be computed AFTER loadDetails refreshes workingSet.
    for(auto& e : fresh) {
        int64_t delta = static_cast<int64_t>(e.workingSet) - static_cast<int64_t>(e.prevWorkingSet);
        e.wsDelta = delta > 0 ? static_cast<uint64_t>(delta) : 0;
        if(e.wsDelta >= Constants::WS_AGE_ACTIVITY_THRESHOLD_BYTES) {
            e.lastWsChangeTime = now;
        }
    }
    m_entries = std::move(fresh);
    rebuildSessions();
}
void ProcessCache::refreshAll() {
    m_detailCounter = DETAIL_INTERVAL - 1;
    update();
}
void ProcessCache::rebuildSessions() {
    m_sessions.clear();
    for(const auto& e : m_entries) {
        auto it = std::find_if(m_sessions.begin(), m_sessions.end(),
            [sid = e.sessionId](const SessionInfo& s) { return s.sessionId == sid; });
        if(it == m_sessions.end()) {
            SessionInfo si;
            si.sessionId = e.sessionId;
            si.processes.push_back(e);
            si.totalMemory = e.workingSet;
            m_sessions.push_back(std::move(si));
        } else {
            it->processes.push_back(e);
            it->totalMemory += e.workingSet;
        }
    }
}
std::vector<ProcessEntry> ProcessCache::processes() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_entries;
}
std::vector<SessionInfo> ProcessCache::sessions() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_sessions;
}
int ProcessCache::processCount() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return static_cast<int>(m_entries.size());
}
bool ProcessCache::findByName(const std::wstring& name, ProcessEntry& out) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    for(const auto& e : m_entries) {
        if(_wcsicmp(e.name.c_str(), name.c_str()) == 0) {
            out = e;
            return true;
        }
    }
    return false;
}
uint64_t ProcessCache::getWorkingSet(uint32_t pid) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    for(const auto& e : m_entries) {
        if(e.pid == pid) return e.workingSet;
    }
    return 0;
}
} // namespace RAMFlux::Process
