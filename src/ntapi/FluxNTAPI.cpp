// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include <windows.h>
#include "FluxNTAPI.h"
#include "shared/Constants.h"
#include <tlhelp32.h>
#include <psapi.h>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <deque>
#include <memory>
#include <unordered_map>
#include <iostream>
#include <cmath>
#include <winternl.h>
#include <dxgi.h>
#include <dxgi1_3.h>
#include "process/ProcessCache.h"
#include "shared/ProcessUtils.h"
#include "shared/StartupMarker.h"
namespace RAMFlux::NtApi {
// MIB structs for IP Helper API (MinGW compat)
#pragma pack(push, 1)
struct MibTcpRowOwnerPid {    DWORD state;    DWORD localAddr;    DWORD localPort;    DWORD remoteAddr;    DWORD remotePort;    DWORD owningPid; };
struct MibTcpTableOwnerPid {    DWORD numEntries;    MibTcpRowOwnerPid table[1]; };
struct MibUdpRowOwnerPid {    DWORD localAddr;    DWORD localPort;    DWORD owningPid; };
struct MibUdpTableOwnerPid {    DWORD numEntries;    MibUdpRowOwnerPid table[1]; };
#pragma pack(pop)
// NT System Information Classes
inline constexpr DWORD SystemPageFileInformation = 0x12;
inline constexpr DWORD SystemMemoryListInformation = 0x50;
// 0x15 is SystemFileCacheInformation (q: SYSTEM_FILECACHE_INFORMATION, 64 bytes on x64)
inline constexpr DWORD SystemFileCacheInformationClass = 0x15;
inline constexpr DWORD SystemFileCacheInformationExClass = 0x51;
inline constexpr DWORD SystemCacheInformation = 0x15;
// 0x42 is SystemBigPoolInformation (returns SYSTEM_BIGPOOL_INFORMATION table), NOT paged pool.
// SystemPagedPoolInformation (0x0E) is not implemented on Windows 10/11 x64.
inline constexpr DWORD SystemPagedPoolInformation = 0x0E;
// NOTE: there is no SystemMemoryCompressionInformation class in SYSTEM_INFORMATION_CLASS.
// 0x54 is SystemVerifierCancellationInformation; compression tuning APIs below therefore
// report "unsupported" instead of issuing an invalid query.
// NT Process Information Classes
inline constexpr DWORD ProcessPagePriority = 0x27;
inline constexpr DWORD ProcessIoPriority = 0x21;
// Memory List Commands (SYSTEM_MEMORY_LIST_COMMAND for SystemMemoryListInformation)
inline constexpr DWORD MemoryListCaptureAccessedBits = 0x00;
inline constexpr DWORD MemoryListCaptureAndReset = 0x01;
inline constexpr DWORD MemoryListWorkingSet = 0x02;   // EmptyWorkingSets
inline constexpr DWORD MemoryListModified = 0x03;     // FlushModifiedList
inline constexpr DWORD MemoryListStandby = 0x04;      // PurgeStandbyList
inline constexpr DWORD MemoryListLowPriorityStandby = 0x05;
using NtSetInfoFn = LONG(NTAPI*)(DWORD, PVOID, ULONG);
using NtQueryInfoFn = LONG(NTAPI*)(DWORD, PVOID, ULONG, PULONG);
using NtQueryInfoProcessFn = LONG(NTAPI*)(HANDLE, DWORD, PVOID, ULONG, PULONG);
using NtSetInfoProcessFn = LONG(NTAPI*)(HANDLE, DWORD, PVOID, ULONG);
using NtSuspendResumeFn = LONG(NTAPI*)(HANDLE);
static NtSetInfoFn s_NtSetSystemInformation = nullptr;
static NtQueryInfoFn s_NtQuerySystemInformation = nullptr;
static NtQueryInfoProcessFn s_NtQueryInformationProcess = nullptr;
static NtSetInfoProcessFn s_NtSetInformationProcess = nullptr;
static NtSuspendResumeFn s_NtSuspendProcess = nullptr;
static NtSuspendResumeFn s_NtResumeProcess = nullptr;
static std::atomic<bool> s_ntdllCached{false};
static std::once_flag s_ntdllInitFlag;
static bool cacheNtDll() {
    std::call_once(s_ntdllInitFlag, []() {
        HMODULE hNtDll = GetModuleHandleW(L"ntdll.dll");
        if(hNtDll) {
            s_NtSetSystemInformation = (NtSetInfoFn)GetProcAddress(hNtDll, "NtSetSystemInformation");
            s_NtQuerySystemInformation = (NtQueryInfoFn)GetProcAddress(hNtDll, "NtQuerySystemInformation");
            s_NtQueryInformationProcess = (NtQueryInfoProcessFn)GetProcAddress(hNtDll, "NtQueryInformationProcess");
            s_NtSetInformationProcess = (NtSetInfoProcessFn)GetProcAddress(hNtDll, "NtSetInformationProcess");
            s_NtSuspendProcess = (NtSuspendResumeFn)GetProcAddress(hNtDll, "NtSuspendProcess");
            s_NtResumeProcess = (NtSuspendResumeFn)GetProcAddress(hNtDll, "NtResumeProcess");
        }
        s_ntdllCached.store(true, std::memory_order_release);
    });
    return s_NtSetSystemInformation && s_NtQuerySystemInformation && s_NtQueryInformationProcess && s_NtSetInformationProcess;
}
PowerStatus getPowerStatus() {    PowerStatus ps;    SYSTEM_POWER_STATUS sps{};
    if(GetSystemPowerStatus(&sps)) {        ps.onAC = (sps.ACLineStatus == 1);        ps.batteryPercent = sps.BatteryLifePercent > 100 ? 100 : sps.BatteryLifePercent;        ps.batteryLifeSeconds = sps.BatteryLifeTime;        ps.charging = (sps.BatteryFlag & 8) != 0;    }
    return ps; }
bool enablePrivilege(const wchar_t* privilegeName) {
    HANDLE hToken;
    if(!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken))
        return false;
    LUID luid;
    if(!LookupPrivilegeValueW(nullptr, privilegeName, &luid)) { CloseHandle(hToken); return false; }
    TOKEN_PRIVILEGES tp;
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Luid = luid;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    BOOL ok = AdjustTokenPrivileges(hToken, FALSE, &tp, sizeof(tp), nullptr, nullptr);
    DWORD err = GetLastError();
    CloseHandle(hToken);
    return ok && err == ERROR_SUCCESS;
}
bool disablePrivilege(const wchar_t* privilegeName) {
    HANDLE hToken;
    if(!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken))
        return false;
    LUID luid;
    if(!LookupPrivilegeValueW(nullptr, privilegeName, &luid)) { CloseHandle(hToken); return false; }
    TOKEN_PRIVILEGES tp;
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Luid = luid;
    tp.Privileges[0].Attributes = 0x0;
    BOOL ok = AdjustTokenPrivileges(hToken, FALSE, &tp, sizeof(tp), nullptr, nullptr);
    DWORD err = GetLastError();
    CloseHandle(hToken);
    return ok && err == ERROR_SUCCESS;
}
bool isPrivilegeEnabled(const wchar_t* privilegeName) {
    HANDLE hToken;
    if(!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken))
        return false;
    LUID luid;
    if(!LookupPrivilegeValueW(nullptr, privilegeName, &luid)) { CloseHandle(hToken); return false; }
    PRIVILEGE_SET ps{};
    ps.Control = PRIVILEGE_SET_ALL_NECESSARY;
    ps.PrivilegeCount = 1;
    ps.Privilege[0].Luid = luid;
    ps.Privilege[0].Attributes = SE_PRIVILEGE_ENABLED;
    BOOL enabled = FALSE;
    BOOL ok = PrivilegeCheck(hToken, &ps, &enabled);
    CloseHandle(hToken);
    return ok && enabled;
}
bool clearStandbyList() {
if(!cacheNtDll())
return false;
    // SystemMemoryListInformation / SystemMemoryCompressionInformation /
    // SystemFileCacheInformation are guarded by SeProfileSingleProcessPrivilege
    // (SeLockMemoryPrivilege is NOT granted by default and was the wrong one).
    ScopedPrivilege profilePriv(SE_PROF_SINGLE_PROCESS_NAME);
    struct { DWORD ListCommand; } cmd;    cmd.ListCommand = MemoryListStandby;
    return s_NtSetSystemInformation(SystemMemoryListInformation, &cmd, sizeof(cmd)) == 0;
}
bool clearModifiedPageList() {
if(!cacheNtDll())
return false;
    // SystemMemoryListInformation / SystemMemoryCompressionInformation /
    // SystemFileCacheInformation are guarded by SeProfileSingleProcessPrivilege
    // (SeLockMemoryPrivilege is NOT granted by default and was the wrong one).
    ScopedPrivilege profilePriv(SE_PROF_SINGLE_PROCESS_NAME);
    struct { DWORD ListCommand; } cmd;    cmd.ListCommand = MemoryListModified;
    LONG status = s_NtSetSystemInformation(SystemMemoryListInformation, &cmd, sizeof(cmd));
    return status == 0;
}
bool clearWorkingSet() {
if(!cacheNtDll())
return false;
    // SystemMemoryListInformation / SystemMemoryCompressionInformation /
    // SystemFileCacheInformation are guarded by SeProfileSingleProcessPrivilege
    // (SeLockMemoryPrivilege is NOT granted by default and was the wrong one).
    ScopedPrivilege profilePriv(SE_PROF_SINGLE_PROCESS_NAME);
    struct { DWORD ListCommand; } cmd;    cmd.ListCommand = MemoryListWorkingSet;
    LONG status = s_NtSetSystemInformation(SystemMemoryListInformation, &cmd, sizeof(cmd));
    return status == 0;
}
bool clearCombinedPageList() {
    // Combined = flush modified pages (3) followed by purge standby (4).
    if(!clearModifiedPageList()) return false;
    return clearStandbyList();
}
// SYSTEM_FILECACHE_INFORMATION (64 bytes on x64)
struct SystemFileCacheInfo {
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
static_assert(sizeof(SystemFileCacheInfo) == 64, "SYSTEM_FILECACHE_INFORMATION size mismatch");
bool setProcessPriority(uint32_t pid, uint32_t priorityClass) {    HANDLE hProcess = OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid);
    if(!hProcess) return false;
    BOOL ok = SetPriorityClass(hProcess, priorityClass);    CloseHandle(hProcess);
    return ok != FALSE;
}
uint32_t getProcessPriority(uint32_t pid) {    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess) return 0;
    uint32_t pc = GetPriorityClass(hProcess);    CloseHandle(hProcess);
    return pc;
}
bool setProcessIoPriority(HANDLE hProcess, uint32_t priority) {
    if(!hProcess || !cacheNtDll() || !s_NtSetInformationProcess) return false;
    return s_NtSetInformationProcess(hProcess, ProcessIoPriority, &priority, sizeof(priority)) == 0;
}
bool setProcessIoPriority(uint32_t pid, uint32_t priority) {    HANDLE hProcess = OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid);
    if(!hProcess) return false;
    bool ok = setProcessIoPriority(hProcess, priority);
    CloseHandle(hProcess);
    return ok;
}
int getProcessIoPriority(uint32_t pid) {
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess) return -1;
    int priority = 0;
    ULONG retLen = 0;
    LONG status = (cacheNtDll() && s_NtQueryInformationProcess)
        ? s_NtQueryInformationProcess(hProcess, ProcessIoPriority, &priority, sizeof(priority), &retLen)
        : -1;
    CloseHandle(hProcess);
    return status == 0 ? priority : -1;
}
bool clearSystemFileCache() {
if(!cacheNtDll())
return false;
    // Requires SeIncreaseQuotaPrivilege + SeProfileSingleProcessPrivilege.
    ScopedPrivilege profilePriv(SE_PROF_SINGLE_PROCESS_NAME);
    ScopedPrivilege quotaPriv(SE_INCREASE_QUOTA_NAME);
    SystemFileCacheInfo info{};
    info.MinimumWorkingSet = static_cast<SIZE_T>(-1);
    info.MaximumWorkingSet = static_cast<SIZE_T>(-1);
    LONG status = s_NtSetSystemInformation(SystemFileCacheInformationClass, &info, sizeof(info));
    return status == 0;
}
static bool queryMemoryListFields(uint64_t* fields, int maxFields) {
    if(!cacheNtDll()) return false;
    std::vector<uint8_t> buffer(512);
    ULONG returnLen = 0;
    if(s_NtQuerySystemInformation(SystemMemoryListInformation, buffer.data(), static_cast<ULONG>(buffer.size()), &returnLen) != 0)
return false;
    int count = std::min(maxFields, static_cast<int>(returnLen / sizeof(uint64_t)));
    for(int i = 0; i < count; i++) {        fields[i] = reinterpret_cast<uint64_t*>(buffer.data())[i];    }
return true;
}
uint64_t getStandbyMemorySize() {
    uint64_t fields[32]{};
    if(!queryMemoryListFields(fields, 32))
        return 0;
    SYSTEM_INFO sysInfo;    GetSystemInfo(&sysInfo);
    uint64_t standby = 0;
    for(int i = 5; i <= 12; ++i) standby += fields[i];
    return standby * sysInfo.dwPageSize;
}
static uint64_t getCompressionProcessMetric(bool usePrivate) {
    uint64_t total = 0;
    static const wchar_t* const names[] = { L"Memory Compression", L"Memory Compression.exe", L"MemCompression.exe" };
    for(const wchar_t* n : names) {
        Process::ProcessEntry e;
        if(Process::ProcessCache::instance().findByName(n, e))
            total += usePrivate ? e.privateUsage : e.workingSet;
    }
    return total;
}
uint64_t getCompressedMemorySize() {
    return getCompressionProcessMetric(false);
}
uint64_t getCompressionTotalData() {
    return getCompressionProcessMetric(true);
}
double getCompressionRatio() {    uint64_t compressed = getCompressedMemorySize();
uint64_t totalData = getCompressionTotalData();
    if(compressed == 0 || totalData == 0)
return 0.0;
    return static_cast<double>(totalData) / compressed;
}
uint64_t getTotalModifiedMemory() {
    uint64_t fields[32]{};
    if(!queryMemoryListFields(fields, 32))
        return 0;
    SYSTEM_INFO sysInfo;    GetSystemInfo(&sysInfo);
    return (fields[2] + fields[3]) * sysInfo.dwPageSize;
}
uint64_t getWorkingSetSize(uint32_t processId) {    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, processId);
    if(!hProcess) {
        ScopedPrivilege _priv(SE_DEBUG_NAME);
        hProcess = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, processId);
    }
    if(!hProcess)
return 0;    PROCESS_MEMORY_COUNTERS pmc;
pmc.cb = sizeof(pmc);
uint64_t ws = 0;
    if(GetProcessMemoryInfo(hProcess, &pmc, sizeof(pmc))) {        ws = pmc.WorkingSetSize;    }    CloseHandle(hProcess);
    return ws;
}
uint64_t getPrivateWorkingSet(uint32_t processId) {
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, processId);
    if(!hProcess) {
        ScopedPrivilege _priv(SE_DEBUG_NAME);
        hProcess = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, processId);
    }
    if(!hProcess) return 0;
    PROCESS_MEMORY_COUNTERS_EX pmc;
    pmc.cb = sizeof(pmc);
    uint64_t priv = 0;
    if(GetProcessMemoryInfo(hProcess, (PPROCESS_MEMORY_COUNTERS)&pmc, sizeof(pmc))) {
        priv = pmc.PrivateUsage;
    }
    CloseHandle(hProcess);
    return priv;
}
static bool isCriticalSystemProcess(uint32_t pid);
bool trimProcessWorkingSet(uint32_t processId) {
    if(isCriticalSystemProcess(processId)) return false;
    HANDLE hProcess = OpenProcess(PROCESS_SET_QUOTA | PROCESS_QUERY_INFORMATION, FALSE, processId);
    if(!hProcess) {
        ScopedPrivilege _priv(SE_DEBUG_NAME);
        hProcess = OpenProcess(PROCESS_SET_QUOTA | PROCESS_QUERY_INFORMATION, FALSE, processId);
    }
    if(!hProcess)
return false;
    BOOL result = SetProcessWorkingSetSize(hProcess, (SIZE_T)-1, (SIZE_T)-1);
    CloseHandle(hProcess);
    return result != FALSE;
}
int getProcessMemoryPriority(uint32_t pid) {
    if(pid <= 4) return -1;
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess) {
        ScopedPrivilege _priv(SE_DEBUG_NAME);
        hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    }
    if(!hProcess) return -1;
    MEMORY_PRIORITY_INFORMATION info{};
    const BOOL ok = GetProcessInformation(hProcess, ProcessMemoryPriority, &info, sizeof(info));
    CloseHandle(hProcess);
    if(!ok) return -1;
    if(info.MemoryPriority < MEMORY_PRIORITY_VERY_LOW || info.MemoryPriority > MEMORY_PRIORITY_NORMAL)
        return -1;
    return static_cast<int>(info.MemoryPriority);
}
bool setProcessMemoryPriority(uint32_t pid, uint32_t priority) {
    if(pid <= 4) return false;
    if(priority < MEMORY_PRIORITY_VERY_LOW || priority > MEMORY_PRIORITY_NORMAL) return false;
    HANDLE hProcess = OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid);
    if(!hProcess) {
        ScopedPrivilege _priv(SE_DEBUG_NAME);
        hProcess = OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid);
    }
    if(!hProcess) return false;
    MEMORY_PRIORITY_INFORMATION info{};
    info.MemoryPriority = priority;
    const BOOL ok = SetProcessInformation(hProcess, ProcessMemoryPriority, &info, sizeof(info));
    CloseHandle(hProcess);
    return ok != FALSE;
}
bool trimColdProcess(uint32_t pid) {
    if(pid <= 4 || isCriticalSystemProcess(pid)) return false;
    const int original = getProcessMemoryPriority(pid);
    bool priorityChanged = false;
    if(original >= MEMORY_PRIORITY_VERY_LOW && original <= MEMORY_PRIORITY_NORMAL) {
        priorityChanged = setProcessMemoryPriority(pid, MEMORY_PRIORITY_VERY_LOW);
    }
    const bool trimmed = trimProcessWorkingSet(pid);
    if(priorityChanged) setProcessMemoryPriority(pid, static_cast<uint32_t>(original));
    return trimmed;
}
bool trimAllProcesses() {
    ScopedPrivilege _priv(SE_DEBUG_NAME);
    auto entries = Process::ProcessCache::instance().processes();
    for(const auto& e : entries) {
        if(e.pid <= 4 || e.pid == GetCurrentProcessId()) continue;
        trimProcessWorkingSet(e.pid);
    }
    return true;
}
namespace {
std::unordered_map<uint32_t, uint64_t> s_processStandbyCache;
std::mutex s_standbyCacheMtx;
}
void setProcessStandbyCache(const std::unordered_map<uint32_t, uint64_t>& cache) {
    std::lock_guard<std::mutex> lock(s_standbyCacheMtx);
    s_processStandbyCache = cache;
}
uint64_t getProcessStandbyMemory(uint32_t processId) {
    std::lock_guard<std::mutex> lock(s_standbyCacheMtx);
    auto it = s_processStandbyCache.find(processId);
    return (it != s_processStandbyCache.end()) ? it->second : 0;
}
uint64_t getProcessPageTableUsage(uint32_t processId) {    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, processId);
    if(!hProcess) {
        ScopedPrivilege _priv(SE_DEBUG_NAME);
        hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, processId);
    }
    if(!hProcess)
return 0;    PROCESS_MEMORY_COUNTERS_EX pmc;
pmc.cb = sizeof(pmc);
uint64_t ptUsage = 0;
    if(GetProcessMemoryInfo(hProcess, reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&pmc), sizeof(pmc))) {        ptUsage = pmc.PagefileUsage > pmc.PrivateUsage ? pmc.PagefileUsage - pmc.PrivateUsage : 0;    }    CloseHandle(hProcess);
    return ptUsage;
}
PhysicalMemoryBreakdown getPhysicalMemoryBreakdown() {    PhysicalMemoryBreakdown b;    SYSTEM_INFO si;    GetSystemInfo(&si);    b.pageSize = si.dwPageSize;
    uint64_t fields[32]{};
    if(queryMemoryListFields(fields, 32)) {
        b.zeroPages = fields[0];
        b.freePages = fields[1];
        b.modifiedPages = fields[2];
        b.modifiedNoWritePages = fields[3];
        b.badPages = fields[4];
        uint64_t standby = 0;
        for(int i = 5; i <= 12; ++i) standby += fields[i];
        b.standbyPages = standby;
    }
    MEMORYSTATUSEX msx{};    msx.dwLength = sizeof(msx);
    if(GlobalMemoryStatusEx(&msx)) {
        b.totalPages = msx.ullTotalPhys / b.pageSize;
        uint64_t accounted = b.standbyPages + b.modifiedPages + b.modifiedNoWritePages
            + b.zeroPages + b.freePages + b.badPages;
        if(b.totalPages > accounted) b.activePages = b.totalPages - accounted;
    }
    return b; }
uint32_t getProcessHandleCount(uint32_t pid) {    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess) return 0;
    DWORD count = 0;
    if(!GetProcessHandleCount(hProcess, &count)) count = 0;    CloseHandle(hProcess);
    return count; }
ProcessIoStats getProcessIoStats(uint32_t pid) {    ProcessIoStats stats;    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess) return stats;    IO_COUNTERS io{};
    if(GetProcessIoCounters(hProcess, &io)) {        stats.readOps = io.ReadOperationCount;        stats.writeOps = io.WriteOperationCount;        stats.otherOps = io.OtherOperationCount;        stats.readBytes = io.ReadTransferCount;        stats.writeBytes = io.WriteTransferCount;        stats.otherBytes = io.OtherTransferCount;    }    CloseHandle(hProcess);
    return stats; }
uint64_t getProcessCreationTime(uint32_t pid) {    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess) return 0;    FILETIME create{}, exit{}, kernel{}, user{};
    if(!GetProcessTimes(hProcess, &create, &exit, &kernel, &user)) { CloseHandle(hProcess); return 0; }    CloseHandle(hProcess);
    return (static_cast<uint64_t>(create.dwHighDateTime) << 32) | create.dwLowDateTime; }
NumaInfo getNumaInfo() {
    NumaInfo info;
    ULONG highest = 0;
    if(GetNumaHighestNodeNumber(&highest)) {
        info.highestNode = static_cast<uint32_t>(highest);
    }
    for(ULONG node = 0; node <= highest; ++node) {
        ULONGLONG available = 0;
        if(GetNumaAvailableMemoryNodeEx(node, &available)) {
            info.availableMemoryPerNode.push_back(available);
        }
    }
    return info;
}
bool setProcessPagePriority(HANDLE hProcess, int priority) {
    using NtSetInfoProcessFn = LONG(NTAPI*)(HANDLE, DWORD, PVOID, ULONG);
    auto s_NtSetInformationProcess = (NtSetInfoProcessFn)
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtSetInformationProcess");
    return s_NtSetInformationProcess && (s_NtSetInformationProcess(hProcess, ProcessPagePriority, &priority, sizeof(priority)) == 0);
}
bool setProcessPagePriority(uint32_t pid, int priority) {
    HANDLE hProcess = OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid);
    if(!hProcess) return false;
    using NtSetInfoProcessFn = LONG(NTAPI*)(HANDLE, DWORD, PVOID, ULONG);
    auto s_NtSetInformationProcess = (NtSetInfoProcessFn)
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtSetInformationProcess");
    BOOL ok = FALSE;
    if(s_NtSetInformationProcess) {
        ok = (s_NtSetInformationProcess(hProcess, ProcessPagePriority, &priority, sizeof(priority)) == 0);
    }
    CloseHandle(hProcess);
    return ok != FALSE;
}
int getProcessPagePriority(uint32_t pid) {
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess) return -1;
    using NtQueryInfoProcessFn = LONG(NTAPI*)(HANDLE, DWORD, PVOID, ULONG, PULONG);
    auto s_NtQueryInformationProcess = (NtQueryInfoProcessFn)
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess");
    int priority = -1;
    if(s_NtQueryInformationProcess) {
        ULONG retLen = 0;
        if(s_NtQueryInformationProcess(hProcess, ProcessPagePriority, &priority, sizeof(priority), &retLen) != 0) {
            priority = -1;
        }
    }
    CloseHandle(hProcess);
    return priority;
}
double getDiskQueueLength() {
    auto hDevice = CreateFileW(L"\\\\.\\PhysicalDrive0", GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if(hDevice == INVALID_HANDLE_VALUE) return 0.0;
    DISK_PERFORMANCE dp{};
    DWORD bytes = 0;
    double queueLength = 0.0;
    if(DeviceIoControl(hDevice, IOCTL_DISK_PERFORMANCE, nullptr, 0, &dp, sizeof(dp), &bytes, nullptr)) {
        static std::atomic<uint64_t> s_lastTime{0};
        static std::atomic<uint64_t> s_lastTransferCount{0};
        uint64_t now = GetTickCount64();
        uint64_t prevTime = s_lastTime.load(std::memory_order_acquire);
        uint64_t tc = static_cast<uint64_t>(dp.ReadCount) + dp.WriteCount;
        uint64_t lastTransferCount = s_lastTransferCount.load(std::memory_order_acquire);
        if(prevTime > 0) {
            double dt = static_cast<double>(now - prevTime) / 1000.0;
            if(dt > 0.0) {
                if(tc >= lastTransferCount) {
                    queueLength = static_cast<double>(tc - lastTransferCount) / dt;
                } else {
                    queueLength = 0.0;
                }
            }
        }
        s_lastTime.store(now, std::memory_order_release);
        s_lastTransferCount.store(tc, std::memory_order_release);
    }
    CloseHandle(hDevice);
    return queueLength;
}
bool isFullScreenAppActive() {    HWND fg = GetForegroundWindow();
    if(!fg) return false;
    wchar_t cls[64];    if(!GetClassNameW(fg, cls, 64)) return false;
    if(wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0) return false;
    RECT wRect;    if(!GetWindowRect(fg, &wRect)) return false;
    HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    if(!mon) return false;
    MONITORINFO mi;    mi.cbSize = sizeof(mi);
    if(!GetMonitorInfoW(mon, &mi)) return false;
    int w = wRect.right - wRect.left;
    int h = wRect.bottom - wRect.top;
    int mw = mi.rcMonitor.right - mi.rcMonitor.left;
    int mh = mi.rcMonitor.bottom - mi.rcMonitor.top;
    return (w >= mw && h >= mh); }
SystemCacheInfo getSystemCacheInfo() {
    SystemCacheInfo info;
    if(!cacheNtDll()) return info;
    struct { SIZE_T CurrentSize; SIZE_T PeakSize; SIZE_T Faults; SIZE_T MinWS; SIZE_T MaxWS; SIZE_T Unused[7]; } buf{};
    ULONG retLen = 0;
    if(s_NtQuerySystemInformation(SystemCacheInformation, &buf, sizeof(buf), &retLen) == 0) {
        info.currentSize = buf.CurrentSize;
        info.peakSize = buf.PeakSize;
        info.faults = buf.Faults;
    }
    return info;
}
PagedPoolInfo getPagedPoolInfo() {
    PagedPoolInfo info;
    // SystemPagedPoolInformation (0x0E) is not implemented on Windows 10/11 x64;
    // 0x42 is SystemBigPoolInformation (a big-pool table, not paged pool stats),
    // so use the supported process/global performance API instead.
    PERFORMANCE_INFORMATION pi{};
    pi.cb = sizeof(pi);
    if(GetPerformanceInfo(&pi, sizeof(pi)) && pi.PageSize > 0) {
        // KernelPaged is the paged portion of kernel memory (closest supported metric).
        info.currentSize = static_cast<uint32_t>(pi.KernelPaged / pi.PageSize);
        info.peakSize = info.currentSize;
        info.limit = static_cast<uint32_t>((pi.KernelPaged + pi.KernelNonpaged) / pi.PageSize);
    }
    return info;
}
CompressionInfo getCompressionInfo() {
    CompressionInfo info;
    // Memory compression cannot be queried/toggled through NtQuery/SetSystemInformation
    // (no SystemMemoryCompressionInformation class exists). Report observed state
    // from the Memory Compression process instead of reading a wrong class.
    uint64_t compressed = getCompressedMemorySize();
    info.engineEnabled = (compressed > 0);
    info.compressThreshold = 0;
    info.swapfileCompression = 0;
    return info;
}
bool setCompressionEnabled(bool /*enabled*/) {
    // Unsupported: no documented/undocumented SYSTEM_INFORMATION_CLASS controls the
    // Windows 10/11 memory compression engine.
    return false;
}
bool setProcessAffinity(uint32_t pid, uint64_t affinityMask) {
    HANDLE hProcess = OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid);
    if(!hProcess) return false;
    BOOL ok = SetProcessAffinityMask(hProcess, static_cast<DWORD_PTR>(affinityMask));
    CloseHandle(hProcess);
    return ok != FALSE;
}
uint64_t getProcessAffinity(uint32_t pid) {
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess) return 0;
    DWORD_PTR procMask = 0, sysMask = 0;
    GetProcessAffinityMask(hProcess, &procMask, &sysMask);
    CloseHandle(hProcess);
    return static_cast<uint64_t>(procMask);
}
uint32_t getSystemCpuCount() {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return si.dwNumberOfProcessors;
}
bool isProcessRunning(uint32_t pid) {
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess) return false;
    DWORD exitCode = 0;
    BOOL ok = GetExitCodeProcess(hProcess, &exitCode);
    CloseHandle(hProcess);
    return ok && exitCode == STILL_ACTIVE;
}
uint32_t getProcessNumaNode(uint32_t pid) {
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess) {
        ScopedPrivilege _priv(SE_DEBUG_NAME);
        hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_QUERY_INFORMATION, FALSE, pid);
    }
    if(!hProcess) return UINT32_MAX;
    // Derive the NUMA node from the process affinity mask / group affinity via the
    // supported Win32 NUMA APIs (GetProcessInformation's ProcessProcessorNumber is
    // not a Win32 PROCESS_INFORMATION_CLASS).
    uint32_t node = UINT32_MAX;
    auto pickNode = [&](WORD group, DWORD_PTR mask) {
        for(uint32_t cpu = 0; cpu < sizeof(DWORD_PTR) * 8 && node == UINT32_MAX; ++cpu) {
            if((mask & (static_cast<DWORD_PTR>(1) << cpu)) == 0) continue;
            PROCESSOR_NUMBER procNum{};
            procNum.Group = group;
            procNum.Number = static_cast<UCHAR>(cpu);
            USHORT nodeNumber = 0;
            if(GetNumaProcessorNodeEx(&procNum, &nodeNumber)) {
                node = nodeNumber;
                break;
            }
        }
    };
    bool resolved = false;
    using GetProcessGroupAffinityFn = BOOL(WINAPI*)(HANDLE, PUSHORT, PGROUP_AFFINITY);
    static auto s_GetProcessGroupAffinity = (GetProcessGroupAffinityFn)GetProcAddress(
        GetModuleHandleW(L"kernel32.dll"), "GetProcessGroupAffinity");
    if(s_GetProcessGroupAffinity) {
        USHORT groupCount = 0;
        s_GetProcessGroupAffinity(hProcess, &groupCount, nullptr);
        if(groupCount > 0 && groupCount < 64) {
            std::vector<GROUP_AFFINITY> groups(groupCount);
            USHORT count = groupCount;
            if(s_GetProcessGroupAffinity(hProcess, &count, groups.data())) {
                for(USHORT i = 0; i < count && node == UINT32_MAX; ++i) {
                    pickNode(groups[i].Group, static_cast<DWORD_PTR>(groups[i].Mask));
                }
                resolved = (node != UINT32_MAX);
            }
        }
    }
    if(!resolved) {
        DWORD_PTR procMask = 0, sysMask = 0;
        if(GetProcessAffinityMask(hProcess, &procMask, &sysMask) && procMask != 0) {
            pickNode(0, procMask);
        }
    }
    CloseHandle(hProcess);
    return node;
}
uint32_t getNumaNodeForCpu(uint32_t cpuIndex) {
    PROCESSOR_NUMBER procNum{};
    procNum.Group = 0;
    procNum.Number = static_cast<UCHAR>(cpuIndex);
    procNum.Reserved = 0;
    USHORT nodeNumber = 0;
    if(GetNumaProcessorNodeEx(&procNum, &nodeNumber)) return nodeNumber;
    return UINT32_MAX;
}
uint64_t getNumaNodeCpuMask(uint32_t node, uint16_t& group) {
    group = 0;
    uint64_t mask = 0;
    ULONG highest = 0;
    if(!GetNumaHighestNodeNumber(&highest) || node > highest) return 0;
    WORD activeGroups = GetActiveProcessorGroupCount();
    // Pick the processor group that contributes the most CPUs to this NUMA node.
    uint16_t bestGroup = 0;
    DWORD bestCount = 0;
    for(WORD g = 0; g < activeGroups; ++g) {
        DWORD procsInGroup = GetActiveProcessorCount(g);
        DWORD cnt = 0;
        for(DWORD procIdx = 0; procIdx < procsInGroup; ++procIdx) {
            PROCESSOR_NUMBER procNum{};
            procNum.Group = g;
            procNum.Number = static_cast<UCHAR>(procIdx);
            USHORT nodeNumber = 0;
            if(GetNumaProcessorNodeEx(&procNum, &nodeNumber) && nodeNumber == node) cnt++;
        }
        if(cnt > bestCount) { bestCount = cnt; bestGroup = g; }
    }
    if(bestCount == 0) return 0;
    group = bestGroup;
    DWORD procsInGroup = GetActiveProcessorCount(bestGroup);
    for(DWORD procIdx = 0; procIdx < procsInGroup; ++procIdx) {
        PROCESSOR_NUMBER procNum{};
        procNum.Group = bestGroup;
        procNum.Number = static_cast<UCHAR>(procIdx);
        USHORT nodeNumber = 0;
        if(GetNumaProcessorNodeEx(&procNum, &nodeNumber) && nodeNumber == node && procIdx < 64)
            mask |= (1ULL << procIdx);
    }
    return mask;
}
bool setProcessNumaAffinityByNode(uint32_t pid, uint32_t node) {
    ULONG highest = 0;
    if(!GetNumaHighestNodeNumber(&highest)) return false;
    if(node > highest) return false;
    uint16_t group = 0;
    uint64_t mask = getNumaNodeCpuMask(node, group);
    if(mask == 0) return false;
    HANDLE hProcess = OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid);
    if(!hProcess) {
        ScopedPrivilege _priv(SE_DEBUG_NAME);
        hProcess = OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid);
    }
    if(!hProcess) return false;
    BOOL ok = FALSE;
    using SetGroupAffinityFn = BOOL(WINAPI*)(HANDLE, const GROUP_AFFINITY*, GROUP_AFFINITY*);
    static auto s_SetProcessGroupAffinity = (SetGroupAffinityFn)GetProcAddress(
        GetModuleHandleW(L"kernel32.dll"), "SetProcessGroupAffinity");
    if(s_SetProcessGroupAffinity && group > 0) {
        GROUP_AFFINITY ga{};
        ga.Mask = mask;
        ga.Group = group;
        ok = s_SetProcessGroupAffinity(hProcess, &ga, nullptr);
    } else {
        ok = SetProcessAffinityMask(hProcess, static_cast<DWORD_PTR>(mask));
    }
    CloseHandle(hProcess);
    return ok != FALSE;
}
uint32_t getBestNumaNodeForWorkload() {
    auto numaInfo = getNumaInfo();
    if(numaInfo.highestNode < 1) return 0;
    uint32_t bestNode = 0;
    uint64_t mostFree = 0;
    for(uint32_t i = 0; i <= numaInfo.highestNode; ++i) {
        uint64_t freeMem = 0;
        if(i < numaInfo.availableMemoryPerNode.size()) {
            freeMem = numaInfo.availableMemoryPerNode[i];
        }
        auto cachePressure = getCachePressure();
        if(cachePressure.l3Contended && cachePressure.processesSharingL3 > 4) {
            freeMem = freeMem / 2;
        }
        if(freeMem > mostFree) {
            mostFree = freeMem;
            bestNode = i;
        }
    }
    return bestNode;
}
bool pinProcessToBestNumaNode(uint32_t pid) {
    uint32_t bestNode = getBestNumaNodeForWorkload();
    return setProcessNumaAffinityByNode(pid, bestNode);
}
ProcessNumaInfo getPreferredNumaForProcess(uint32_t pid) {
    ProcessNumaInfo info;
    uint32_t node = getProcessNumaNode(pid);
    info.nodeNumber = node;
    auto numaInfo = getNumaInfo();
    if(node < numaInfo.availableMemoryPerNode.size()) {
        info.availableMb = numaInfo.availableMemoryPerNode[node] / (1024ULL * 1024);
    }
    uint64_t totalPerNode = 0;
    for(auto m : numaInfo.availableMemoryPerNode) totalPerNode += m;
    if(!numaInfo.availableMemoryPerNode.empty()) {
        info.totalMb = totalPerNode / numaInfo.availableMemoryPerNode.size() / (1024ULL * 1024);
    }
    return info;
}
SysMainState getSysMainServiceState() {
    SysMainState state{};
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if(!scm) return state;
    SC_HANDLE service = OpenServiceW(scm, L"SysMain", SERVICE_QUERY_STATUS | SERVICE_QUERY_CONFIG);
    if(!service) { CloseServiceHandle(scm); return state; }
    SERVICE_STATUS_PROCESS ssp{};
    DWORD needed = 0;
    if(QueryServiceStatusEx(service, SC_STATUS_PROCESS_INFO, (LPBYTE)&ssp, sizeof(ssp), &needed)) {
        state.running = (ssp.dwCurrentState == SERVICE_RUNNING);
        state.pid = ssp.dwProcessId;
    }
    LPQUERY_SERVICE_CONFIGW config = nullptr;
    needed = 0;
    QueryServiceConfigW(service, nullptr, 0, &needed);
    if(needed > 0) {
        config = (LPQUERY_SERVICE_CONFIGW)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, needed);
        if(config && QueryServiceConfigW(service, config, needed, &needed)) {
            state.startupType = config->dwStartType;
        }
        if(config) HeapFree(GetProcessHeap(), 0, config);
    }
    CloseServiceHandle(service);
    CloseServiceHandle(scm);
    return state;
}
bool setSysMainServiceEnabled(bool enabled) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if(!scm) return false;
    SC_HANDLE service = OpenServiceW(scm, L"SysMain", SERVICE_CHANGE_CONFIG | SERVICE_START | SERVICE_STOP);
    if(!service) { CloseServiceHandle(scm); return false; }
    bool ok = false;
    if(enabled) {
        SERVICE_STATUS ss{};
        StartServiceW(service, 0, nullptr);
        ok = QueryServiceStatus(service, &ss) && (ss.dwCurrentState == SERVICE_RUNNING);
    } else {
        SERVICE_STATUS ss{};
        ok = ControlService(service, SERVICE_CONTROL_STOP, &ss) != FALSE;
    }
    CloseServiceHandle(service);
    CloseServiceHandle(scm);
    return ok;
}
HardFaultPrediction getHardFaultPrediction() {
    HardFaultPrediction pred{};
    uint64_t fields[16]{};
    if(!queryMemoryListFields(fields, 16)) return pred;
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    uint64_t standbyPages = 0;
    for(int i = 5; i <= 12; ++i) standbyPages += fields[i];
    pred.standbyGB = (static_cast<double>(standbyPages) * si.dwPageSize) / (1024.0 * 1024 * 1024);
    pred.diskQueueLength = getDiskQueueLength();
    auto entries = Process::ProcessCache::instance().processes();
    uint64_t totalFaults = 0;
    int count = 0;
    for(const auto& e : entries) {
        if(e.pid > 4 && e.workingSet > 0 && e.pageFaults > 0) {
            totalFaults += e.pageFaults;
            count++;
        }
    }
    {
        static std::mutex s_hfMutex;
        std::lock_guard<std::mutex> lock(s_hfMutex);
        static uint64_t s_lastTotalFaults{0};
        static uint64_t s_lastTimeMs{0};
        uint64_t prev = s_lastTotalFaults;
        uint64_t nowMs = GetTickCount64();
        uint64_t prevTime = s_lastTimeMs;
        if(prevTime > 0 && nowMs > prevTime && totalFaults >= prev) {
            double dt = (nowMs - prevTime) / 1000.0;
            if(dt > 0.0) {
                pred.currentFaultsPerSec = static_cast<double>(totalFaults - prev) / dt;
                pred.trendSlope = pred.currentFaultsPerSec;
            }
        }
        s_lastTimeMs = nowMs;
        s_lastTotalFaults = totalFaults;
    }
    double score = 0.0;
    double hf = pred.currentFaultsPerSec;
    if(hf >= 500.0) score += 40.0;
    else if(hf >= 200.0) score += 30.0;
    else if(hf >= 100.0) score += 20.0;
    else if(hf >= 50.0) score += 10.0;
    if(pred.diskQueueLength >= 3.0) score += 25.0;
    else if(pred.diskQueueLength >= 2.0) score += 15.0;
    else if(pred.diskQueueLength >= 1.0) score += 8.0;
    if(pred.standbyGB < 0.5) score += 20.0;
    else if(pred.standbyGB < 1.0) score += 12.0;
    else if(pred.standbyGB < 2.0) score += 5.0;
    if(pred.trendSlope > 5.0) score += 15.0;
    else if(pred.trendSlope > 2.0) score += 8.0;
    pred.score = std::clamp(score, 0.0, 100.0);
    pred.warning = (pred.score >= 50.0);
    return pred;
}
namespace {
struct HardFaultHistory {
    std::deque<HardFaultSample> samples;
    std::mutex mtx;
    void addSample(double faults, double diskQ, double standbyGB, double wsGB) {
        std::lock_guard<std::mutex> lock(mtx);
        HardFaultSample s;
        s.time = std::chrono::steady_clock::now();
        s.faultsPerSec = faults;
        s.diskQueue = diskQ;
        s.standbyGB = standbyGB;
        s.workingSetGB = wsGB;
        samples.push_back(s);
        while(samples.size() > 30) samples.pop_front();
    }
    double trendSlopeLocked() {
        size_t n = samples.size();
        if(n < 6) return 0.0;
        double sumX = 0, sumY = 0, sumXY = 0, sumX2 = 0;
        for(size_t i = 0; i < n; ++i) {
            double x = static_cast<double>(i);
            double y = samples[i].faultsPerSec;
            sumX += x; sumY += y;
            sumXY += x * y; sumX2 += x * x;
        }
        double denominator = n * sumX2 - sumX * sumX;
        if(std::abs(denominator) < 1e-10) return 0.0;
        return (n * sumXY - sumX * sumY) / denominator;
    }
    double trendSlope() {
        std::lock_guard<std::mutex> lock(mtx);
        return trendSlopeLocked();
    }
    double predictFuture(int secondsAhead) {
        std::lock_guard<std::mutex> lock(mtx);
        double slope = trendSlopeLocked();
        if(samples.empty()) return 0.0;
        double latest = samples.back().faultsPerSec;
        return latest + slope * secondsAhead;
    }
    size_t size() {
        std::lock_guard<std::mutex> lock(mtx);
        return samples.size();
    }
    double recentAvg(size_t count) {
        std::lock_guard<std::mutex> lock(mtx);
        if(samples.empty()) return 0.0;
        size_t n = std::min(count, samples.size());
        double sum = 0;
        for(size_t i = samples.size() - n; i < samples.size(); ++i)
            sum += samples[i].faultsPerSec;
        return sum / n;
    }
};
HardFaultHistory& hfHistory() {
    static HardFaultHistory h;
    return h;
}
}
PredictiveHardFaultInfo getPredictiveHardFaultInfo() {
    PredictiveHardFaultInfo info{};
    auto pred = getHardFaultPrediction();
    auto& hist = hfHistory();
    auto entries = Process::ProcessCache::instance().processes();
    uint64_t totalFaults = 0;
    int count = 0;
    uint64_t totalWs = 0;
    for(const auto& e : entries) {
        if(e.pid > 4 && e.workingSet > 0 && e.pageFaults > 0) {
            totalFaults += e.pageFaults;
            totalWs += e.workingSet;
            count++;
        }
    }
    double faultsPerSec = 0.0;
    {
        static std::mutex s_pfMutex;
        std::lock_guard<std::mutex> lock(s_pfMutex);
        static uint64_t s_predTimeMs{0};
        static uint64_t s_predPrevFaults{0};
        uint64_t nowMsPf = GetTickCount64();
        uint64_t prevPf = s_predPrevFaults;
        uint64_t prevTimePf = s_predTimeMs;
        if(prevTimePf > 0 && nowMsPf > prevTimePf && totalFaults >= prevPf) {
            double dt = (nowMsPf - prevTimePf) / 1000.0;
            if(dt > 0.0) {
                faultsPerSec = static_cast<double>(totalFaults - prevPf) / dt;
            }
        }
        s_predTimeMs = nowMsPf;
        s_predPrevFaults = totalFaults;
    }
    double wsGB = static_cast<double>(totalWs) / (1024.0 * 1024 * 1024);
    hist.addSample(faultsPerSec, pred.diskQueueLength, pred.standbyGB, wsGB);
    info.currentScore = pred.score;
    info.trendSlope = hist.trendSlope();
    info.recentFaultsPerSec = hist.recentAvg(5);
    info.diskQueue = pred.diskQueueLength;
    info.standbyGB = pred.standbyGB;
    info.sampleCount = static_cast<int>(hist.size());
    double predicted30 = hist.predictFuture(30);
    info.predictedScore30s = std::clamp(predicted30 * 0.1 + info.currentScore * 0.5, 0.0, 100.0);
    info.confidence = std::min(1.0, static_cast<double>(hist.size()) / 15.0);
    if(predicted30 > 500.0 && info.trendSlope > 10.0) {
        double timeToThrash = (500.0 - faultsPerSec) / std::max(info.trendSlope, 0.1);
        info.estimatedTimeToThrashingSec = std::max(0.0, timeToThrash);
    }
    info.warning = (info.predictedScore30s >= 50.0 || (info.currentScore >= 40.0 && info.trendSlope > 5.0));
    info.critical = (info.predictedScore30s >= 80.0 || info.currentScore >= 70.0);
    info.prefetchRecommended = (info.warning && info.standbyGB > 1.0);
    return info;
}
bool prefetchProcessPages(uint32_t pid, const uint64_t* pageAddresses, size_t count) {
    HANDLE hProcess = OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess) {
        ScopedPrivilege _priv(SE_DEBUG_NAME);
        hProcess = OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, pid);
    }
    if(!hProcess) return false;
    constexpr size_t MAX_PREFETCH_PAGES = 1024;
    size_t batchSize = std::min(count, MAX_PREFETCH_PAGES);
    std::vector<WIN32_MEMORY_RANGE_ENTRY> entries;
    entries.reserve(batchSize);
    for(size_t i = 0; i < batchSize; ++i) {
        WIN32_MEMORY_RANGE_ENTRY entry;
        entry.VirtualAddress = reinterpret_cast<PVOID>(pageAddresses[i]);
        entry.NumberOfBytes = 4096;
        entries.push_back(entry);
    }
    using PrefetchVirtualMemoryFn = BOOL(WINAPI*)(HANDLE, ULONG_PTR, PWIN32_MEMORY_RANGE_ENTRY, ULONG);
    static auto s_PrefetchVirtualMemory = (PrefetchVirtualMemoryFn)
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "PrefetchVirtualMemory");
    BOOL ok = FALSE;
    if(s_PrefetchVirtualMemory) {
        ok = s_PrefetchVirtualMemory(hProcess, entries.size(), entries.data(), 0);
    }
    CloseHandle(hProcess);
    return ok != FALSE;
}
CompressionEfficiency getCompressionEfficiency() {
    CompressionEfficiency eff{};
    uint64_t compressedWs = getCompressionProcessMetric(false);
    uint64_t compressedPriv = getCompressionProcessMetric(true);
    if(compressedWs == 0) return eff;
    eff.compressedGB = compressedWs / (1024.0 * 1024 * 1024);
    eff.uncompressedGB = compressedPriv / (1024.0 * 1024 * 1024);
    eff.ratio = (compressedPriv > 0) ? static_cast<double>(compressedPriv) / compressedWs : 1.0;
    eff.harmful = (eff.ratio > 0.0 && eff.ratio < 1.2);
    if(eff.ratio > 1.0) eff.savingsPercent = (1.0 - 1.0 / eff.ratio) * 100.0;
    return eff;
}
CompressionStoreInfo getCompressionStoreInfo() {
    CompressionStoreInfo info{};
    // Approximate from the Memory Compression process metrics (no queryable
    // SystemMemoryCompressionInformation class exists on Windows).
    uint64_t compressedWs = getCompressionProcessMetric(false);
    uint64_t compressedPriv = getCompressionProcessMetric(true);
    if(compressedWs == 0) return info;
    info.compressedPages = compressedWs / 4096;
    info.uncompressedPages = compressedPriv / 4096;
    info.totalDataSize = compressedPriv;
    info.compressedDataSize = compressedWs;
    if(info.compressedPages > 0 && info.compressedDataSize > 0) {
        info.averageCompressionRatio = static_cast<double>(info.totalDataSize) / info.compressedDataSize;
    }
    return info;
}
uint64_t getProcessWsAge(uint32_t pid) {
    auto entries = Process::ProcessCache::instance().processes();
    for(const auto& e : entries) {
        if(e.pid == pid && e.lastWsChangeTime.time_since_epoch().count() > 0) {
            auto now = std::chrono::steady_clock::now();
            return std::chrono::duration_cast<std::chrono::seconds>(now - e.lastWsChangeTime).count();
        }
    }
    return 0;
}
int trimIdleProcesses(uint64_t thresholdBytes, int idleSeconds) {
    auto entries = Process::ProcessCache::instance().processes();
    int trimmed = 0;
    auto now = std::chrono::steady_clock::now();
    for(const auto& e : entries) {
        if(e.pid <= 4 || e.pid == GetCurrentProcessId()) continue;
        if(e.workingSet < thresholdBytes) continue;
        if(e.lastWsChangeTime.time_since_epoch().count() > 0) {
            auto age = std::chrono::duration_cast<std::chrono::seconds>(now - e.lastWsChangeTime).count();
            if(age >= idleSeconds) {
                if(trimProcessWorkingSet(e.pid)) trimmed++;
            }
        }
    }
    return trimmed;
}
uint64_t getProcessTotalFaults(uint32_t pid) {
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess) return 0;
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    uint64_t faults = 0;
    if(GetProcessMemoryInfo(hProcess, reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&pmc), sizeof(pmc))) {
        faults = pmc.PageFaultCount;
    }
    CloseHandle(hProcess);
    return faults;
}
VideoMemoryInfo getVideoMemoryInfo() {
    VideoMemoryInfo info{};
    wchar_t sysDir[MAX_PATH];
    GetSystemDirectoryW(sysDir, MAX_PATH);
    std::wstring dllPath = std::wstring(sysDir) + L"\\dxgi.dll";
    HMODULE hDxgi = LoadLibraryW(dllPath.c_str());
    if(!hDxgi) return info;
    using CreateDXGIFactory1Fn = HRESULT(WINAPI*)(REFIID, void**);
    auto createFactory = (CreateDXGIFactory1Fn)GetProcAddress(hDxgi, "CreateDXGIFactory1");
    if(!createFactory) { FreeLibrary(hDxgi); return info; }
    IDXGIFactory1* factory = nullptr;
    HRESULT hr = createFactory(IID_PPV_ARGS(&factory));
    if(FAILED(hr) || !factory) { FreeLibrary(hDxgi); return info; }
    IDXGIAdapter1* adapter = nullptr;
    if(SUCCEEDED(factory->EnumAdapters1(0, &adapter)) && adapter) {
        DXGI_ADAPTER_DESC1 desc{};
        if(SUCCEEDED(adapter->GetDesc1(&desc))) {
            info.dedicatedVideoMemory = desc.DedicatedVideoMemory;
            info.dedicatedSystemMemory = desc.DedicatedSystemMemory;
            info.sharedSystemMemory = desc.SharedSystemMemory;
            info.hasDedicatedGpu = (desc.DedicatedVideoMemory > 0);
            info.adapterName = desc.Description;
            info.budget = desc.DedicatedVideoMemory;
        }
        // DXGI_QUERY_VIDEO_MEMORY_INFO requires IDXGIAdapter3 (Win8.1+ SDK)
        // Fallback: estimate VRAM usage from system memory pressure
        MEMORYSTATUSEX ms{};
        ms.dwLength = sizeof(ms);
        if(GlobalMemoryStatusEx(&ms)) {
            double sysPressure = 1.0 - (static_cast<double>(ms.ullAvailPhys)
                / std::max(ms.ullTotalPhys, 1ULL));
            info.currentUsage = static_cast<uint64_t>(info.budget * sysPressure);
            info.pressurePercent = sysPressure * 100.0;
        } else {
            info.currentUsage = info.budget * 60 / 100;
            info.pressurePercent = 60.0;
        }
        adapter->Release();
    }
    factory->Release();
    FreeLibrary(hDxgi);
    return info;
}
GameMemoryPressure getGameMemoryPressure() {
    GameMemoryPressure gmp{};
    auto vmem = getVideoMemoryInfo();
    gmp.vramUsage = vmem.currentUsage;
    gmp.vramBudget = vmem.budget;
    gmp.vramPressure = vmem.pressurePercent;
    gmp.vramThrottling = (vmem.currentUsage > vmem.budget && vmem.budget > 0);
    auto breakdown = getPhysicalMemoryBreakdown();
    uint64_t freeBytes = (breakdown.freePages + breakdown.zeroPages) * breakdown.pageSize;
    gmp.systemFreeGB = freeBytes / (1024ULL * 1024 * 1024);
    gmp.systemPressure = (breakdown.totalPages > 0)
        ? (1.0 - static_cast<double>(breakdown.freePages + breakdown.zeroPages) / breakdown.totalPages) * 100.0 : 0.0;
    gmp.combinedScore = std::max(gmp.vramPressure, gmp.systemPressure);
    gmp.recommendClean = (gmp.vramPressure > 85.0 || gmp.systemPressure > 80.0 || gmp.vramThrottling);
    return gmp;
}
bool setTimerResolution(int ms) {
    if(ms < 1 || ms > 1000) return false;
    using TimeBeginPeriodFn = MMRESULT(WINAPI*)(UINT);
    auto s_timeBeginPeriod = (TimeBeginPeriodFn)GetProcAddress(
        GetModuleHandleW(L"winmm.dll"), "timeBeginPeriod");
    if(!s_timeBeginPeriod) {
        wchar_t sysDir[MAX_PATH]{};
        UINT sysLen = GetSystemDirectoryW(sysDir, MAX_PATH);
        if(sysLen == 0 || sysLen >= MAX_PATH - 12) return false;
        wcscat_s(sysDir, MAX_PATH, L"\\winmm.dll");
        HMODULE hWinmm = LoadLibraryExW(sysDir, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!hWinmm) return false;
        s_timeBeginPeriod = (TimeBeginPeriodFn)GetProcAddress(hWinmm, "timeBeginPeriod");
        if(!s_timeBeginPeriod) { FreeLibrary(hWinmm); return false; }
        MMRESULT result = s_timeBeginPeriod(static_cast<UINT>(ms));
        FreeLibrary(hWinmm);
        return result == TIMERR_NOERROR;
    }
    return s_timeBeginPeriod(static_cast<UINT>(ms)) == TIMERR_NOERROR;
}
struct PageFileEntry {
    ULONG NextEntryOffset;
    ULONG TotalSize;
    ULONG TotalInUse;
    ULONG PeakUsage;
    UNICODE_STRING PageFileName;
};
static_assert(sizeof(PageFileEntry) == 32, "PageFileEntry size mismatch on x64 (expected 32 bytes)");
std::vector<PageFileInfo> getPageFileInfo() {
    std::vector<PageFileInfo> result;
    if(!cacheNtDll()) return result;
    ULONG bufSize = 4096;
    std::vector<uint8_t> buffer(bufSize);
    LONG status = s_NtQuerySystemInformation(SystemPageFileInformation, buffer.data(), bufSize, &bufSize);
    if(status != 0) {
        buffer.resize(bufSize);
        status = s_NtQuerySystemInformation(SystemPageFileInformation, buffer.data(), bufSize, &bufSize);
        if(status != 0) return result;
    }
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    GlobalMemoryStatusEx(&mem);
    auto* dataStart = buffer.data();
    size_t dataSize = buffer.size();
    auto* entry = reinterpret_cast<PageFileEntry*>(dataStart);
    while(true) {
        uintptr_t entryOffset = reinterpret_cast<uint8_t*>(entry) - dataStart;
        if(entryOffset + sizeof(PageFileEntry) > dataSize) break;
        PageFileInfo info;
        if(entry->PageFileName.Buffer && entry->PageFileName.Length > 0) {
            info.path = std::wstring(entry->PageFileName.Buffer, entry->PageFileName.Length / sizeof(wchar_t));
        }
        info.totalUsage = static_cast<uint64_t>(entry->TotalInUse) * 4096;
        info.peakUsage = static_cast<uint64_t>(entry->PeakUsage) * 4096;
        info.currentSize = static_cast<uint64_t>(entry->TotalSize) * 4096;
        info.isSystemManaged = (entry->TotalSize == 0);
        if(info.currentSize > 0) {
            info.usagePercent = (static_cast<double>(info.totalUsage) / info.currentSize) * 100.0;
        }
        result.push_back(info);
        if(entry->NextEntryOffset == 0) break;
        entry = reinterpret_cast<PageFileEntry*>(reinterpret_cast<uint8_t*>(entry) + entry->NextEntryOffset);
    }
    return result;
}
PageFileRecommendation getPageFileRecommendation() {
    PageFileRecommendation rec{};
    auto pageFiles = getPageFileInfo();
    if(pageFiles.empty()) return rec;
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    GlobalMemoryStatusEx(&mem);
    uint64_t totalRAMMB = mem.ullTotalPhys / (1024 * 1024);
    uint64_t commitLimitMB = mem.ullTotalPageFile / (1024 * 1024);
    uint64_t commitUsageMB = (mem.ullTotalPageFile - mem.ullAvailPageFile) / (1024 * 1024);
    rec.currentPressure = (commitLimitMB > 0) ? (static_cast<double>(commitUsageMB) / commitLimitMB) * 100.0 : 0.0;
    uint64_t currentTotalSize = 0;
    bool allSystemManaged = true;
    for(const auto& pf : pageFiles) {
        currentTotalSize += pf.currentSize;
        if(!pf.isSystemManaged) allSystemManaged = false;
    }
    currentTotalSize /= (1024 * 1024);
    uint64_t recommendedMax = totalRAMMB * 3;
    uint64_t peakUsage = 0;
    for(const auto& pf : pageFiles) {
        peakUsage = std::max(peakUsage, pf.peakUsage);
    }
    peakUsage /= (1024 * 1024);
    uint64_t headroom = std::max(totalRAMMB / 2, 4096ULL);
    uint64_t targetMin = std::min(peakUsage + headroom, recommendedMax);
    uint64_t targetMax = std::min(recommendedMax, std::max(targetMin * 2, 16ULL * 1024));
    rec.recommendedMinMB = targetMin;
    rec.recommendedMaxMB = targetMax;
    if(!pageFiles.empty()) {
        rec.recommendedDrive = pageFiles[0].path;
        auto pos = rec.recommendedDrive.find_first_of(L'\\');
        if(pos != std::wstring::npos) rec.recommendedDrive = rec.recommendedDrive.substr(0, pos);
    }
    if(rec.currentPressure > 80.0 && currentTotalSize < targetMax) {
        rec.shouldResize = true;
        rec.reason = "Page file pressure at " + std::to_string(static_cast<int>(rec.currentPressure)) + "%"
            + " — current " + std::to_string(currentTotalSize / 1024) + "GB,"
            + " recommend " + std::to_string(targetMax / 1024) + "GB max";
    } else if(allSystemManaged && rec.currentPressure > 60.0) {
        rec.shouldResize = true;
        rec.reason = "System-managed page file insufficient at "
            + std::to_string(static_cast<int>(rec.currentPressure)) + "% pressure";
    }
    return rec;
}
bool setPageFileSize(const std::wstring& path, uint64_t initialMB, uint64_t maximumMB) {
    ScopedPrivilege priv(SE_CREATE_PAGEFILE_NAME);
    if(!priv.isEnabled()) return false;
    if(!cacheNtDll()) return false;
    if(initialMB > 0 && maximumMB > 0 && initialMB > maximumMB) return false;
    uint64_t requestedMB = (maximumMB > 0) ? maximumMB : initialMB;
    // NtSetSystemInformation(SystemPageFileInformation) expects TotalSize in PAGES,
    // while the public API works in megabytes. Reject absurd/zero values.
    if(requestedMB == 0 || requestedMB > 16ULL * 1024ULL * 1024ULL) return false;
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    uint64_t pageSize = si.dwPageSize ? si.dwPageSize : 4096;
    uint64_t pages = (requestedMB * 1024ULL * 1024ULL + pageSize - 1) / pageSize;
    if(pages == 0 || pages > static_cast<uint64_t>(ULONG_MAX)) return false;
    std::wstring fullPath = path;
    if(fullPath.find(L".sys") == std::wstring::npos) {
        size_t colon = fullPath.find(L':');
        if(colon != std::wstring::npos) {
            fullPath = fullPath.substr(0, colon + 1) + L"\\pagefile.sys";
        } else {
            fullPath += L"\\pagefile.sys";
        }
    }
    if(fullPath.find(L"..") != std::wstring::npos) return false;
    if(fullPath.size() < 3 || fullPath[1] != L':') return false;
    UNICODE_STRING us{};
    us.Buffer = const_cast<wchar_t*>(fullPath.c_str());
    us.Length = static_cast<USHORT>(fullPath.size() * sizeof(wchar_t));
    us.MaximumLength = us.Length + sizeof(wchar_t);
    LONG status = -1;
    try {
        std::vector<uint8_t> buf(sizeof(PageFileEntry) + fullPath.size() * sizeof(wchar_t) + 2);
        auto* entry = reinterpret_cast<PageFileEntry*>(buf.data());
        entry->NextEntryOffset = 0;
        entry->TotalSize = static_cast<ULONG>(pages);
        entry->TotalInUse = 0;
        entry->PeakUsage = 0;
        entry->PageFileName = us;
        entry->PageFileName.Buffer = reinterpret_cast<wchar_t*>(buf.data() + sizeof(PageFileEntry));
        memcpy(entry->PageFileName.Buffer, fullPath.c_str(), fullPath.size() * sizeof(wchar_t));
        entry->PageFileName.Buffer[fullPath.size()] = L'\0';
        status = s_NtSetSystemInformation(SystemPageFileInformation, buf.data(), static_cast<ULONG>(buf.size()));
    } catch(...) {}
    return status == 0;
}
CacheTopology s_cachedTopology{};
std::once_flag s_topologyOnceFlag;
CacheTopology getCacheTopology() {
    std::call_once(s_topologyOnceFlag, []() {
    CacheTopology topo{};
    ULONG bufSize = 0;
    GetLogicalProcessorInformationEx(RelationCache, nullptr, &bufSize);
    if(GetLastError() != ERROR_INSUFFICIENT_BUFFER || bufSize == 0) { s_cachedTopology = topo; return; }
    std::vector<uint8_t> buf(bufSize);
    if(!GetLogicalProcessorInformationEx(RelationCache, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf.data(), &bufSize))
        { s_cachedTopology = topo; return; }
    uint8_t* ptr = buf.data();
    uint8_t* end = ptr + bufSize;
    while(ptr < end) {
        auto* info = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)ptr;
        if(info->Relationship == RelationCache) {
            auto& cache = info->Cache;
            uint32_t sizeKB = cache.CacheSize / 1024;
            switch(cache.Level) {
                case 1:
                    topo.l1CacheKB += sizeKB;
                    topo.l1Associativity = cache.Associativity;
                    topo.l1LineSize = cache.LineSize;
                    break;
                case 2:
                    topo.l2CacheKB += sizeKB;
                    topo.l2Associativity = cache.Associativity;
                    topo.l2LineSize = cache.LineSize;
                    break;
                case 3:
                    topo.l3CacheKB += sizeKB;
                    topo.l3Associativity = cache.Associativity;
                    topo.l3LineSize = cache.LineSize;
                    break;
            }
        }
        if (info->Size == 0) break;
        ptr += info->Size;
    }
    topo.logicalProcessors = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    SYSTEM_INFO sysInfo{};
    GetSystemInfo(&sysInfo);
    topo.sockets = 1;
    bufSize = 0;
    GetLogicalProcessorInformationEx(RelationProcessorPackage, nullptr, &bufSize);
    if(GetLastError() == ERROR_INSUFFICIENT_BUFFER && bufSize > 0) {
        std::vector<uint8_t> pkgBuf(bufSize);
        if(GetLogicalProcessorInformationEx(RelationProcessorPackage, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)pkgBuf.data(), &bufSize)) {
            topo.sockets = 0;
            ptr = pkgBuf.data();
            end = ptr + bufSize;
            while(ptr < end) {
                auto* info = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)ptr;
                if(info->Relationship == RelationProcessorPackage) topo.sockets++;
                ptr += info->Size;
                if (info->Size == 0) break;
            }
        }
    }
    topo.sockets = std::max(topo.sockets, 1u);
    bufSize = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &bufSize);
    if(GetLastError() == ERROR_INSUFFICIENT_BUFFER && bufSize > 0) {
        std::vector<uint8_t> coreBuf(bufSize);
        if(GetLogicalProcessorInformationEx(RelationProcessorCore, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)coreBuf.data(), &bufSize)) {
            ptr = coreBuf.data();
            end = ptr + bufSize;
            while(ptr < end) {
                auto* info = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)ptr;
                if(info->Relationship == RelationProcessorCore) {
                    topo.physicalCores++;
                }
                ptr += info->Size;
                if (info->Size == 0) break;
            }
        }
    }
    if(topo.physicalCores == 0) topo.physicalCores = topo.logicalProcessors / 2;
    s_cachedTopology = topo;
    });
    return s_cachedTopology;
}
CachePressureInfo getCachePressure() {
    CachePressureInfo info{};
    auto topo = getCacheTopology();
    if(topo.l3CacheKB == 0 && topo.l2CacheKB == 0) return info;
    auto entries = Process::ProcessCache::instance().processes();
    uint64_t totalActiveWs = 0;
    uint32_t activeProcessCount = 0;
    for(const auto& e : entries) {
        if(e.pid <= 4 || e.pid == GetCurrentProcessId()) continue;
        if(e.workingSet > 10ULL * 1024 * 1024) {
            totalActiveWs += e.workingSet;
            activeProcessCount++;
        }
    }
    uint32_t processorCount = std::max(topo.logicalProcessors, 1u);
    uint32_t coreCount = std::max(topo.physicalCores, 1u);
    uint32_t socketsCount = std::max(topo.sockets, 1u);
    uint64_t l3Bytes = static_cast<uint64_t>(topo.l3CacheKB) * 1024;
    uint64_t l2PerCore = static_cast<uint64_t>(topo.l2CacheKB / coreCount) * 1024;
    uint64_t l1PerCore = static_cast<uint64_t>(topo.l1CacheKB / coreCount) * 1024;
    info.processesSharingL3 = activeProcessCount;
    info.totalWsOfSharers = totalActiveWs;
    if(l1PerCore > 0) {
        uint64_t wsPerLogical = totalActiveWs / processorCount;
        info.l1Pressure = std::min(1.0, static_cast<double>(wsPerLogical) / l1PerCore);
    }
    if(l2PerCore > 0) {
        uint64_t wsPerCore = totalActiveWs / coreCount;
        info.l2Pressure = std::min(1.0, static_cast<double>(wsPerCore) / l2PerCore);
    }
    if(l3Bytes > 0) {
        uint64_t wsPerSocket = totalActiveWs / socketsCount;
        double l3Ratio = static_cast<double>(wsPerSocket) / l3Bytes;
        info.l3Pressure = std::min(1.0, l3Ratio);
        info.l3Contended = (l3Ratio > 1.5);
    }
    double l3Weight = 0.5, l2Weight = 0.3, l1Weight = 0.2;
    info.overallCachePressure = (info.l1Pressure * l1Weight + info.l2Pressure * l2Weight + info.l3Pressure * l3Weight);
    info.cacheScore = info.overallCachePressure * 100.0;
    return info;
}
StoreDecoderPoolInfo getStoreDecoderPoolInfo() {
    // Decoder pool telemetry is not exposed by any supported Windows API/class.
    return StoreDecoderPoolInfo{};
}
bool setStoreDecoderPoolSize(uint32_t /*maxPages*/) {
    return false;
}
bool setCompressionStoreMode(CompressionStoreMode /*mode*/) {
    return false;
}
AdvancedCompressionInfo getAdvancedCompressionInfo() {
    AdvancedCompressionInfo info{};
    auto eff = getCompressionEfficiency();
    info.ratio = eff.ratio;
    info.compressedGB = eff.compressedGB;
    info.uncompressedGB = eff.uncompressedGB;
    info.savingsPercent = eff.savingsPercent;
    info.harmful = eff.harmful;
    info.decoderPoolHitRate = 0.0;
    info.decoderPoolUsagePercent = 0;
    info.currentMode = CompressionStoreMode::Auto;
    return info;
}
#ifndef JOB_OBJECT_CPU_RATE_CONTROL_INFORMATION
#define JOB_OBJECT_CPU_RATE_CONTROL_INFORMATION 15
#endif
#ifndef JOB_OBJECT_CPU_RATE_CONTROL_ENABLE
#define JOB_OBJECT_CPU_RATE_CONTROL_ENABLE 0x1
#endif
#ifndef JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP
#define JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP 0x4
#endif
#ifndef JOB_OBJECT_LIMIT_PROCESS_MEMORY
#define JOB_OBJECT_LIMIT_PROCESS_MEMORY 0x100
#endif
#ifndef JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
#define JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE 0x2000
#endif
#ifndef JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION
#define JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION 0x400
#endif
static bool isCriticalSystemProcess(uint32_t pid) {
    if(pid <= 4) return true;
    if(pid == GetCurrentProcessId()) return true;
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if(!hProcess) return true; // fail-closed: unqueryable (PPL/protected) => treat as critical
    wchar_t path[MAX_PATH]{};
    DWORD sz = MAX_PATH;
    bool gotName = (QueryFullProcessImageNameW(hProcess, 0, path, &sz) != 0);
    CloseHandle(hProcess);
    if(!gotName) return true; // fail-closed
    const wchar_t* base = wcsrchr(path, L'\\');
    base = base ? base + 1 : path;
    static const wchar_t* const crit[] = {
        L"lsass.exe", L"csrss.exe", L"winlogon.exe", L"services.exe",
        L"smss.exe", L"svchost.exe", L"wininit.exe", L"System", L"Registry",
        L"Memory Compression", L"dwm.exe", L"fontdrvhost.exe"
    };
    for(const wchar_t* c : crit) {
        if(_wcsicmp(base, c) == 0) return true;
    }
    return false;
}
bool suspendProcessById(uint32_t pid) {
    if(isCriticalSystemProcess(pid)) return false;
    if(!cacheNtDll() || !s_NtSuspendProcess) return false;
    HANDLE hProcess = OpenProcess(PROCESS_SUSPEND_RESUME, FALSE, pid);
    if(!hProcess) {
        ScopedPrivilege _priv(SE_DEBUG_NAME);
        hProcess = OpenProcess(PROCESS_SUSPEND_RESUME, FALSE, pid);
    }
    if(!hProcess) return false;
    LONG status = s_NtSuspendProcess(hProcess);
    CloseHandle(hProcess);
    return status == 0;
}
bool resumeProcessById(uint32_t pid) {
    if(!cacheNtDll() || !s_NtResumeProcess) return false;
    HANDLE hProcess = OpenProcess(PROCESS_SUSPEND_RESUME, FALSE, pid);
    if(!hProcess) {
        ScopedPrivilege _priv(SE_DEBUG_NAME);
        hProcess = OpenProcess(PROCESS_SUSPEND_RESUME, FALSE, pid);
    }
    if(!hProcess) return false;
    LONG status = s_NtResumeProcess(hProcess);
    CloseHandle(hProcess);
    return status == 0;
}
namespace {
struct SystemIoInformation {
    ULONGLONG ReadCount;
    ULONGLONG WriteCount;
    ULONGLONG OtherCount;
    ULONGLONG ReadTransferCount;
    ULONGLONG WriteTransferCount;
    ULONGLONG OtherTransferCount;
};
inline constexpr DWORD SystemIoInformationClass = 21;
using NtQuerySystemInformationFn = LONG (NTAPI*)(DWORD, PVOID, ULONG, PULONG);
std::atomic<bool> s_ioCached{false};
std::mutex s_ioMutex;
NtQuerySystemInformationFn s_NtQuerySysInfo = nullptr;
uint64_t s_prevTotalRead{0}, s_prevTotalWrite{0};
uint64_t s_prevReadRate{0}, s_prevWriteRate{0};
auto s_prevIoTime = std::chrono::steady_clock::now();
bool cacheIoNt() {
    if(s_ioCached.load(std::memory_order_acquire)) return s_NtQuerySysInfo != nullptr;
    std::lock_guard<std::mutex> lock(s_ioMutex);
    if(s_ioCached.load(std::memory_order_relaxed)) return s_NtQuerySysInfo != nullptr;
    if(!cacheNtDll() || !s_NtQuerySystemInformation) { s_ioCached.store(true, std::memory_order_release); return false; }
    s_NtQuerySysInfo = s_NtQuerySystemInformation;
    s_ioCached.store(true, std::memory_order_release);
    return true;
}
}
SystemIoRates getSystemIoRates() {
    SystemIoRates stats{};
    if(!cacheIoNt()) return stats;
    SystemIoInformation sysIo{};
    ULONG retLen = 0;
    if(s_NtQuerySysInfo(SystemIoInformationClass, &sysIo, sizeof(sysIo), &retLen) != 0) return stats;
    std::lock_guard<std::mutex> lock(s_ioMutex);
    stats.totalRead = sysIo.ReadTransferCount;
    stats.totalWrite = sysIo.WriteTransferCount;
    auto now = std::chrono::steady_clock::now();
    double secs = std::chrono::duration<double>(now - s_prevIoTime).count();
    if(secs >= 0.5) {
        uint64_t dRead = (sysIo.ReadTransferCount > s_prevTotalRead)
            ? (sysIo.ReadTransferCount - s_prevTotalRead) : 0;
        uint64_t dWrite = (sysIo.WriteTransferCount > s_prevTotalWrite)
            ? (sysIo.WriteTransferCount - s_prevTotalWrite) : 0;
        s_prevReadRate = static_cast<uint64_t>(dRead / secs);
        s_prevWriteRate = static_cast<uint64_t>(dWrite / secs);
        s_prevTotalRead = sysIo.ReadTransferCount;
        s_prevTotalWrite = sysIo.WriteTransferCount;
        s_prevIoTime = now;
    }
    stats.readRateBps = s_prevReadRate;
    stats.writeRateBps = s_prevWriteRate;
    return stats;
}
std::vector<ProcessIoRates> getProcessIoRates() {
    std::vector<ProcessIoRates> result;
    auto entries = Process::ProcessCache::instance().processes();
    for(const auto& e : entries) {
        HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, e.pid);
        if(!hProcess) continue;
        IO_COUNTERS counters{};
        if(GetProcessIoCounters(hProcess, &counters)) {
            ProcessIoRates ps{};
            ps.pid = e.pid;
            ps.name = e.name;
            ps.totalRead = counters.ReadTransferCount;
            ps.totalWrite = counters.WriteTransferCount;
            result.push_back(ps);
        }
        CloseHandle(hProcess);
    }
    return result;
}
namespace {
using GetExtendedTcpTableFn = DWORD (WINAPI*)(PVOID, PDWORD, BOOL, ULONG, ULONG, ULONG);
using GetExtendedUdpTableFn = DWORD (WINAPI*)(PVOID, PDWORD, BOOL, ULONG, ULONG, ULONG);
HMODULE s_iphlpapi = nullptr;
GetExtendedTcpTableFn s_GetExtendedTcpTable = nullptr;
GetExtendedUdpTableFn s_GetExtendedUdpTable = nullptr;
bool s_iphlpCached = false;
static std::mutex s_iphlpMutex;
bool cacheIpHlp() {
    std::lock_guard<std::mutex> lock(s_iphlpMutex);
    if(s_iphlpCached) return s_GetExtendedTcpTable && s_GetExtendedUdpTable;
    s_iphlpCached = true;
    wchar_t sysDir[MAX_PATH];
    GetSystemDirectoryW(sysDir, MAX_PATH);
    std::wstring dllPath = std::wstring(sysDir) + L"\\iphlpapi.dll";
    s_iphlpapi = LoadLibraryW(dllPath.c_str());
    if(!s_iphlpapi) return false;
    s_GetExtendedTcpTable = (GetExtendedTcpTableFn)GetProcAddress(s_iphlpapi, "GetExtendedTcpTable");
    s_GetExtendedUdpTable = (GetExtendedUdpTableFn)GetProcAddress(s_iphlpapi, "GetExtendedUdpTable");
    return s_GetExtendedTcpTable && s_GetExtendedUdpTable;
}
std::unordered_map<uint32_t, uint32_t> getTcpCounts() {
    std::unordered_map<uint32_t, uint32_t> counts;
    if(!cacheIpHlp()) return counts;
    ULONG size = 0;
    s_GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET, 2, 0);
    if(size == 0) return counts;
    for(int attempt = 0; attempt < 3; ++attempt) {
        auto buf = std::make_unique<uint8_t[]>(size);
        memset(buf.get(), 0, size);
        ULONG usedSize = size;
        if(s_GetExtendedTcpTable(buf.get(), &usedSize, FALSE, AF_INET, 2, 0) == 0) {
            auto table = reinterpret_cast<MibTcpTableOwnerPid*>(buf.get());
            ULONG maxEntries = (size > offsetof(MibTcpTableOwnerPid, table))
                ? (size - offsetof(MibTcpTableOwnerPid, table)) / sizeof(MibTcpRowOwnerPid) : 0;
            for(ULONG i = 0; i < table->numEntries && i < maxEntries; ++i) {
                counts[table->table[i].owningPid]++;
            }
            return counts;
        }
        if(usedSize <= size) return counts;
        size = usedSize;
    }
    return counts;
}
std::unordered_map<uint32_t, uint32_t> getUdpCounts() {
    std::unordered_map<uint32_t, uint32_t> counts;
    if(!cacheIpHlp()) return counts;
    ULONG size = 0;
    s_GetExtendedUdpTable(nullptr, &size, FALSE, AF_INET, 2, 0);
    if(size == 0) return counts;
    for(int attempt = 0; attempt < 3; ++attempt) {
        auto buf = std::make_unique<uint8_t[]>(size);
        memset(buf.get(), 0, size);
        ULONG usedSize = size;
        if(s_GetExtendedUdpTable(buf.get(), &usedSize, FALSE, AF_INET, 2, 0) == 0) {
            auto table = reinterpret_cast<MibUdpTableOwnerPid*>(buf.get());
            ULONG maxEntries = (size > offsetof(MibUdpTableOwnerPid, table))
                ? (size - offsetof(MibUdpTableOwnerPid, table)) / sizeof(MibUdpRowOwnerPid) : 0;
            for(ULONG i = 0; i < table->numEntries && i < maxEntries; ++i) {
                counts[table->table[i].owningPid]++;
            }
            return counts;
        }
        if(usedSize <= size) return counts;
        size = usedSize;
    }
    return counts;
}
}
std::vector<ProcessNetStats> getProcessNetStats() {
    auto tcpCounts = getTcpCounts();
    auto udpCounts = getUdpCounts();
    std::unordered_map<uint32_t, ProcessNetStats> statsMap;
    for(auto& [pid, count] : tcpCounts) {
        statsMap[pid].pid = pid;
        statsMap[pid].tcpConnections = count;
    }
    for(auto& [pid, count] : udpCounts) {
        statsMap[pid].pid = pid;
        statsMap[pid].udpConnections = count;
    }
    auto entries = Process::ProcessCache::instance().processes();
    for(const auto& e : entries) {
        auto it = statsMap.find(e.pid);
        if(it != statsMap.end()) it->second.name = e.name;
    }
    std::vector<ProcessNetStats> result;
    result.reserve(statsMap.size());
    for(auto& [_, s] : statsMap) result.push_back(s);
    return result;
}
bool setProcessNetworkPriority(uint32_t /*pid*/, uint32_t /*priority*/) {
    // Win32 PROCESS_INFORMATION_CLASS has no network QoS policy class (the old 0x23
    // value is invalid). Network prioritization is not available through this API;
    // report failure instead of pretending it was applied.
    return false;
}
// Power plan GUIDs
const GUID POWER_HIGH_PERFORMANCE = {0x8c5e7fda,0xe8bf,0x4a96,{0x9a,0x85,0xa6,0xe2,0x3a,0x8c,0x63,0x5c}};
const GUID POWER_BALANCED = {0x381b4222,0xf694,0x41f0,{0x96,0x85,0xff,0x5b,0xb2,0x60,0xdf,0x2f}};
const GUID POWER_POWER_SAVER = {0xa1841308,0x3541,0x4fab,{0xbc,0x81,0xf7,0x15,0x56,0xf2,0x0b,0x4a}};
const GUID POWER_ULTIMATE_PERFORMANCE = {0xe7a34c24,0x5974,0x4c06,{0xb4,0x47,0xcb,0x7f,0x9c,0x3f,0x63,0x0a}};
bool isPowerPlanEqual(const GUID& a, const GUID& b) {
    return memcmp(&a, &b, sizeof(GUID)) == 0;
}
namespace {
using PowerEnumerateFn = DWORD (WINAPI*)(HKEY, const GUID*, GUID*, DWORD, UCHAR*, DWORD*, DWORD*);
using PowerGetActiveSchemeFn = DWORD (WINAPI*)(HKEY, GUID**);
using PowerSetActiveSchemeFn = DWORD (WINAPI*)(HKEY, const GUID*);
using PowerReadFriendlyNameFn = DWORD (WINAPI*)(HKEY, const GUID*, const GUID*, const GUID*, PUCHAR, LPDWORD);
using PowerFreeMemoryFn = DWORD (WINAPI*)(PVOID*);
HMODULE s_powrprof = nullptr;
PowerEnumerateFn s_PowerEnumerate = nullptr;
PowerGetActiveSchemeFn s_PowerGetActiveScheme = nullptr;
PowerSetActiveSchemeFn s_PowerSetActiveScheme = nullptr;
PowerReadFriendlyNameFn s_PowerReadFriendlyName = nullptr;
PowerFreeMemoryFn s_PowerFreeMemory = nullptr;
std::atomic<bool> s_powerCached{false};
static std::mutex s_powerMutex;
bool cachePowerApi() {
    if(s_powerCached.load(std::memory_order_acquire)) return s_PowerEnumerate && s_PowerGetActiveScheme && s_PowerSetActiveScheme;
    // Caller must hold s_powerMutex (all public power-plan functions do).
    if(s_powerCached.load(std::memory_order_relaxed)) return s_PowerEnumerate && s_PowerGetActiveScheme && s_PowerSetActiveScheme;
    wchar_t sysDir[MAX_PATH];
    GetSystemDirectoryW(sysDir, MAX_PATH);
    std::wstring dllPath = std::wstring(sysDir) + L"\\powrprof.dll";
    s_powrprof = LoadLibraryW(dllPath.c_str());
    if(!s_powrprof) return false;
    s_PowerEnumerate = (PowerEnumerateFn)GetProcAddress(s_powrprof, "PowerEnumerate");
    s_PowerGetActiveScheme = (PowerGetActiveSchemeFn)GetProcAddress(s_powrprof, "PowerGetActiveScheme");
    s_PowerSetActiveScheme = (PowerSetActiveSchemeFn)GetProcAddress(s_powrprof, "PowerSetActiveScheme");
    s_PowerReadFriendlyName = (PowerReadFriendlyNameFn)GetProcAddress(s_powrprof, "PowerReadFriendlyName");
    s_PowerFreeMemory = (PowerFreeMemoryFn)GetProcAddress(s_powrprof, "PowerFreeMemory");
    bool ok = s_PowerEnumerate && s_PowerGetActiveScheme && s_PowerSetActiveScheme;
    if(ok) s_powerCached.store(true, std::memory_order_release);
    return ok;
}
std::wstring readFriendlyName(const GUID& schemeGuid) {
    if(isPowerPlanEqual(schemeGuid, POWER_BALANCED)) return L"Balanced";
    if(isPowerPlanEqual(schemeGuid, POWER_HIGH_PERFORMANCE)) return L"High Performance";
    if(isPowerPlanEqual(schemeGuid, POWER_POWER_SAVER)) return L"Power Saver";
    if(isPowerPlanEqual(schemeGuid, POWER_ULTIMATE_PERFORMANCE)) return L"Ultimate Performance";
    return L"Custom Plan";
}
}
std::vector<PowerPlanInfo> getAvailablePowerPlans() {
    std::lock_guard<std::mutex> lock(s_powerMutex);
    RAMFlux::markStartup("getAvailablePowerPlans begin");
    static std::vector<PowerPlanInfo> s_cachedPlans;
    static DWORD s_lastTick = 0;
    DWORD now = GetTickCount();
    if(now - s_lastTick < 60000 && !s_cachedPlans.empty()) {
        RAMFlux::markStartup("getAvailablePowerPlans cached");
        return s_cachedPlans;
    }
    std::vector<PowerPlanInfo> plans;
    if(!cachePowerApi()) {
        RAMFlux::markStartup("getAvailablePowerPlans no cachePowerApi");
        return plans;
    }
    RAMFlux::markStartup("getAvailablePowerPlans registry enum");
    HKEY hKey = nullptr;
    if(RegOpenKeyExW(HKEY_LOCAL_MACHINE,
        L"SYSTEM\\CurrentControlSet\\Control\\Power\\UserPowerSchemes",
        0, KEY_READ, &hKey) == 0)
    {
        GUID activeGuid{};
        GUID* pActive = nullptr;
        if(s_PowerGetActiveScheme(nullptr, &pActive) == 0 && pActive) {
            activeGuid = *pActive;
            if(s_PowerFreeMemory) s_PowerFreeMemory((PVOID*)&pActive);
        }
        wchar_t subKeyName[128] = {};
        DWORD subKeySize = 128;
        DWORD index = 0;
        wchar_t* dynBuf = nullptr;
        DWORD dynBufSize = 0;
        while(true) {
            if(dynBuf) {
                subKeySize = dynBufSize;
                LONG ret = RegEnumKeyExW(hKey, index, dynBuf, &subKeySize, nullptr, nullptr, nullptr, nullptr);
                if(ret == ERROR_MORE_DATA) {
                    dynBufSize *= 2;
                    auto* newBuf = static_cast<wchar_t*>(realloc(dynBuf, static_cast<size_t>(dynBufSize) * sizeof(wchar_t)));
                    if(!newBuf) break;
                    dynBuf = newBuf;
                    continue;
                }
                if(ret != 0) break;
                GUID schemeGuid{};
                if(CLSIDFromString(dynBuf, &schemeGuid) == 0) {
                    PowerPlanInfo info;
                    info.schemeGuid = schemeGuid;
                    info.isActive = isPowerPlanEqual(schemeGuid, activeGuid);
                    info.friendlyName = readFriendlyName(schemeGuid);
                    plans.push_back(info);
                }
            } else {
                subKeySize = 128;
                LONG ret = RegEnumKeyExW(hKey, index, subKeyName, &subKeySize, nullptr, nullptr, nullptr, nullptr);
                if(ret == ERROR_MORE_DATA) {
                    dynBufSize = subKeySize + 1;
                    dynBuf = static_cast<wchar_t*>(malloc(static_cast<size_t>(dynBufSize) * sizeof(wchar_t)));
                    if(!dynBuf) break;
                    continue;
                }
                if(ret != 0) break;
                GUID schemeGuid{};
                if(CLSIDFromString(subKeyName, &schemeGuid) == 0) {
                    PowerPlanInfo info;
                    info.schemeGuid = schemeGuid;
                    info.isActive = isPowerPlanEqual(schemeGuid, activeGuid);
                    info.friendlyName = readFriendlyName(schemeGuid);
                    plans.push_back(info);
                }
            }
            index++;
        }
        free(dynBuf);
        RegCloseKey(hKey);
    }
    if(plans.empty()) {
        PowerPlanInfo fallback; fallback.schemeGuid = POWER_BALANCED; fallback.isActive = true; fallback.friendlyName = L"Balanced"; plans.push_back(fallback);
    }
    s_cachedPlans = plans;
    s_lastTick = now;
    RAMFlux::markStartup("getAvailablePowerPlans end");
    return plans;
}
PowerPlanInfo getActivePowerPlan() {
    RAMFlux::markStartup("getActivePowerPlan begin");
    PowerPlanInfo info;
    std::lock_guard<std::mutex> lock(s_powerMutex);
    if(!cachePowerApi()) {
        RAMFlux::markStartup("getActivePowerPlan no cachePowerApi");
        return info;
    }
    RAMFlux::markStartup("getActivePowerPlan PowerGetActiveScheme");
    GUID* pActive = nullptr;
    if(s_PowerGetActiveScheme(nullptr, &pActive) != 0 || !pActive) return info;
    info.schemeGuid = *pActive;
    info.isActive = true;
    info.friendlyName = readFriendlyName(*pActive);
    if(s_PowerFreeMemory) s_PowerFreeMemory((PVOID*)&pActive);
    RAMFlux::markStartup("getActivePowerPlan end");
    return info;
}
bool setActivePowerPlan(const GUID& schemeGuid) {
    std::lock_guard<std::mutex> lock(s_powerMutex);
    if(!cachePowerApi()) return false;
    return s_PowerSetActiveScheme(nullptr, &schemeGuid) == 0;
}
bool setSystemFileCacheSize(uint64_t minBytes, uint64_t maxBytes) {
    if(!cacheNtDll()) return false;
    if(minBytes > maxBytes) return false;
    // SystemFileCacheInformation (0x15) requires SeIncreaseQuotaPrivilege
    // (and SeProfileSingleProcessPrivilege on some builds).
    ScopedPrivilege profilePriv(SE_PROF_SINGLE_PROCESS_NAME);
    ScopedPrivilege quotaPriv(SE_INCREASE_QUOTA_NAME);
    SystemFileCacheInfo info{};
    info.MinimumWorkingSet = static_cast<SIZE_T>(minBytes);
    info.MaximumWorkingSet = static_cast<SIZE_T>(maxBytes);
    LONG status = s_NtSetSystemInformation(SystemFileCacheInformationClass, &info, sizeof(info));
    return status == 0;
}
bool getSystemFileCacheLimits(uint64_t& minBytes, uint64_t& maxBytes) {
    if(!cacheNtDll()) return false;
    SystemFileCacheInfo info{};
    ULONG retLen = 0;
    if(s_NtQuerySystemInformation(SystemFileCacheInformationClass, &info, sizeof(info), &retLen) != 0) return false;
    minBytes = static_cast<uint64_t>(info.MinimumWorkingSet);
    maxBytes = static_cast<uint64_t>(info.MaximumWorkingSet);
    return true;
}
uint32_t getStandbyListPriority() {
    auto info = getPhysicalMemoryBreakdown();
    (void)info;
    return 5;
}
namespace {
// Purge only the low-priority standby list (command 5) instead of evicting all
// cached pages. Requires SeProfileSingleProcessPrivilege.
bool purgeLowPriorityStandby() {
    if(!cacheNtDll()) return false;
    ScopedPrivilege profilePriv(SE_PROF_SINGLE_PROCESS_NAME);
    struct { DWORD ListCommand; } cmd;
    cmd.ListCommand = MemoryListLowPriorityStandby;
    return s_NtSetSystemInformation(SystemMemoryListInformation, &cmd, sizeof(cmd)) == 0;
}
}
bool selectiveStandbyClean(uint32_t maxPriority) {
    if(maxPriority > 7) maxPriority = 7;
    // Command 5 only evicts priority-0 standby pages. Target priority 0 is
    // therefore always actionable; targets 1..7 additionally demote eligible
    // idle processes to very low page priority and trim their working sets so
    // their pages re-enter standby at priority 0 before we purge. Pages already
    // in standby buckets 1..7 cannot be selectively evicted with a documented
    // API - critical pressure escalates to a full purge in FluxCleaner.
    bool anyTrimmed = false;
    std::vector<std::pair<uint32_t, int>> changedPriorities;
    if(maxPriority > 0) {
        auto entries = Process::ProcessCache::instance().processes();
        uint32_t selfPid = GetCurrentProcessId();
        HWND fgHwnd = GetForegroundWindow();
        DWORD fgPid = 0;
        if(fgHwnd) GetWindowThreadProcessId(fgHwnd, &fgPid);
        auto now = std::chrono::steady_clock::now();
        for(const auto& e : entries) {
            if(e.pid == selfPid || e.pid <= 4) continue;
            if(e.workingSet == 0) continue;
            if(e.lastWsChangeTime.time_since_epoch().count() <= 0) continue; // unknown age: not safe to treat as idle
            double idleSec = std::chrono::duration<double>(now - e.lastWsChangeTime).count();
            bool isForeground = (e.pid == fgPid);
            bool isLarge = (e.workingSet > 500ULL * 1024 * 1024);
            bool isIdle = (idleSec > 120.0) && !isForeground && !isLarge;
            if(!isIdle) continue; // never touch active/foreground/large processes
            int original = getProcessPagePriority(e.pid);
            if(original < 0) original = Constants::PAGE_PRIORITY_NORMAL;
            if(original != Constants::PAGE_PRIORITY_VERY_LOW) {
                if(setProcessPagePriority(e.pid, Constants::PAGE_PRIORITY_VERY_LOW))
                    changedPriorities.emplace_back(e.pid, original);
            }
            if(trimProcessWorkingSet(e.pid)) anyTrimmed = true;
        }
    }
    // Only evict low-priority standby pages; hot cache pages stay intact.
    bool cleaned = purgeLowPriorityStandby();
    for(const auto& [pid, original] : changedPriorities) {
        setProcessPagePriority(pid, original);
    }
    return cleaned || anyTrimmed;
}
bool standbyPriorityDistribution(uint32_t buckets[8]) {
    for(int i = 0; i < 8; i++) buckets[i] = 0;
    uint64_t fields[16]{};
    if(!queryMemoryListFields(fields, 16)) return false;
    // fields[5..12] are the per-priority standby page counts.
    for(int i = 0; i < 8; i++) {
        uint64_t pages = fields[5 + i];
        buckets[i] = static_cast<uint32_t>(pages > UINT32_MAX ? UINT32_MAX : pages);
    }
    return true;
}
bool setProcessEfficiencyMode(HANDLE hProcess, bool enabled) {
    PROCESS_POWER_THROTTLING_STATE state{};
    state.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    state.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    state.StateMask = enabled ? PROCESS_POWER_THROTTLING_EXECUTION_SPEED : 0;
    return SetProcessInformation(hProcess, ProcessPowerThrottling,
        &state, sizeof(state)) != 0;
}
bool setProcessEfficiencyMode(uint32_t pid, bool enabled) {
    HANDLE hProcess = OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid);
    if(!hProcess) return false;
    bool ok = setProcessEfficiencyMode(hProcess, enabled);
    CloseHandle(hProcess);
    return ok;
}
int getProcessEfficiencyMode(uint32_t pid) {
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess) {
        ScopedPrivilege _priv(SE_DEBUG_NAME);
        hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    }
    if(!hProcess) return -1;
    PROCESS_POWER_THROTTLING_STATE state{};
    state.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    const BOOL ok = GetProcessInformation(hProcess, ProcessPowerThrottling,
        &state, sizeof(state));
    CloseHandle(hProcess);
    if(!ok) return -1;
    return (state.StateMask & PROCESS_POWER_THROTTLING_EXECUTION_SPEED) ? 1 : 0;
}
bool gentleStandbyClean(uint64_t chunkSizeBytes, int maxChunks) {
    if(chunkSizeBytes == 0 || maxChunks <= 0) return false;
    uint64_t totalStandby = getStandbyMemorySize();
    if(totalStandby < 256ULL * 1024 * 1024) return false;
    double dq = getDiskQueueLength();
    if(dq > 1.0) return false;
    int chunks = std::min(maxChunks, static_cast<int>(totalStandby / chunkSizeBytes) + 1);
    if(chunks <= 1) return selectiveStandbyClean(Constants::SL_STANDBY_PRIORITY_BELOW_NORMAL);
    auto entries = Process::ProcessCache::instance().processes();
    uint32_t selfPid = GetCurrentProcessId();
    HWND fgHwnd = GetForegroundWindow();
    DWORD fgPid = 0;
    if(fgHwnd) GetWindowThreadProcessId(fgHwnd, &fgPid);
    std::vector<uint32_t> idlePids;
    auto now = std::chrono::steady_clock::now();
    for(const auto& e : entries) {
        if(e.pid == selfPid || e.pid <= 4) continue;
        if(e.lastWsChangeTime.time_since_epoch().count() <= 0) continue; // unknown age: keep active
        double idleSec = std::chrono::duration<double>(now - e.lastWsChangeTime).count();
        if(e.pid != fgPid && idleSec >= 60.0) idlePids.push_back(e.pid);
    }
    bool cleaned = false;
    for(int chunk = 0; chunk < chunks; ++chunk) {
        dq = getDiskQueueLength();
        if(dq > Constants::IO_DISK_QUEUE_SKIP_THRESHOLD) {
            break;
        }
        size_t start = chunk * idlePids.size() / chunks;
        size_t end = (chunk + 1) * idlePids.size() / chunks;
        if(end > idlePids.size()) end = idlePids.size();
        std::vector<std::pair<uint32_t, int>> changed;
        for(size_t i = start; i < end; ++i) {
            int original = getProcessPagePriority(idlePids[i]);
            if(original < 0) original = Constants::PAGE_PRIORITY_NORMAL;
            if(original != Constants::PAGE_PRIORITY_VERY_LOW &&
               setProcessPagePriority(idlePids[i], Constants::PAGE_PRIORITY_VERY_LOW)) {
                changed.emplace_back(idlePids[i], original);
            }
        }
        // Evict only low-priority standby pages for this phase.
        if(purgeLowPriorityStandby()) cleaned = true;
        for(const auto& [pid, original] : changed) {
            setProcessPagePriority(pid, original);
        }
        if(chunk < chunks - 1) Sleep(500);
    }
    return cleaned;
}
namespace {
struct MemoryFirewallEntry {
    HANDLE hJob{nullptr};
    uint64_t maxWorkingSetBytes{0};
    bool killOnViolation{false};
};
std::mutex s_firewallMutex;
std::unordered_map<uint32_t, MemoryFirewallEntry> s_firewallEntries;
// Clear all limit flags (including JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE) before closing
// a job handle so releasing a limit never terminates the assigned processes.
void closeJobWithoutKill(HANDLE hJob) {
    if(!hJob) return;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION zero{};
    SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &zero, sizeof(zero));
    CloseHandle(hJob);
}
}
// Reap firewall entries whose process already exited (prevents handle accumulation).
// Caller must hold s_firewallMutex.
static void cleanupFirewallZombiesLocked() {
    for(auto it = s_firewallEntries.begin(); it != s_firewallEntries.end(); ) {
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, it->first);
        bool dead = false;
        if(h) {
            dead = (WaitForSingleObject(h, 0) == WAIT_OBJECT_0);
            CloseHandle(h);
        } else {
            // Only ERROR_INVALID_PARAMETER means the PID no longer exists.
            // ACCESS_DENIED (PPL/protected but alive) must NOT be treated as dead,
            // otherwise closing a job with KILL_ON_JOB_CLOSE would kill a live process.
            DWORD err = GetLastError();
            dead = (err == ERROR_INVALID_PARAMETER);
        }
        if(dead) {
            closeJobWithoutKill(it->second.hJob);
            it = s_firewallEntries.erase(it);
        } else {
            ++it;
        }
    }
}
bool setProcessMemoryLimit(uint32_t pid, uint64_t maxWorkingSetBytes, bool killOnViolation) {
    if(isCriticalSystemProcess(pid)) return false;
    HANDLE hProcess = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess) {
        ScopedPrivilege _priv(SE_DEBUG_NAME);
        hProcess = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE | PROCESS_QUERY_INFORMATION, FALSE, pid);
    }
    if(!hProcess) return false;
    std::lock_guard<std::mutex> lock(s_firewallMutex);
    cleanupFirewallZombiesLocked();
    auto it = s_firewallEntries.find(pid);
    HANDLE hJob = nullptr;
    if(it != s_firewallEntries.end()) {
        hJob = it->second.hJob;
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_MEMORY
            | (killOnViolation ? JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE : 0);
        info.ProcessMemoryLimit = maxWorkingSetBytes;
        if(!SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &info, sizeof(info))) {
            CloseHandle(hProcess);
            return false;
        }
        it->second.killOnViolation = killOnViolation;
        it->second.maxWorkingSetBytes = maxWorkingSetBytes;
        CloseHandle(hProcess);
        return true;
    }
    std::wstring jobName = L"RAMFlux_MemLimit_" + std::to_wstring(pid);
    hJob = CreateJobObjectW(nullptr, jobName.c_str());
    if(!hJob) { CloseHandle(hProcess); return false; }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
    info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_MEMORY
        | (killOnViolation ? JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE : 0);
    info.ProcessMemoryLimit = maxWorkingSetBytes;
    if(!SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &info, sizeof(info))) {
        CloseHandle(hJob); CloseHandle(hProcess); return false;
    }
    if(!AssignProcessToJobObject(hJob, hProcess)) {
        CloseHandle(hJob); CloseHandle(hProcess); return false;
    }
    MemoryFirewallEntry entry;
    entry.hJob = hJob;
    entry.maxWorkingSetBytes = maxWorkingSetBytes;
    entry.killOnViolation = killOnViolation;
    s_firewallEntries[pid] = entry;
    CloseHandle(hProcess);
    return true;
}
bool releaseProcessMemoryLimit(uint32_t pid) {
    std::lock_guard<std::mutex> lock(s_firewallMutex);
    auto it = s_firewallEntries.find(pid);
    if(it == s_firewallEntries.end()) return false;
    closeJobWithoutKill(it->second.hJob);
    s_firewallEntries.erase(it);
    return true;
}
void cleanupFirewallZombies() {
    std::lock_guard<std::mutex> lock(s_firewallMutex);
    cleanupFirewallZombiesLocked();
}
bool quarantineMemoryLeak(uint32_t pid, uint64_t maxWorkingSetBytes) {
    if(isCriticalSystemProcess(pid)) return false;
    HANDLE hProcess = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess) {
        ScopedPrivilege _priv(SE_DEBUG_NAME);
        hProcess = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE | PROCESS_QUERY_INFORMATION, FALSE, pid);
    }
    if(!hProcess) return false;
    std::lock_guard<std::mutex> lock(s_firewallMutex);
    std::wstring jobName = L"RAMFlux_Quarantine_" + std::to_wstring(pid);
    HANDLE hJob = CreateJobObjectW(nullptr, jobName.c_str());
    if(!hJob) { CloseHandle(hProcess); return false; }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
    info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    info.ProcessMemoryLimit = maxWorkingSetBytes;
    if(!SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &info, sizeof(info))) {
        CloseHandle(hJob); CloseHandle(hProcess); return false;
    }
    JOBOBJECT_CPU_RATE_CONTROL_INFORMATION cpuInfo{};
    cpuInfo.ControlFlags = JOB_OBJECT_CPU_RATE_CONTROL_ENABLE;
    cpuInfo.CpuRate = 5000;
    SetInformationJobObject(hJob, JobObjectCpuRateControlInformation, &cpuInfo, sizeof(cpuInfo));
    if(!AssignProcessToJobObject(hJob, hProcess)) {
        CloseHandle(hJob); CloseHandle(hProcess); return false;
    }
    auto existing = s_firewallEntries.find(pid);
    if(existing != s_firewallEntries.end()) {
        closeJobWithoutKill(existing->second.hJob);
    }
    MemoryFirewallEntry entry;
    entry.hJob = hJob;
    entry.maxWorkingSetBytes = maxWorkingSetBytes;
    entry.killOnViolation = true;
    s_firewallEntries[pid] = entry;
    CloseHandle(hProcess);
    return true;
}
MemoryFirewallRule getProcessMemoryFirewallRule(uint32_t pid) {
    MemoryFirewallRule rule;
    rule.pid = pid;
    std::lock_guard<std::mutex> lock(s_firewallMutex);
    auto it = s_firewallEntries.find(pid);
    if(it != s_firewallEntries.end()) {
        rule.maxWorkingSetBytes = it->second.maxWorkingSetBytes;
        rule.killOnViolation = it->second.killOnViolation;
        rule.active = true;
    }
    return rule;
}
static std::atomic<uint64_t> s_jobCounter{0};
HANDLE createCpuLimitJob(uint32_t cpuLimitPercent) {
    uint32_t rate = std::clamp(cpuLimitPercent, 1u, 100u) * 100;
    std::wstring jobName = L"RAMFlux_CpuLimit_" + std::to_wstring(++s_jobCounter);
    HANDLE hJob = CreateJobObjectW(nullptr, jobName.c_str());
    if(!hJob) return nullptr;
    struct { DWORD ControlFlags; DWORD CpuRate; } cpuRate = {};
    cpuRate.ControlFlags = JOB_OBJECT_CPU_RATE_CONTROL_ENABLE | JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP;
    cpuRate.CpuRate = rate;
    if(!SetInformationJobObject(hJob, JobObjectCpuRateControlInformation, &cpuRate, sizeof(cpuRate))) {
        CloseHandle(hJob);
        return nullptr;
    }
    return hJob;
}
bool assignProcessToJob(HANDLE hJob, uint32_t pid) {
    if(!hJob) return false;
    HANDLE hProcess = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, pid);
    if(!hProcess) {
        ScopedPrivilege _priv(SE_DEBUG_NAME);
        hProcess = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, pid);
    }
    if(!hProcess) return false;
    BOOL ok = AssignProcessToJobObject(hJob, hProcess);
    CloseHandle(hProcess);
    return ok != FALSE;
}
namespace {
const GUID GUID_PROCESSOR_SUBGROUP =
    {0x54533251,0x82be,0x4824,{0x96,0xc1,0x47,0xb6,0x0b,0x74,0x0d,0x00}};
const GUID GUID_CORE_PARKING_MIN_CORES =
    {0x0cc5b647,0xc1df,0x4637,{0x89,0x1a,0xde,0xc3,0x5c,0x31,0x85,0x83}};
using PowerWriteIndexFn = DWORD (WINAPI*)(HKEY, const GUID*, const GUID*, const GUID*, DWORD);
using PowerReadIndexFn = DWORD (WINAPI*)(HKEY, const GUID*, const GUID*, const GUID*, DWORD*);
static PowerWriteIndexFn s_PowerWriteACValueIndex = nullptr;
static PowerWriteIndexFn s_PowerWriteDCValueIndex = nullptr;
static PowerReadIndexFn s_PowerReadDCValueIndex = nullptr;
static PowerReadIndexFn s_PowerReadACValueIndex = nullptr;
static std::atomic<bool> s_powerWriteCached{false};
bool cachePowerWriteApi() {
    if(s_powerWriteCached.load(std::memory_order_acquire)) return s_PowerWriteACValueIndex != nullptr;
    if(!cachePowerApi()) return false;
    s_PowerWriteACValueIndex = (PowerWriteIndexFn)GetProcAddress(s_powrprof, "PowerWriteACValueIndex");
    s_PowerWriteDCValueIndex = (PowerWriteIndexFn)GetProcAddress(s_powrprof, "PowerWriteDCValueIndex");
    s_PowerReadDCValueIndex = (PowerReadIndexFn)GetProcAddress(s_powrprof, "PowerReadDCValueIndex");
    s_PowerReadACValueIndex = (PowerReadIndexFn)GetProcAddress(s_powrprof, "PowerReadACValueIndex");
    bool ok = s_PowerWriteACValueIndex != nullptr;
    if(ok) s_powerWriteCached.store(true, std::memory_order_release);
    return ok;
}
}
bool setCoreParkingMinCores(uint32_t percent) {
    std::lock_guard<std::mutex> lock(s_powerMutex);
    if(!cachePowerWriteApi()) return false;
    GUID* pActive = nullptr;
    if(s_PowerGetActiveScheme(nullptr, &pActive) != 0 || !pActive) return false;
    GUID active = *pActive;
    if(s_PowerFreeMemory) s_PowerFreeMemory((PVOID*)&pActive);
    DWORD value = std::min(percent, 100u);
    if(s_PowerWriteACValueIndex(nullptr, &active, &GUID_PROCESSOR_SUBGROUP, &GUID_CORE_PARKING_MIN_CORES, value) != 0)
        return false;
    if(s_PowerWriteDCValueIndex) {
        s_PowerWriteDCValueIndex(nullptr, &active, &GUID_PROCESSOR_SUBGROUP, &GUID_CORE_PARKING_MIN_CORES, value);
    }
    s_PowerSetActiveScheme(nullptr, &active);
    return true;
}
uint32_t getCoreParkingMinCores() {
    std::lock_guard<std::mutex> lock(s_powerMutex);
    if(!cachePowerWriteApi()) return 100;
    GUID* pActive = nullptr;
    if(s_PowerGetActiveScheme(nullptr, &pActive) != 0 || !pActive) return 100;
    GUID active = *pActive;
    if(s_PowerFreeMemory) s_PowerFreeMemory((PVOID*)&pActive);
    DWORD value = 100;
    if(s_PowerReadACValueIndex) {
        s_PowerReadACValueIndex(nullptr, &active, &GUID_PROCESSOR_SUBGROUP, &GUID_CORE_PARKING_MIN_CORES, &value);
    }
    return value;
}
} // namespace RAMFlux::NtApi
