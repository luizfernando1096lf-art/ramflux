// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#include "ProcessSuspender.h"
#include "core/Logger.h"
#include "core/FluxCore.h"
#include "gamemode/FluxGameMode.h"
#include "ntapi/FluxNTAPI.h"
#include "process/ProcessCache.h"
#include "shared/ProcessUtils.h"
#include <algorithm>
namespace RAMFlux::Scheduler {
using RAMFlux::Core::Logger;
ProcessSuspender::ProcessSuspender() {
    m_selfPid = GetCurrentProcessId();
    m_lastUpdate = std::chrono::steady_clock::now();
}
ProcessSuspender::~ProcessSuspender() { reset(); }
void ProcessSuspender::setEnabled(bool enabled) {
    m_enabled.store(enabled);
    if(!enabled) reset();
    Logger::instance().info(std::string("[ProcessSuspender] ") + (enabled ? "enabled" : "disabled"));
}
bool ProcessSuspender::isEnabled() const { return m_enabled.load(); }
void ProcessSuspender::setSuspendThresholdMB(uint64_t mb) { m_suspendThresholdMB.store(mb); }
uint64_t ProcessSuspender::suspendThresholdMB() const { return m_suspendThresholdMB.load(); }
void ProcessSuspender::setMinIdleSeconds(int seconds) { m_minIdleSeconds.store(std::max(10, seconds)); }
int ProcessSuspender::minIdleSeconds() const { return m_minIdleSeconds.load(); }
void ProcessSuspender::setMaxSuspendedCount(int count) { m_maxSuspendedCount.store(std::max(1, count)); }
int ProcessSuspender::maxSuspendedCount() const { return m_maxSuspendedCount.load(); }
int ProcessSuspender::suspendedCount() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return static_cast<int>(m_suspended.size());
}
std::vector<uint32_t> ProcessSuspender::suspendedPids() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<uint32_t> pids;
    pids.reserve(m_suspended.size());
    for(const auto& [pid, _] : m_suspended) pids.push_back(pid);
    return pids;
}
void ProcessSuspender::addExemptPid(uint32_t pid) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if(std::find(m_exemptPids.begin(), m_exemptPids.end(), pid) == m_exemptPids.end()) {
        m_exemptPids.push_back(pid);
    }
}
void ProcessSuspender::clearExemptPids() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_exemptPids.clear();
}
bool ProcessSuspender::shouldSuspend(uint32_t pid, const std::wstring& name, uint64_t wsBytes, uint64_t idleSeconds) const {
    if(pid == m_selfPid || pid <= 4) return false;
    if(std::find(m_exemptPids.begin(), m_exemptPids.end(), pid) != m_exemptPids.end()) return false;
    if(wsBytes < m_suspendThresholdMB.load() * 1024ULL * 1024ULL) return false;
    if(idleSeconds < static_cast<uint64_t>(m_minIdleSeconds.load())) return false;
    std::wstring exe = name;
    for(auto& c : exe) c = towlower(c);
    if(exe.find(L"ramflux") != std::wstring::npos) return false;
    if(exe.find(L"svchost") != std::wstring::npos) return false;
    if(exe.find(L"system") != std::wstring::npos) return false;
    if(exe.find(L"csrss") != std::wstring::npos) return false;
    if(exe.find(L"winlogon") != std::wstring::npos) return false;
    if(exe.find(L"services") != std::wstring::npos) return false;
    if(exe.find(L"lsass") != std::wstring::npos) return false;
    if(exe.find(L"wininit") != std::wstring::npos) return false;
    if(exe.find(L"explorer") != std::wstring::npos) return false;
    if(exe.find(L"taskbar") != std::wstring::npos) return false;
    if(exe.find(L"startmenu") != std::wstring::npos) return false;
    if(exe.find(L"ctfmon") != std::wstring::npos) return false;
    if(exe.find(L"spoolsv") != std::wstring::npos) return false;
    if(exe.find(L"securityhealth") != std::wstring::npos) return false;
    if(exe.find(L"msmpeng") != std::wstring::npos) return false;
    if(exe.find(L"widgets") != std::wstring::npos) return false;
    return true;
}
void ProcessSuspender::cleanupZombies() {
    std::vector<uint32_t> zombies;
    for(const auto& [pid, _] : m_suspended) {
        if(!NtApi::isProcessRunning(pid)) zombies.push_back(pid);
    }
    for(uint32_t pid : zombies) {
        m_suspended.erase(pid);
        Logger::instance().debug(std::string("[ProcessSuspender] Removed zombie PID ") + std::to_string(pid));
    }
}
void ProcessSuspender::update(double pressureScore, uint64_t freeRamMB) {
    if(!m_enabled.load()) return;
    std::lock_guard<std::mutex> lock(m_mutex);
    cleanupZombies();
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastUpdate).count();
    if(elapsed < UPDATE_INTERVAL_MS) return;
    m_lastUpdate = now;
    bool underPressure = (pressureScore > 70.0 && freeRamMB < m_suspendThresholdMB.load());
    auto* gameMode = dynamic_cast<GameMode::FluxGameMode*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxGameMode"));
    DWORD gamePid = gameMode ? gameMode->currentGamePid() : 0;
    if(!underPressure) {
        if(!m_suspended.empty()) {
            std::vector<uint32_t> ready;
            for(auto& kv : m_suspended) {
                uint32_t pid = kv.first;
                auto suspendTime = kv.second.first;
                auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - suspendTime).count();
                if(elapsed >= MIN_SUSPEND_DURATION_MS) {
                    ready.push_back(pid);
                }
            }
            if(!ready.empty()) {
                Logger::instance().info(std::string("[ProcessSuspender] Pressure normal, resuming ")
                    + std::to_string(ready.size()) + " processes (min suspend elapsed)");
                for(uint32_t pid : ready) {
                    auto it = m_suspended.find(pid);
                    if(it == m_suspended.end()) continue;
                    if(!ProcessUtils::verifyProcessById(pid, it->second.second)) {
                        // Old process exited or PID was reused: drop the stale entry.
                        m_suspended.erase(it);
                        continue;
                    }
                    if(NtApi::resumeProcessById(pid)) {
                        m_suspended.erase(pid);
                        Logger::instance().info(std::string("[ProcessSuspender] Resumed PID ") + std::to_string(pid));
                    }
                }
            }
            // Keep the "was under pressure" flag set while any process is still suspended
            // (for example before MIN_SUSPEND_DURATION_MS elapsed) so the next update retries.
            m_wasUnderPressure = !m_suspended.empty();
            return;
        }
        m_wasUnderPressure = false;
        return;
    }
    m_wasUnderPressure = true;
    if(static_cast<int>(m_suspended.size()) >= m_maxSuspendedCount.load()) return;
    auto entries = Process::ProcessCache::instance().processes();
    std::vector<std::tuple<uint32_t, uint64_t, std::wstring>> candidates;
    for(const auto& e : entries) {
        if(e.pid == m_selfPid || e.pid <= 4 || e.pid == gamePid) continue;
        if(m_suspended.find(e.pid) != m_suspended.end()) continue;
        // Unknown last-change time (zero) must not be treated as "idle since boot".
        if(e.lastWsChangeTime.time_since_epoch().count() <= 0) continue;
        auto idleSec = std::chrono::duration_cast<std::chrono::seconds>(
            now - e.lastWsChangeTime).count();
        if(!shouldSuspend(e.pid, e.name, e.workingSet, static_cast<uint64_t>(idleSec))) continue;
        candidates.emplace_back(e.pid, e.workingSet, e.name);
    }
    std::sort(candidates.begin(), candidates.end(),
        [](const auto& a, const auto& b) { return std::get<1>(a) > std::get<1>(b); });
    int remaining = m_maxSuspendedCount.load() - static_cast<int>(m_suspended.size());
    int suspended = 0;
    for(size_t i = 0; i < candidates.size() && suspended < remaining; ++i) {
        uint32_t pid = std::get<0>(candidates[i]);
        std::wstring pname = std::get<2>(candidates[i]);
        if(!ProcessUtils::verifyProcessById(pid, pname)) continue;
        if(NtApi::suspendProcessById(pid)) {
            m_suspended[pid] = {now, pname};
            m_totalSuspended++;
            suspended++;
            Logger::instance().info(std::string("[ProcessSuspender] Suspended PID ")
                + std::to_string(pid) + " (" + std::to_string(std::get<1>(candidates[i]) / (1024*1024)) + "MB)");
        }
    }
    if(suspended > 0) {
        Logger::instance().info(std::string("[ProcessSuspender] Suspended ") + std::to_string(suspended)
            + " processes, total suspended: " + std::to_string(m_suspended.size()));
    }
}
void ProcessSuspender::reset() {
    std::lock_guard<std::mutex> lock(m_mutex);
    for(auto& kv : m_suspended) {
        uint32_t pid = kv.first;
        // If the process is gone or the PID was reused, there is nothing to resume.
        if(!ProcessUtils::verifyProcessById(pid, kv.second.second)) {
            Logger::instance().debug(std::string("[ProcessSuspender] Dropping stale suspended PID ") + std::to_string(pid) + " (reset)");
            continue;
        }
        if(NtApi::resumeProcessById(pid)) {
            Logger::instance().debug(std::string("[ProcessSuspender] Resumed PID ") + std::to_string(pid) + " (reset)");
        }
    }
    m_suspended.clear();
    m_wasUnderPressure = false;
}
} // namespace RAMFlux::Scheduler