// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "MemoryQoS.h"
#include "ntapi/FluxNTAPI.h"
#include "process/ProcessCache.h"
#include "telemetry/MemorySnapshot.h"
#include "core/Logger.h"
#include "shared/ProcessUtils.h"
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <unordered_set>
namespace RAMFlux::QoS {
using Core::Logger;

static bool isCriticalQosProcess(const std::wstring& name) {
    return ProcessUtils::isKnownCriticalProcess(name);
}

MemoryQoS::MemoryQoS() {
    m_lastEnforce = std::chrono::steady_clock::now();
}
bool MemoryQoS::matchPattern(const std::wstring& name,
    const std::wstring& pattern) const
{
    if(pattern.empty()) return false;
    if(pattern.back() == L'*') {
        std::wstring prefix = pattern.substr(0, pattern.size() - 1);
        if(name.size() < prefix.size()) return false;
        return _wcsnicmp(name.c_str(), prefix.c_str(), prefix.size()) == 0;
    }
    return _wcsicmp(name.c_str(), pattern.c_str()) == 0;
}
void MemoryQoS::applyRule(uint32_t pid, const std::wstring& name,
    const QoSRule& rule, QoSEnforcement& enforcement)
{
    bool needsFirewall = (rule.maxWorkingSetBytes > 0) || (rule.killOnViolation);
    bool needsAction = needsFirewall || (rule.pagePriority >= 0) ||
        (rule.ioPriority >= 0) || rule.efficiencyMode;
    if(!needsAction) return;
    if(needsFirewall) {
        auto existing = NtApi::getProcessMemoryFirewallRule(pid);
        uint64_t limit = rule.maxWorkingSetBytes;
        if(rule.killOnViolation && limit == 0)
            limit = 1024ULL * 1024 * 1024;
        if(!existing.active || existing.maxWorkingSetBytes != limit ||
            existing.killOnViolation != rule.killOnViolation) {
            if(NtApi::setProcessMemoryLimit(pid, limit, rule.killOnViolation))
                enforcement.actionsTaken++;
        }
    }
    if(rule.pagePriority >= 0) {
        int current = NtApi::getProcessPagePriority(pid);
        if(current != rule.pagePriority) {
            auto& saved = m_qosApplied[pid];
            if(saved.processName.empty()) { saved.originalPagePriority = current; saved.processName = name; }
            if(NtApi::setProcessPagePriority(pid, rule.pagePriority))
                enforcement.actionsTaken++;
        }
    }
    if(rule.ioPriority >= 0) {
        int current = NtApi::getProcessIoPriority(pid);
        if(current != rule.ioPriority) {
            auto& saved = m_qosApplied[pid];
            if(saved.processName.empty()) { saved.originalIoPriority = current; saved.processName = name; }
            if(NtApi::setProcessIoPriority(pid,
                static_cast<uint32_t>(rule.ioPriority)))
                enforcement.actionsTaken++;
        }
    }
    if(rule.efficiencyMode) {
        auto& saved = m_qosApplied[pid];
        if(saved.processName.empty()) saved.processName = name;
        saved.efficiencyApplied = true;
        if(NtApi::setProcessEfficiencyMode(pid, true))
            enforcement.actionsTaken++;
    }
    enforcement.rulesApplied++;
}
QoSEnforcement MemoryQoS::enforce(const Telemetry::MemorySnapshot& snap) {
    QoSEnforcement enforcement;
    if(!m_enabled) return enforcement;
    auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(m_mtx);
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        now - m_lastEnforce).count();
    if(elapsed < ENFORCE_INTERVAL_MS) return m_lastEnforcement;
    m_lastEnforce = now;
    if(m_rules.empty()) {
        m_lastEnforcement = enforcement;
        return enforcement;
    }
    enforcement.totalRules = static_cast<int>(m_rules.size());
    auto entries = Process::ProcessCache::instance().processes();
    std::unordered_set<uint32_t> matchedPids;
    for(const auto& rule : m_rules) {
        if(!rule.active) continue;
        for(const auto& e : entries) {
            if(e.pid <= 4 || e.pid == GetCurrentProcessId()) continue;
            if(isCriticalQosProcess(e.name)) continue;
            if(!matchPattern(e.name, rule.processPattern)) continue;
            matchedPids.insert(e.pid);
            applyRule(e.pid, e.name, rule, enforcement);
            if(rule.minWorkingSetBytes > 0 &&
                e.workingSet < rule.minWorkingSetBytes) {
                QoSViolation v;
                v.pid = e.pid;
                v.processName = e.name;
                v.reason = "working_set_below_minimum (" +
                    std::to_string(e.workingSet / 1024 / 1024) +
                    "MB < " +
                    std::to_string(rule.minWorkingSetBytes / 1024 / 1024) +
                    "MB)";
                v.time = now;
                enforcement.activeViolations.push_back(v);
                enforcement.violationsFound++;
            }
            if(rule.maxCommitBytes > 0 &&
                e.privateUsage > rule.maxCommitBytes) {
                QoSViolation v;
                v.pid = e.pid;
                v.processName = e.name;
                v.reason = "commit_exceeded_maximum (" +
                    std::to_string(e.privateUsage / 1024 / 1024) +
                    "MB > " +
                    std::to_string(rule.maxCommitBytes / 1024 / 1024) +
                    "MB)";
                v.time = now;
                if(rule.killOnViolation) {
                    // Never terminate a critical system process: TerminateProcess on
                    // lsass/csrss/winlogon/svchost bugchecks the machine.
                    if(e.pid <= 4 || e.pid == GetCurrentProcessId()
                        || isCriticalQosProcess(e.name)) {
                        v.reason += " [KILL BLOCKED: critical process]";
                        Logger::instance().warn("[MemoryQoS] Blocked termination of critical process (PID "
                            + std::to_string(e.pid) + ")");
                    } else {
                        HANDLE hProcess = OpenProcess(
                            PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE, FALSE, e.pid);
                        if(hProcess) {
                            wchar_t curPath[MAX_PATH]; DWORD sz = MAX_PATH;
                            bool nameOk = QueryFullProcessImageNameW(hProcess, 0, curPath, &sz);
                            if(nameOk) {
                                std::wstring cur(curPath);
                                auto pos = cur.find_last_of(L"\\/");
                                std::wstring curName = (pos != std::wstring::npos) ? cur.substr(pos+1) : cur;
                                if(_wcsicmp(curName.c_str(), e.name.c_str())==0) {
                                    TerminateProcess(hProcess, 1);
                                    v.reason += " [KILLED]";
                                    enforcement.actionsTaken++;
                                }
                            }
                            CloseHandle(hProcess);
                        }
                    }
                }
                enforcement.activeViolations.push_back(v);
                enforcement.violationsFound++;
            }
        }
    }
    for(auto it = m_qosApplied.begin(); it != m_qosApplied.end(); ) {
        if(matchedPids.find(it->first) == matchedPids.end()) {
            revertQosState(it->first, it->second);
            it = m_qosApplied.erase(it);
        } else ++it;
    }
    m_lastEnforcement = enforcement;
    if(enforcement.actionsTaken > 0 || enforcement.violationsFound > 0) {
        Logger::instance().info(std::string("[MemoryQoS] Enforce: ")
            + std::to_string(enforcement.rulesApplied) + " rules, "
            + std::to_string(enforcement.actionsTaken) + " actions, "
            + std::to_string(enforcement.violationsFound) + " violations");
    }
    return enforcement;
}
void MemoryQoS::revertQosState(uint32_t pid, QosSavedState& st) {
    HANDLE h = OpenProcess(PROCESS_SET_INFORMATION | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!h) return;
    if(!st.processName.empty() && !ProcessUtils::verifyProcessName(h, st.processName)) {
        CloseHandle(h);
        return;
    }
    NtApi::setProcessPagePriority(pid, st.originalPagePriority);
    NtApi::setProcessIoPriority(pid, static_cast<uint32_t>(st.originalIoPriority));
    if(st.efficiencyApplied) NtApi::setProcessEfficiencyMode(pid, false);
    CloseHandle(h);
}
void MemoryQoS::revertAllQos() {
    for(auto& kv : m_qosApplied) revertQosState(kv.first, kv.second);
    m_qosApplied.clear();
}
void MemoryQoS::addRule(const QoSRule& rule) {
    if(rule.processPattern.empty()) return;
    if(rule.processPattern == L"*") return;
    // Reject patterns that would match every process (empty prefix)
    if(rule.processPattern.size() == 1) return;
    std::lock_guard<std::mutex> lock(m_mtx);
    m_rules.push_back(rule);
}
bool MemoryQoS::removeRule(size_t index) {
    std::lock_guard<std::mutex> lock(m_mtx);
    if(index >= m_rules.size()) return false;
    m_rules.erase(m_rules.begin() + static_cast<ptrdiff_t>(index));
    return true;
}
void MemoryQoS::clearRules() {
    std::lock_guard<std::mutex> lock(m_mtx);
    revertAllQos();
    m_rules.clear();
}
std::vector<QoSRule> MemoryQoS::rules() const {
    std::lock_guard<std::mutex> lock(m_mtx);
    return m_rules;
}
QoSEnforcement MemoryQoS::lastEnforcement() const {
    std::lock_guard<std::mutex> lock(m_mtx);
    return m_lastEnforcement;
}
void MemoryQoS::reset() {
    std::lock_guard<std::mutex> lock(m_mtx);
    revertAllQos();
    m_rules.clear();
    m_lastEnforcement = {};
}
void MemoryQoS::setEnabled(bool enabled) {
    if(!enabled) {
        std::lock_guard<std::mutex> lock(m_mtx);
        revertAllQos();
    }
    m_enabled = enabled;
}
bool MemoryQoS::isEnabled() const { return m_enabled.load(); }
} // namespace RAMFlux::QoS
