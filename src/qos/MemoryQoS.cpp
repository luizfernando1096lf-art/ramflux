// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "MemoryQoS.h"
#include "ntapi/FluxNTAPI.h"
#include "process/ProcessCache.h"
#include "telemetry/MemorySnapshot.h"
#include "core/Logger.h"
#include "shared/ProcessUtils.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QString>
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <unordered_set>
namespace RAMFlux::QoS {
using Core::Logger;

static QJsonObject qosRuleToJson(const QoSRule& r) {
    QJsonObject o;
    o["pattern"] = QString::fromStdWString(r.processPattern);
    o["minWorkingSetBytes"] = static_cast<qint64>(r.minWorkingSetBytes);
    o["maxWorkingSetBytes"] = static_cast<qint64>(r.maxWorkingSetBytes);
    o["maxCommitBytes"] = static_cast<qint64>(r.maxCommitBytes);
    o["pagePriority"] = r.pagePriority;
    o["ioPriority"] = r.ioPriority;
    o["efficiencyMode"] = r.efficiencyMode;
    o["killOnViolation"] = r.killOnViolation;
    o["active"] = r.active;
    return o;
}

static bool qosRuleFromJson(const QJsonObject& o, QoSRule& r) {
    const QString pattern = o.value("pattern").toString().trimmed();
    if(pattern.isEmpty() || pattern == "*") return false;
    if(pattern.size() < 2 || static_cast<size_t>(pattern.size()) > MemoryQoS::MAX_PATTERN_LEN) return false;
    r = QoSRule{};
    r.processPattern = pattern.toStdWString();
    auto bytes = [&](const char* key) -> uint64_t {
        double v = o.value(key).toDouble(0.0);
        if(!(v > 0.0)) return 0;
        if(v > 1.0e15) v = 1.0e15;
        return static_cast<uint64_t>(v);
    };
    r.minWorkingSetBytes = bytes("minWorkingSetBytes");
    r.maxWorkingSetBytes = bytes("maxWorkingSetBytes");
    r.maxCommitBytes = bytes("maxCommitBytes");
    r.pagePriority = std::clamp(o.value("pagePriority").toInt(-1), -1, 7);
    r.ioPriority = std::clamp(o.value("ioPriority").toInt(-1), -1, 3);
    r.efficiencyMode = o.value("efficiencyMode").toBool(false);
    r.killOnViolation = o.value("killOnViolation").toBool(false);
    r.active = o.value("active").toBool(true);
    return true;
}

static bool isCriticalQosProcess(const std::wstring& name) {
    return ProcessUtils::isKnownCriticalProcess(name);
}

MemoryQoS::MemoryQoS() {
    // Allow the first enforce() to run immediately after construction.
    m_lastEnforce = std::chrono::steady_clock::time_point{};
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
            if(NtApi::setProcessMemoryLimit(pid, limit, rule.killOnViolation)) {
                auto& saved = m_qosApplied[pid];
                if(saved.processName.empty()) saved.processName = name;
                saved.firewallApplied = true;
                enforcement.actionsTaken++;
            }
        }
    }
    if(rule.pagePriority >= 0) {
        int current = NtApi::getProcessPagePriority(pid);
        if(current >= 0 && current != rule.pagePriority) {
            auto& saved = m_qosApplied[pid];
            if(saved.processName.empty()) saved.processName = name;
            if(!saved.pagePrioritySaved) { saved.originalPagePriority = current; saved.pagePrioritySaved = true; }
            if(NtApi::setProcessPagePriority(pid, rule.pagePriority))
                enforcement.actionsTaken++;
        }
    }
    if(rule.ioPriority >= 0) {
        int current = NtApi::getProcessIoPriority(pid);
        if(current >= 0 && current != rule.ioPriority) {
            auto& saved = m_qosApplied[pid];
            if(saved.processName.empty()) saved.processName = name;
            if(!saved.ioPrioritySaved) { saved.originalIoPriority = current; saved.ioPrioritySaved = true; }
            if(NtApi::setProcessIoPriority(pid,
                static_cast<uint32_t>(rule.ioPriority)))
                enforcement.actionsTaken++;
        }
    }
    if(rule.efficiencyMode) {
        auto& saved = m_qosApplied[pid];
        if(saved.processName.empty()) saved.processName = name;
        if(!saved.efficiencyApplied) {
            // Only apply when the current state is known, so revert restores the
            // real original state instead of unconditionally disabling it.
            const int currentEco = NtApi::getProcessEfficiencyMode(pid);
            if(currentEco >= 0 && currentEco != 1) {
                saved.originalEfficiency = (currentEco != 0);
                if(NtApi::setProcessEfficiencyMode(pid, true)) {
                    saved.efficiencyApplied = true;
                    enforcement.actionsTaken++;
                }
            }
        }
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
            if(revertQosState(it->first, it->second))
                it = m_qosApplied.erase(it);
            else
                ++it;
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
bool MemoryQoS::revertQosState(uint32_t pid, QosSavedState& st) {
    HANDLE h = OpenProcess(PROCESS_SET_INFORMATION | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!h) {
        if(NtApi::isProcessRunning(pid)) {
            // Process still alive but inaccessible (protected/elevated): keep state to retry.
            return false;
        }
        // Process is gone: release the firewall job entry (safe: closes without kill flag).
        if(st.firewallApplied) {
            if(!NtApi::releaseProcessMemoryLimit(pid)) return false; // retry later
            st.firewallApplied = false;
        }
        return true;
    }
    if(!st.processName.empty() && !ProcessUtils::verifyProcessName(h, st.processName)) {
        CloseHandle(h);
        // PID was reused by a different process: don't touch it, just drop old firewall entry.
        if(st.firewallApplied) {
            if(!NtApi::releaseProcessMemoryLimit(pid)) return false; // retry later
            st.firewallApplied = false;
        }
        return true;
    }
    // Release the job object safely before restoring anything else. If any call
    // fails, keep the remaining saved fields so a later enforce/revert retries
    // instead of leaking modified state forever.
    bool ok = true;
    if(st.firewallApplied) {
        if(NtApi::releaseProcessMemoryLimit(pid)) st.firewallApplied = false;
        else ok = false;
    }
    if(st.pagePrioritySaved) {
        if(NtApi::setProcessPagePriority(pid, st.originalPagePriority)) st.pagePrioritySaved = false;
        else ok = false;
    }
    if(st.ioPrioritySaved) {
        if(NtApi::setProcessIoPriority(pid, static_cast<uint32_t>(st.originalIoPriority)))
            st.ioPrioritySaved = false;
        else ok = false;
    }
    if(st.efficiencyApplied) {
        if(NtApi::setProcessEfficiencyMode(pid, st.originalEfficiency)) st.efficiencyApplied = false;
        else ok = false;
    }
    CloseHandle(h);
    return ok;
}
void MemoryQoS::revertAllQos() {
    for(auto it = m_qosApplied.begin(); it != m_qosApplied.end(); ) {
        if(revertQosState(it->first, it->second))
            it = m_qosApplied.erase(it);
        else
            ++it;
    }
}
void MemoryQoS::persistLocked() const {
    QJsonArray arr;
    for(const auto& r : m_rules) arr.append(qosRuleToJson(r));
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
    s.setValue("qosRules", QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)));
    s.setValue("qosEnabled", m_enabled.load());
    s.sync();
}
void MemoryQoS::saveRules() const {
    std::lock_guard<std::mutex> lock(m_mtx);
    persistLocked();
}
void MemoryQoS::loadRules() {
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
    const bool enabled = s.value("qosEnabled", true).toBool();
    QJsonArray arr;
    const QByteArray raw = s.value("qosRules").toString().toUtf8();
    if(!raw.isEmpty()) {
        auto doc = QJsonDocument::fromJson(raw);
        if(doc.isArray()) arr = doc.array();
    }
    std::lock_guard<std::mutex> lock(m_mtx);
    revertAllQos();
    m_rules.clear();
    m_lastEnforcement = {};
    m_lastEnforce = std::chrono::steady_clock::time_point{};
    for(const auto& v : arr) {
        if(static_cast<int>(m_rules.size()) >= MAX_RULES) break;
        if(!v.isObject()) continue;
        QoSRule r;
        if(qosRuleFromJson(v.toObject(), r)) m_rules.push_back(r);
    }
    m_enabled = enabled;
    if(!m_rules.empty()) {
        Logger::instance().info("[MemoryQoS] Loaded " + std::to_string(m_rules.size())
            + " persisted rule(s), enabled=" + (enabled ? "true" : "false"));
    }
}
void MemoryQoS::addRule(const QoSRule& rule) {
    if(rule.processPattern.empty()) return;
    if(rule.processPattern == L"*") return;
    // Reject patterns that would match every process (empty prefix)
    if(rule.processPattern.size() < 2 || rule.processPattern.size() > MAX_PATTERN_LEN) return;
    std::lock_guard<std::mutex> lock(m_mtx);
    if(static_cast<int>(m_rules.size()) >= MAX_RULES) return;
    m_rules.push_back(rule);
    persistLocked();
}
bool MemoryQoS::removeRule(size_t index) {
    std::lock_guard<std::mutex> lock(m_mtx);
    if(index >= m_rules.size()) return false;
    m_rules.erase(m_rules.begin() + static_cast<ptrdiff_t>(index));
    // Revert all currently applied state; remaining rules re-apply on next enforce.
    revertAllQos();
    m_lastEnforcement = {};
    persistLocked();
    return true;
}
void MemoryQoS::clearRules() {
    std::lock_guard<std::mutex> lock(m_mtx);
    revertAllQos();
    m_rules.clear();
    persistLocked();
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
    persistLocked();
}
void MemoryQoS::setEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(m_mtx);
    if(!enabled) revertAllQos();
    m_enabled = enabled;
    persistLocked();
}
bool MemoryQoS::isEnabled() const { return m_enabled.load(); }
} // namespace RAMFlux::QoS
