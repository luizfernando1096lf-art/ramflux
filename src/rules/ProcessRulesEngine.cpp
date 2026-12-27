// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#include "ProcessRulesEngine.h"
#include "ntapi/FluxNTAPI.h"
#include "process/ProcessCache.h"
#include "core/Logger.h"
#include <QSettings>
#include <QDir>
#include <algorithm>
#include <cctype>
#include <unordered_map>
#include <unordered_set>
#include <mutex>
#include <windows.h>
#include "shared/ProcessUtils.h"
namespace {
static const wchar_t* CRITICAL_PROCESSES[] = {
    L"csrss.exe", L"wininit.exe", L"services.exe", L"lsass.exe",
    L"smss.exe", L"winlogon.exe", L"spoolsv.exe", L"lsm.exe",
    L"svchost.exe", L"dwm.exe",
};
static bool isCriticalProcess(const std::wstring& name) {
    // Shared deny-list (single source of truth) + the legacy local entries.
    if(RAMFlux::ProcessUtils::isKnownCriticalProcess(name)) return true;
    for(auto cp : CRITICAL_PROCESSES) {
        if(_wcsicmp(name.c_str(), cp) == 0) return true;
    }
    return false;
}
static std::unordered_map<uint32_t, std::pair<uint64_t, uint64_t>> s_prevCpuTimes;
static std::mutex s_cpuMutex;
static uint64_t s_prevSysKernel = 0, s_prevSysUser = 0;
static uint64_t getProcessCpuPercent(uint32_t pid) {
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if(!hProcess) return 0;
    FILETIME create{}, exit{}, kernel{}, user{};
    if(!GetProcessTimes(hProcess, &create, &exit, &kernel, &user)) {
        CloseHandle(hProcess);
        return 0;
    }
    CloseHandle(hProcess);
    FILETIME idle{}, sysKernel{}, sysUser{};
    if(!GetSystemTimes(&idle, &sysKernel, &sysUser)) {
        std::lock_guard<std::mutex> lock(s_cpuMutex);
        s_prevCpuTimes.erase(pid);
        return 0;
    }
    uint64_t kt = (static_cast<uint64_t>(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime;
    uint64_t ut = (static_cast<uint64_t>(user.dwHighDateTime) << 32) | user.dwLowDateTime;
    uint64_t sk = (static_cast<uint64_t>(sysKernel.dwHighDateTime) << 32) | sysKernel.dwLowDateTime;
    uint64_t su = (static_cast<uint64_t>(sysUser.dwHighDateTime) << 32) | sysUser.dwLowDateTime;
    std::lock_guard<std::mutex> lock(s_cpuMutex);
    if(s_prevCpuTimes.size() > 500) {
        // Prune dead PIDs or oldest half
        for(auto it = s_prevCpuTimes.begin(); it != s_prevCpuTimes.end(); ) {
            if(!RAMFlux::NtApi::isProcessRunning(it->first)) it = s_prevCpuTimes.erase(it);
            else ++it;
            if(s_prevCpuTimes.size() <= 250) break;
        }
        if(s_prevCpuTimes.size() > 500) {
            auto it = s_prevCpuTimes.begin();
            std::advance(it, 250);
            s_prevCpuTimes.erase(s_prevCpuTimes.begin(), it);
        }
    }
    auto it = s_prevCpuTimes.find(pid);
    if(it == s_prevCpuTimes.end()) {
        s_prevCpuTimes[pid] = {kt + ut, sk + su};
        return 0;
    }
    uint64_t curProc = kt + ut;
    uint64_t curSys = sk + su;
    if(curProc < it->second.first || curSys < it->second.second) {
        // PID reused or counters went backwards: reset baseline instead of underflowing.
        it->second = {curProc, curSys};
        return 0;
    }
    uint64_t procDelta = curProc - it->second.first;
    uint64_t sysDelta = curSys - it->second.second;
    it->second = {curProc, curSys};
    if(s_prevSysKernel == 0) { s_prevSysKernel = sk; s_prevSysUser = su; return 0; }
    if(sysDelta == 0) return 0;
    double pct = (static_cast<double>(procDelta) * 100.0) / static_cast<double>(sysDelta);
    if(pct < 0.0) pct = 0.0;
    if(pct > 100.0) pct = 100.0;
    return static_cast<uint64_t>(pct);
}
static bool setMemoryPriorityHandle(HANDLE hProcess, uint32_t priority) {
    if(!hProcess) return false;
    MEMORY_PRIORITY_INFORMATION mpi{};
    mpi.MemoryPriority = std::clamp<ULONG>(priority, 1u, 5u);
    return SetProcessInformation(hProcess, ProcessMemoryPriority, &mpi, sizeof(mpi)) != FALSE;
}
static bool setMemoryPriorityPid(uint32_t pid, uint32_t priority) {
    HANDLE h = OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid);
    if(!h) return false;
    bool ok = setMemoryPriorityHandle(h, priority);
    CloseHandle(h);
    return ok;
}
std::string ws2s(const std::wstring& ws) {
    if(ws.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    std::string s(len, 0);
    WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), static_cast<int>(ws.size()), s.data(), len, nullptr, nullptr);
    return s;
}
} // anonymous namespace

namespace RAMFlux::Rules {
using RAMFlux::Core::Logger;
bool ProcessRule::matches(const std::string& processName) const {
    if(processPattern.empty()) return false;
    if(processPattern.find('*') != std::string::npos) {
        std::string pat = processPattern, pn = processName;
        std::transform(pat.begin(), pat.end(), pat.begin(), ::tolower);
        std::transform(pn.begin(), pn.end(), pn.begin(), ::tolower);
        size_t pi = 0, ni = 0;
        size_t starPi = std::string::npos, starNi = 0;
        while (ni < pn.size()) {
            if (pi < pat.size() && pat[pi] == '*') {
                starPi = pi++;
                starNi = ni;
            } else if (pi < pat.size() && (pat[pi] == pn[ni] || pat[pi] == '?')) {
                ++pi; ++ni;
            } else if (starPi != std::string::npos) {
                pi = starPi + 1;
                ni = ++starNi;
            } else {
                return false;
            }
        }
        while (pi < pat.size() && pat[pi] == '*') ++pi;
        return pi == pat.size();
    }
    std::string a = processPattern, b = processName;
    std::transform(a.begin(), a.end(), a.begin(), ::tolower);
    std::transform(b.begin(), b.end(), b.begin(), ::tolower);
    return a == b;
}
ProcessRulesEngine::ProcessRulesEngine() = default;
ProcessRulesEngine::~ProcessRulesEngine() { shutdown(); }
bool ProcessRulesEngine::initialize() {
    loadRules();
    m_running = true;
    m_lastWatchdogCheck = std::chrono::steady_clock::now();
    m_watchdogThread = std::thread(&ProcessRulesEngine::watchdogLoop, this);
    Logger::instance().info("[ProcessRulesEngine] Initialized with " + std::to_string(m_rules.size()) + " rules");
    return true;
}
void ProcessRulesEngine::shutdown() {
    m_running = false;
    if(m_watchdogThread.joinable()) m_watchdogThread.join();
    std::vector<AppliedRule> toRevert;
    std::vector<uint32_t> toResume;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        toRevert = m_appliedRules;
        for(const auto& k : m_watchdogSuspended) toResume.push_back(k.first);
        m_watchdogSuspended.clear();
        m_watchdogTriggerTimes.clear();
        m_rules.clear();
        m_appliedRules.clear();
    }
    // Revert applied rules (priorities/affinity) and resume watchdog-suspended processes
    // before exiting so nothing is left altered/suspended.
    for(auto& ar : toRevert) revertAppliedRule(ar, ar.pid);
    uint32_t selfPid = GetCurrentProcessId();
    for(uint32_t pid : toResume) {
        if(pid > 4 && pid != selfPid) NtApi::resumeProcessById(pid);
    }
}
std::string ProcessRulesEngine::name() const { return "ProcessRulesEngine"; }
uint64_t ProcessRulesEngine::nextRuleId() { return m_nextRuleId++; }
bool ProcessRulesEngine::addRule(const ProcessRule& rule) {
    if(rule.processPattern.empty()) return false;
    ProcessRule r;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        r = rule;
        r.id = nextRuleId();
        m_rules.push_back(r);
    }
    persistRules();
    Logger::instance().info("[ProcessRulesEngine] Added rule #" + std::to_string(r.id) + " for " + r.processPattern);
    return true;
}
bool ProcessRulesEngine::removeRule(uint64_t ruleId) {
    std::vector<std::pair<uint32_t, AppliedRule>> toRevert;
    std::vector<uint32_t> toResume;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = std::find_if(m_rules.begin(), m_rules.end(),
            [ruleId](const ProcessRule& r) { return r.id == ruleId; });
        if(it == m_rules.end()) return false;
        for(auto& ar : m_appliedRules) {
            if(ar.ruleId == ruleId) {
                toRevert.push_back({ar.pid, ar});
            }
        }
        m_appliedRules.erase(std::remove_if(m_appliedRules.begin(), m_appliedRules.end(),
            [ruleId](const AppliedRule& ar) { return ar.ruleId == ruleId; }), m_appliedRules.end());
        for(auto sit = m_watchdogSuspended.begin(); sit != m_watchdogSuspended.end(); ) {
            if(sit->second == ruleId) { toResume.push_back(sit->first); sit = m_watchdogSuspended.erase(sit); }
            else ++sit;
        }
        for(auto tit = m_watchdogTriggerTimes.begin(); tit != m_watchdogTriggerTimes.end(); ) {
            if(tit->first.second == ruleId) tit = m_watchdogTriggerTimes.erase(tit);
            else ++tit;
        }
        m_rules.erase(it);
    }
    persistRules();
    for(auto& [pid, ar] : toRevert) {
        revertAppliedRule(ar, pid);
    }
    uint32_t selfPid = GetCurrentProcessId();
    for(uint32_t pid : toResume) {
        if(pid > 4 && pid != selfPid) NtApi::resumeProcessById(pid);
    }
    Logger::instance().info("[ProcessRulesEngine] Removed rule #" + std::to_string(ruleId));
    return true;
}
bool ProcessRulesEngine::setRuleEnabled(uint64_t ruleId, bool enabled) {
    std::vector<std::pair<uint32_t, AppliedRule>> toRevert;
    std::vector<uint32_t> toResume;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = std::find_if(m_rules.begin(), m_rules.end(),
            [ruleId](const ProcessRule& r) { return r.id == ruleId; });
        if(it == m_rules.end()) return false;
        it->enabled = enabled;
        if(!enabled) {
            for(const auto& ar : m_appliedRules) {
                if(ar.ruleId == ruleId) toRevert.push_back({ar.pid, ar});
            }
            m_appliedRules.erase(std::remove_if(m_appliedRules.begin(), m_appliedRules.end(),
                [ruleId](const AppliedRule& ar) { return ar.ruleId == ruleId; }), m_appliedRules.end());
            for(auto sit = m_watchdogSuspended.begin(); sit != m_watchdogSuspended.end(); ) {
                if(sit->second == ruleId) { toResume.push_back(sit->first); sit = m_watchdogSuspended.erase(sit); }
                else ++sit;
            }
            for(auto tit = m_watchdogTriggerTimes.begin(); tit != m_watchdogTriggerTimes.end(); ) {
                if(tit->first.second == ruleId) tit = m_watchdogTriggerTimes.erase(tit);
                else ++tit;
            }
        }
    }
    for(auto& [pid, ar] : toRevert) revertAppliedRule(ar, pid);
    uint32_t selfPid = GetCurrentProcessId();
    for(uint32_t pid : toResume) {
        if(pid > 4 && pid != selfPid) NtApi::resumeProcessById(pid);
    }
    persistRules();
    return true;
}
std::vector<ProcessRule> ProcessRulesEngine::allRules() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_rules;
}
int ProcessRulesEngine::activeRuleCount() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return static_cast<int>(m_appliedRules.size());
}
std::vector<ProcessRule> ProcessRulesEngine::watchdogRules() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<ProcessRule> result;
    for(const auto& r : m_rules) {
        if(r.isWatchdog() && r.enabled) result.push_back(r);
    }
    return result;
}
std::vector<ProcessRule> ProcessRulesEngine::persistentRules() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<ProcessRule> result;
    for(const auto& r : m_rules) {
        if(!r.isWatchdog() && r.enabled) result.push_back(r);
    }
    return result;
}
void ProcessRulesEngine::setEnabled(bool enabled) { m_enabled = enabled; }
void ProcessRulesEngine::setWatchdogEnabled(bool enabled) { m_watchdogEnabled = enabled; }
void ProcessRulesEngine::setCurrentWorkload(int workload) { m_currentWorkload = workload; }
int ProcessRulesEngine::currentWorkload() const { return m_currentWorkload.load(); }
bool ProcessRulesEngine::matchPattern(const std::string& processName, const std::string& pattern) const {
    if(pattern.empty() || processName.empty()) return false;
    if(pattern.find('*') != std::string::npos || pattern.find('?') != std::string::npos) {
        std::string pat = pattern, pn = processName;
        std::transform(pat.begin(), pat.end(), pat.begin(), ::tolower);
        std::transform(pn.begin(), pn.end(), pn.begin(), ::tolower);
        size_t pi = 0, ni = 0;
        size_t starPi = std::string::npos, starNi = 0;
        while (ni < pn.size()) {
            if (pi < pat.size() && pat[pi] == '*') {
                starPi = pi++;
                starNi = ni;
            } else if (pi < pat.size() && (pat[pi] == pn[ni] || pat[pi] == '?')) {
                ++pi; ++ni;
            } else if (starPi != std::string::npos) {
                pi = starPi + 1;
                ni = ++starNi;
            } else {
                return false;
            }
        }
        while (pi < pat.size() && pat[pi] == '*') ++pi;
        return pi == pat.size();
    }
    std::string a = processName, b = pattern;
    std::transform(a.begin(), a.end(), a.begin(), ::tolower);
    std::transform(b.begin(), b.end(), b.begin(), ::tolower);
    return a == b;
}
void ProcessRulesEngine::applyRulesToProcess(uint32_t pid, const std::string& processName) {
    if(!m_enabled.load()) return;
    std::vector<ProcessRule> toApply;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        toApply.reserve(m_rules.size());
        for(const auto& rule : m_rules) {
            if(!rule.enabled || rule.isWatchdog()) continue;
            if(!rule.matchesWorkload(static_cast<Constants::WorkloadType>(m_currentWorkload.load()))) continue;
            if(!matchPattern(processName, rule.processPattern)) continue;
            bool alreadyApplied = false;
            for(const auto& ar : m_appliedRules) {
                if(ar.ruleId == rule.id && ar.pid == pid) { alreadyApplied = true; break; }
            }
            if(alreadyApplied) continue;
            toApply.push_back(rule);
        }
    } // lock released before NTAPI calls
    for(const auto& rule : toApply) {
        uint64_t originalValue = getOriginalPriority(pid, rule.type);
        if(!applySingleRule(pid, rule)) continue;
        AppliedRule ar;
        ar.pid = pid;
        ar.type = rule.type;
        ar.originalValue = originalValue;
        ar.appliedAt = std::chrono::steady_clock::now();
        ar.ruleId = rule.id;
        ar.processName = processName;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            bool duplicate = false;
            for(const auto& existing : m_appliedRules) {
                if(existing.ruleId == rule.id && existing.pid == pid) { duplicate = true; break; }
            }
            if(!duplicate) m_appliedRules.push_back(ar);
        }
        Logger::instance().info("[ProcessRulesEngine] Applied rule #" + std::to_string(rule.id) + " to PID " + std::to_string(pid) + " (" + processName + ")");
    }
}
void ProcessRulesEngine::removeProcess(uint32_t pid) {
    std::vector<AppliedRule> toRevert;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        for(auto& ar : m_appliedRules) if(ar.pid == pid) toRevert.push_back(ar);
        m_appliedRules.erase(std::remove_if(m_appliedRules.begin(), m_appliedRules.end(),
            [pid](const AppliedRule& ar) { return ar.pid == pid; }), m_appliedRules.end());
    }
    for(auto& ar : toRevert) revertAppliedRule(ar, pid);
}
bool ProcessRulesEngine::applySingleRule(uint32_t pid, const ProcessRule& rule) {
    switch(rule.type) {
        case RuleType::CpuPriority:
            return NtApi::setProcessPriority(pid, static_cast<uint32_t>(rule.value));
        case RuleType::IoPriority:
            return NtApi::setProcessIoPriority(pid, static_cast<uint32_t>(rule.value));
        case RuleType::PagePriority:
            return NtApi::setProcessPagePriority(pid, static_cast<int>(rule.value));
        case RuleType::CpuAffinity:
            return NtApi::setProcessAffinity(pid, rule.value);
        case RuleType::MemoryPriority:
            return setMemoryPriorityPid(pid, static_cast<uint32_t>(rule.value));
        default: return false;
    }
}
void ProcessRulesEngine::revertAppliedRule(const AppliedRule& ar, uint32_t pid) {
    HANDLE hProcess = OpenProcess(PROCESS_SET_INFORMATION | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess) return;
    if(!ar.processName.empty() && !ProcessUtils::verifyProcessName(hProcess,
        std::wstring(ar.processName.begin(), ar.processName.end()))) {
        CloseHandle(hProcess);
        return;
    }
    switch(ar.type) {
        case RuleType::CpuPriority:
            SetPriorityClass(hProcess, static_cast<DWORD>(ar.originalValue));
            break;
        case RuleType::IoPriority:
            NtApi::setProcessIoPriority(hProcess, static_cast<uint32_t>(ar.originalValue));
            break;
        case RuleType::PagePriority:
            NtApi::setProcessPagePriority(hProcess, static_cast<int>(ar.originalValue));
            break;
        case RuleType::CpuAffinity:
            SetProcessAffinityMask(hProcess, static_cast<DWORD_PTR>(ar.originalValue));
            break;
        case RuleType::MemoryPriority:
            setMemoryPriorityHandle(hProcess, static_cast<uint32_t>(ar.originalValue));
            break;
        default: break;
    }
    CloseHandle(hProcess);
}
uint64_t ProcessRulesEngine::getOriginalPriority(uint32_t pid, RuleType type) {
    switch(type) {
        case RuleType::CpuPriority:
            return NtApi::getProcessPriority(pid);
        case RuleType::IoPriority:
            {
                int v = NtApi::getProcessIoPriority(pid);
                return v >= 0 ? static_cast<uint64_t>(v) : 2ULL; // default Normal if unqueryable
            }
        case RuleType::PagePriority:
            {
                int v = NtApi::getProcessPagePriority(pid);
                return v >= 0 ? static_cast<uint64_t>(v) : 5ULL; // default Normal if unqueryable
            }
        case RuleType::MemoryPriority:
            {
                HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
                if(!hProcess) return 5ULL;
                MEMORY_PRIORITY_INFORMATION mpi{};
                BOOL ok = GetProcessInformation(hProcess, ProcessMemoryPriority, &mpi, sizeof(mpi));
                CloseHandle(hProcess);
                return ok ? static_cast<uint64_t>(mpi.MemoryPriority) : 5ULL;
            }
        case RuleType::CpuAffinity:
            {
                HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
                if(!hProcess) return 0;
                DWORD_PTR procMask = 0, sysMask = 0;
                GetProcessAffinityMask(hProcess, &procMask, &sysMask);
                CloseHandle(hProcess);
                return static_cast<uint64_t>(procMask);
            }
        default:
            return 0;
    }
}
void ProcessRulesEngine::watchdogLoop() {
    constexpr int WATCHDOG_INTERVAL_MS = 5000;
    while(m_running.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(WATCHDOG_INTERVAL_MS));
        if(m_enabled.load()) {
            auto entries = Process::ProcessCache::instance().processes();
            for(const auto& entry : entries) {
                applyRulesToProcess(entry.pid, ws2s(entry.name));
            }
        }
        if(!m_watchdogEnabled.load()) continue;
        auto now = std::chrono::steady_clock::now();
        std::vector<ProcessRule> watchRules;
        std::vector<Process::ProcessEntry> entries;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            for(const auto& r : m_rules) {
                if(r.isWatchdog() && r.enabled) watchRules.push_back(r);
            }
        }
        if(watchRules.empty()) continue;
        // Prune stale trigger entries periodically
        if(m_watchdogTriggerTimes.size() > 1000 || m_watchdogSuspended.size() > 1000) {
            std::unordered_set<uint32_t> livePids;
            auto liveEntries = Process::ProcessCache::instance().processes();
            for(const auto& e : liveEntries) livePids.insert(e.pid);
            for(auto it = m_watchdogSuspended.begin(); it != m_watchdogSuspended.end(); ) {
                if(livePids.find(it->first) == livePids.end()) it = m_watchdogSuspended.erase(it);
                else ++it;
            }
            for(auto it = m_watchdogTriggerTimes.begin(); it != m_watchdogTriggerTimes.end(); ) {
                if(livePids.find(it->first.first) == livePids.end()) it = m_watchdogTriggerTimes.erase(it);
                else ++it;
                if(m_watchdogTriggerTimes.size() <= 500) break;
            }
            if(m_watchdogTriggerTimes.size() > 1000) {
                // Still too large — drop oldest half
                auto it = m_watchdogTriggerTimes.begin();
                std::advance(it, 500);
                m_watchdogTriggerTimes.erase(m_watchdogTriggerTimes.begin(), it);
            }
        }
        entries = Process::ProcessCache::instance().processes();
        int workload = m_currentWorkload.load();
        for(const auto& entry : entries) {
            for(const auto& rule : watchRules) {
                if(!rule.matchesWorkload(static_cast<Constants::WorkloadType>(workload))) continue;
                if(!matchPattern(ws2s(entry.name), rule.processPattern)) continue;
                uint64_t currentValue = 0;
                if(rule.type == RuleType::WatchdogMemory) {
                    currentValue = entry.workingSet / (1024 * 1024);
                } else if(rule.type == RuleType::WatchdogCpu) {
                    currentValue = getProcessCpuPercent(entry.pid);
                }
                if(currentValue <= rule.triggerThreshold) {
                    m_watchdogTriggerTimes.erase({entry.pid, rule.id});
                    continue;
                }
                auto triggerKey = std::make_pair(entry.pid, rule.id);
                auto it = m_watchdogTriggerTimes.find(triggerKey);
                if(it == m_watchdogTriggerTimes.end()) {
                    m_watchdogTriggerTimes[triggerKey] = now;
                    continue;
                }
                auto ruleAge = std::chrono::duration_cast<std::chrono::milliseconds>(now - it->second).count();
                if(ruleAge < rule.triggerDurationMs) continue;
                switch(rule.watchdogAction) {
                    case RuleAction::Terminate:
                        {
                            if(isCriticalProcess(entry.name)) {
                                Logger::instance().warn("[Watchdog] Blocked termination of critical process " + ws2s(entry.name) + " (PID " + std::to_string(entry.pid) + ") via rule #" + std::to_string(rule.id));
                                break;
                            }
                            HANDLE hProcess = OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.pid);
                            if(hProcess) {
                                if(ProcessUtils::verifyProcessName(hProcess, entry.name)) {
                                    TerminateProcess(hProcess, 1);
                                    Logger::instance().warn("[Watchdog] Terminated PID " + std::to_string(entry.pid) + " (" + ws2s(entry.name) + ") via rule #" + std::to_string(rule.id));
                                }
                                CloseHandle(hProcess);
                            }
                        }
                        break;
                    case RuleAction::SetCpuPriority:
                        NtApi::setProcessPriority(entry.pid, static_cast<uint32_t>(rule.value));
                        Logger::instance().info("[Watchdog] Set CPU priority of " + ws2s(entry.name) + " (PID " + std::to_string(entry.pid) + ") via rule #" + std::to_string(rule.id));
                        break;
                    case RuleAction::SetIoPriority:
                        NtApi::setProcessIoPriority(entry.pid, static_cast<uint32_t>(rule.value));
                        break;
                    case RuleAction::SetCpuAffinity:
                        NtApi::setProcessAffinity(entry.pid, rule.value);
                        break;
                    case RuleAction::SetPagePriority:
                        if(NtApi::setProcessPagePriority(entry.pid, static_cast<int>(rule.value))) {
                            Logger::instance().info("[Watchdog] Set page priority of " + ws2s(entry.name) + " (PID " + std::to_string(entry.pid) + ") via rule #" + std::to_string(rule.id));
                        }
                        break;
                    case RuleAction::SetMemoryPriority:
                        if(setMemoryPriorityPid(entry.pid, static_cast<uint32_t>(rule.value))) {
                            Logger::instance().info("[Watchdog] Set memory priority of " + ws2s(entry.name) + " (PID " + std::to_string(entry.pid) + ") via rule #" + std::to_string(rule.id));
                        }
                        break;
                    case RuleAction::Suspend:
                        {
                            if(isCriticalProcess(entry.name) || entry.pid <= 4
                                || entry.pid == GetCurrentProcessId()) {
                                Logger::instance().warn("[Watchdog] Blocked suspend of protected process "
                                    + ws2s(entry.name) + " (PID " + std::to_string(entry.pid) + ") via rule #"
                                    + std::to_string(rule.id));
                                break;
                            }
                            auto suspendKey = std::make_pair(entry.pid, rule.id);
                            if(m_watchdogSuspended.find(suspendKey) != m_watchdogSuspended.end()) {
                                // Already suspended by this rule: never nest NtSuspendProcess calls.
                                break;
                            }
                            if(NtApi::suspendProcessById(entry.pid)) {
                                m_watchdogSuspended.insert(suspendKey);
                                Logger::instance().warn("[Watchdog] Suspended PID "
                                    + std::to_string(entry.pid) + " (" + ws2s(entry.name)
                                    + ") via rule #" + std::to_string(rule.id));
                            }
                        }
                        break;
                    case RuleAction::Resume:
                        if(NtApi::resumeProcessById(entry.pid)) {
                            m_watchdogSuspended.erase(std::make_pair(entry.pid, rule.id));
                            Logger::instance().info("[Watchdog] Resumed PID "
                                + std::to_string(entry.pid) + " (" + ws2s(entry.name)
                                + ") via rule #" + std::to_string(rule.id));
                        }
                        break;
                    case RuleAction::Log:
                        Logger::instance().warn("[Watchdog] Rule #" + std::to_string(rule.id) + ": " + ws2s(entry.name) + " (PID " + std::to_string(entry.pid) + ") exceeded " + std::to_string(rule.triggerThreshold) + " (" + std::to_string(currentValue) + ")");
                        break;
                    case RuleAction::Restart:
                        {
                            // Restart kills the target: same critical guard as Terminate.
                            if(isCriticalProcess(entry.name) || entry.pid <= 4
                                || entry.pid == GetCurrentProcessId()) {
                                Logger::instance().warn("[Watchdog] Blocked restart of critical process (PID "
                                    + std::to_string(entry.pid) + ") via rule #" + std::to_string(rule.id));
                                break;
                            }
                            wchar_t exePath[MAX_PATH];
                            HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_TERMINATE, FALSE, entry.pid);
                            if(hProcess) {
                                if(ProcessUtils::verifyProcessName(hProcess, entry.name)) {
                                    DWORD pathLen = MAX_PATH;
                                    if(QueryFullProcessImageNameW(hProcess, 0, exePath, &pathLen)) {
                                        TerminateProcess(hProcess, 1);
                                        Logger::instance().warn("[Watchdog] Restarted " + ws2s(entry.name) + " (PID " + std::to_string(entry.pid) + ") via rule #" + std::to_string(rule.id));
                                        PROCESS_INFORMATION pi{};
                                        STARTUPINFOW si{};
                                        si.cb = sizeof(si);
                                        if(CreateProcessW(exePath, nullptr, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
                                            wchar_t newPath[MAX_PATH];
                                            DWORD newPathLen = MAX_PATH;
                                            HANDLE hNew = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pi.dwProcessId);
                                            if(!hNew || !QueryFullProcessImageNameW(hNew, 0, newPath, &newPathLen)) {
                                                TerminateProcess(pi.hProcess, 1);
                                                Logger::instance().warn("[Watchdog] Restart TOCTOU detected, terminated new PID " + std::to_string(pi.dwProcessId));
                                            }
                                            if(hNew) CloseHandle(hNew);
                                            CloseHandle(pi.hProcess);
                                            CloseHandle(pi.hThread);
                                        }
                                    }
                                }
                                CloseHandle(hProcess);
                            }
                        }
                        break;
                    default: break;
                }
                m_watchdogTriggerTimes.erase(triggerKey);
            }
        }
        m_lastWatchdogCheck = now;
    }
}
void ProcessRulesEngine::persistRules() {
    std::vector<ProcessRule> snap;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        snap = m_rules;
    }
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
    s.remove("processRules");
    s.beginWriteArray("processRules");
    for(size_t i = 0; i < snap.size(); ++i) {
        s.setArrayIndex(static_cast<int>(i));
        const auto& r = snap[i];
        s.setValue("pattern", QString::fromStdString(r.processPattern));
        s.setValue("type", static_cast<int>(r.type));
        s.setValue("value", static_cast<qint64>(r.value));
        s.setValue("enabled", r.enabled);
        s.setValue("triggerThreshold", static_cast<qint64>(r.triggerThreshold));
        s.setValue("triggerDurationMs", static_cast<int>(r.triggerDurationMs));
        s.setValue("action", static_cast<int>(r.watchdogAction));
        s.setValue("actionArg", QString::fromStdString(r.watchdogActionArg));
        s.setValue("id", static_cast<qint64>(r.id));
        s.setValue("workload", r.workloadCondition);
    }
    s.endArray();
}
void ProcessRulesEngine::loadRules() {
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
    m_enabled = s.value("rulesEnabled", true).toBool();
    m_watchdogEnabled = s.value("watchdogEnabled", true).toBool();
    int count = s.beginReadArray("processRules");
    for(int i = 0; i < count; ++i) {
        s.setArrayIndex(i);
        ProcessRule r;
        r.processPattern = s.value("pattern").toString().toStdString();
        if(r.processPattern.size() > 64) r.processPattern = r.processPattern.substr(0,64);
        if(r.processPattern == "*") r.processPattern.clear();
        r.type = static_cast<RuleType>(s.value("type", 0).toInt());
        r.value = static_cast<uint64_t>(std::max<qint64>(0, s.value("value", 0).toLongLong()));
        r.enabled = s.value("enabled", true).toBool();
        {
            qint64 v = s.value("triggerThreshold", 0).toLongLong();
            if(v < 0) v = 0;
            if(v > 1000000) v = 1000000;
            r.triggerThreshold = static_cast<uint32_t>(v);
        }
        {
            qint64 v = s.value("triggerDurationMs", 0).toLongLong();
            if(v < 0) v = 0;
            if(v > 3600000) v = 3600000;
            r.triggerDurationMs = static_cast<uint32_t>(v);
        }
        {
            int a = s.value("action", 0).toInt();
            if(a == static_cast<int>(RuleAction::Execute)) a = static_cast<int>(RuleAction::Log);
            constexpr int AMIN = static_cast<int>(RuleAction::None);
            constexpr int AMAX = static_cast<int>(RuleAction::Resume);
            r.watchdogAction = static_cast<RuleAction>(a >= AMIN && a <= AMAX ? a : AMIN);
        }
        {
            auto arg = s.value("actionArg").toString().toStdString();
            if(arg.size() > 256) arg = arg.substr(0,256);
            arg.erase(std::remove_if(arg.begin(), arg.end(), [](char c){ return c=='&'||c=='|'||c==';'||c=='$'||c=='`'; }), arg.end());
            r.watchdogActionArg = arg;
        }
        r.id = static_cast<uint64_t>(std::max<qint64>(0, s.value("id", 0).toLongLong()));
        r.workloadCondition = s.value("workload", 0).toInt();
        if(r.id >= m_nextRuleId.load()) m_nextRuleId.store(r.id + 1);
        if(!r.processPattern.empty()) m_rules.push_back(r);
    }
    s.endArray();
}
} // namespace RAMFlux::Rules
