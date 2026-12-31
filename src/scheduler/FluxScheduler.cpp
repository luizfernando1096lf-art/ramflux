// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "FluxScheduler.h"
#include "core/EventBus.h"
#include "core/FluxCore.h"
#include "cleaner/FluxCleaner.h"
#include "optimizer/FluxOptimizer.h"
#include "telemetry/FluxTelemetry.h"
#include "ntapi/FluxNTAPI.h"
#include "process/ProcessCache.h"
#include "shared/ProcessUtils.h"
#include "gamemode/FluxGameMode.h"
#include "mining/FluxMiningMode.h"
#include "classifier/FluxClassifier.h"
#include "ai/HeuristicEngine.h"
#include "plugins/PluginManager.h"
#include "rules/ProcessRulesEngine.h"
#include "core/EventBus.h"
#include "core/Logger.h"
#include <windows.h>
#include <psapi.h>
#include <chrono>
#include <cwctype>
#include <unordered_set>

namespace {
static bool isCriticalRestoreName(const std::wstring& name) {
    std::wstring lower = name; for(auto& c: lower) c = std::towlower(c);
    return lower.find(L"svchost")!=std::wstring::npos || lower.find(L"csrss")!=std::wstring::npos
        || lower.find(L"winlogon")!=std::wstring::npos || lower.find(L"services")!=std::wstring::npos
        || lower.find(L"lsass")!=std::wstring::npos || lower.find(L"wininit")!=std::wstring::npos
        || lower.find(L"dwm")!=std::wstring::npos;
}
}
#include <thread>
#include <algorithm>
#include <exception>
namespace RAMFlux::Scheduler {
using RAMFlux::Core::Logger;
FluxScheduler::FluxScheduler() {
    m_lastScheduleCleanEpoch.store(std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_release);
    auto now = std::chrono::steady_clock::now();
    m_lastPowerPlanCheck = now;
    m_lastCompressionCheck = now;
    m_lastNumaCheck = now;
    m_lastWsTrimCheck = now;
    m_lastPageFileCheck = now;
    m_lastAdvancedCompressionCheck = now;
    m_lastClassificationCheck = now;
    m_lastCompressionTuningCheck = now;
    m_lastFirewallCheck = now;
    m_lastHfCheck = now;
    m_lastPredictiveCleanCheck = now;
    m_lastPredictiveCleanRun = now;
    m_lastStandbyCheck = now;
    m_lastFileCacheCheck = now;
}
FluxScheduler::~FluxScheduler() {    shutdown();
}
bool FluxScheduler::initialize() {    Logger::instance().info("[FluxScheduler] Initializing...");
    m_autoProfileLearner.load();
    if(!m_running.exchange(true)) {        m_thread = std::thread(&FluxScheduler::schedulerLoop, this);    }
    Logger::instance().info("[FluxScheduler] Scheduler thread started");
    return true;
}
void FluxScheduler::shutdown() {
    if(m_running.exchange(false)) {
        if(m_thread.joinable()) {
            m_thread.join();
        }
        m_cachedTelemetry = nullptr;
        m_cachedOptimizer = nullptr;
        m_cachedCleaner = nullptr;
        m_cachedPluginMgr = nullptr;
        m_cachedModuleTicks = 0;
        Logger::instance().info("[FluxScheduler] Shutdown complete");
    }
}
std::string FluxScheduler::name() const {
return "FluxScheduler";
}
void FluxScheduler::schedulerLoop() {
while(m_running) {
try {
    auto& core = Core::FluxCore::instance();
    if(++m_cachedModuleTicks >= MODULE_CACHE_REFRESH_TICKS || !m_cachedTelemetry || !m_cachedCleaner) {
        m_cachedTelemetry = dynamic_cast<Telemetry::FluxTelemetry*>(core.moduleManager().getModule("FluxTelemetry"));
        m_cachedOptimizer = dynamic_cast<Optimizer::FluxOptimizer*>(core.moduleManager().getModule("FluxOptimizer"));
        m_cachedCleaner = dynamic_cast<Cleaner::FluxCleaner*>(core.moduleManager().getModule("FluxCleaner"));
        m_cachedModuleTicks = 0;
    }
if(m_automationEnabled) {
    if(m_cachedTelemetry && m_cachedOptimizer && m_cachedCleaner) {
        auto snap = m_cachedTelemetry->lastSnapshot();
        if(m_cachedOptimizer->shouldOptimize(snap) && m_cachedCleaner->canClean()) {
            bool cleaned = m_cachedCleaner->adaptiveClean(snap);
            if(cleaned) Logger::instance().info("[FluxScheduler] Adaptive clean triggered");
        }
    } else {
        Logger::instance().warn("[FluxScheduler] Automation modules not available");
    }
}            if(m_scheduleEnabled) {                auto now = std::chrono::steady_clock::now();                auto lastCleanEpoch = m_lastScheduleCleanEpoch.load(std::memory_order_acquire);                auto lastClean = std::chrono::steady_clock::time_point(std::chrono::steady_clock::duration(lastCleanEpoch));                auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastClean).count();                if(elapsed >= m_scheduleIntervalMs.load()) {                    if(!m_cachedCleaner) {                        Logger::instance().warn("[FluxScheduler] FluxCleaner not available for schedule clean");                    } else if(m_cachedCleaner->canClean()) {                        m_cachedCleaner->deepClean();                        m_lastScheduleCleanEpoch.store(now.time_since_epoch().count(), std::memory_order_release);                        Logger::instance().info("[FluxScheduler] Scheduled clean triggered");                    }                }            }                        if(m_proBalanceEnabled && !m_batteryBoost.load()) {                applyProBalance();            }
            if(m_pagePriorityOrchestrationEnabled && !m_batteryBoost.load()) {
                applyPagePriorityOrchestration();
            }
            if(m_predictiveHfEnabled && !m_batteryBoost.load()) {
                applyPredictiveHardFaultManagement();
            }
            if(m_predictiveCleanEnabled && !m_batteryBoost.load()) {
                applyPredictiveClean();
            }
            if(m_iobandwidthEnabled && !m_batteryBoost.load()) {
                applyIoBandwidthThrottling();
            }
            if(m_hibernateEnabled && !m_batteryBoost.load()) {
                applyHibernateAssist();
            }
            {
                double dq = NtApi::getDiskQueueLength();
                bool high = (dq >= IoBandwidthThrottler::DEFAULT_DISK_QUEUE_THRESHOLD);
                if(high && !m_lastDiskQueueHigh) {
                    m_lastDiskQueueHigh = true;
                    Core::EventBus::instance().post(Constants::EventType::DiskQueueHigh);
                } else if(!high && m_lastDiskQueueHigh) {
                    m_lastDiskQueueHigh = false;
                    Core::EventBus::instance().post(Constants::EventType::DiskQueueNormalized);
                }
            }
            if(!m_batteryBoost.load()) {
                if(!m_cachedPluginMgr) {
                    m_cachedPluginMgr = dynamic_cast<Plugins::PluginManager*>(
                        Core::FluxCore::instance().moduleManager().getModule("PluginManager"));
                }
                if(m_cachedPluginMgr && m_cachedPluginMgr->isEnabled())
                    m_cachedPluginMgr->executeAll();
            }
            if(m_memoryFirewallEnabled && !m_batteryBoost.load()) {
                applyProcessMemoryFirewall();
            }
            if(m_standbyOrchestrationEnabled && !m_batteryBoost.load()) {
                applyStandbyOrchestration();
            }
            if(m_fileCacheTuningEnabled && !m_batteryBoost.load()) {
                applyFileCacheTuning();
            }
            if(m_numaOptimizationEnabled && !m_batteryBoost.load()) {
                applyNumaOptimization();
            }
            if(m_wsAgingTrimEnabled && !m_batteryBoost.load()) {
                applyWsAgingTrim();
            }
            applyCompressionTuning();
            if(m_pageFileAutoTuningEnabled && !m_batteryBoost.load()) {
                applyPageFileTuning();
            }
            applyAdvancedCompressionTuning();
            applyProcessClassification();
            applyAutoLearnedProfiles();
            m_cpuLimiter.update();
            applyResponsiveness();
            applyIoMonitor();
            applyPowerPlanAutomation();
            applyProcessSuspender();
            applyNetworkQoS();
        } catch (const std::exception& e) {            Logger::instance().error(std::string("[FluxScheduler] Error: ") + e.what());        } catch (...) {            Logger::instance().error("[FluxScheduler] Unknown error");        }        std::this_thread::sleep_for(std::chrono::milliseconds(m_intervalMs.load()));    }}
void FluxScheduler::setAutomationEnabled(bool enabled) {    m_automationEnabled.store(enabled);
    Logger::instance().info(std::string("[FluxScheduler] Automation ")        + (enabled ? "enabled" : "disabled"));
}
bool FluxScheduler::isAutomationEnabled() const {
return m_automationEnabled.load();
}
void FluxScheduler::setBatteryBoost(bool active) {
    if(!active && !m_batteryBoost.load()) return;
    if(active && !m_batteryBoost.load()) { m_originalIntervalMs.store(m_intervalMs.load()); }
    m_batteryBoost.store(active);
    if(active) {
        m_intervalMs.store(std::max(m_originalIntervalMs.load(), 15000));
        Core::EventBus::instance().post(Constants::EventType::BatteryLow);
        Logger::instance().info("[FluxScheduler] Battery boost enabled");
    } else {
        m_intervalMs.store(std::max(m_originalIntervalMs.load(), 1000));
        Core::EventBus::instance().post(Constants::EventType::BatteryNormalized);
        Logger::instance().info("[FluxScheduler] Battery boost disabled");
    }
}
void FluxScheduler::setIntervalMs(int ms) {    if(!m_batteryBoost.load()) {        m_intervalMs.store(std::max(1000, ms));    }
}
void FluxScheduler::setProBalanceEnabled(bool enabled) {    m_proBalanceEnabled.store(enabled);    if(!enabled) {        std::lock_guard<std::mutex> lock(m_proBalanceMutex);        for(auto it = m_restoredPriorities.begin(); it != m_restoredPriorities.end(); ) {            if(NtApi::setProcessPriority(it->first, it->second) || !NtApi::isProcessRunning(it->first))
                it = m_restoredPriorities.erase(it);
            else
                ++it;
        }    }    Logger::instance().info(std::string("[FluxScheduler] ProBalance ")        + (enabled ? "enabled" : "disabled"));
}
bool FluxScheduler::isProBalanceEnabled() const {
return m_proBalanceEnabled.load();
}
void FluxScheduler::setProBalanceMemoryMB(uint64_t mb) {    m_proBalanceMemMB.store(mb);
}
void FluxScheduler::setScheduleIntervalMs(int ms) {    m_scheduleIntervalMs.store(std::max(60000, ms));
}
int FluxScheduler::scheduleIntervalMs() const {    return m_scheduleIntervalMs.load();
}
void FluxScheduler::setScheduleEnabled(bool enabled) {    m_scheduleEnabled.store(enabled);    if(enabled) {        m_lastScheduleCleanEpoch.store(std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_release);    }
}
bool FluxScheduler::isScheduleEnabled() const {    return m_scheduleEnabled.load();
}
void FluxScheduler::applyProBalance() {    uint64_t thresholdBytes = m_proBalanceMemMB.load() * 1024ULL * 1024ULL;
    auto* gameMode = dynamic_cast<GameMode::FluxGameMode*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxGameMode"));
    DWORD gamePid = gameMode ? gameMode->currentGamePid() : 0;
    auto* miningMode = dynamic_cast<Mining::FluxMiningMode*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxMiningMode"));
    DWORD minerPid = miningMode ? miningMode->getMinerPid() : 0;
    auto entries = Process::ProcessCache::instance().processes();
    std::unordered_map<uint32_t, uint64_t> procMem;
    for(const auto& e : entries) {
        if(e.pid == gamePid || e.pid == minerPid) continue;
        if(isCriticalRestoreName(e.name)) continue; // never lower protected system processes
        if(e.workingSet > thresholdBytes) {
            procMem[e.pid] = e.workingSet;
        }
    }
    std::lock_guard<std::mutex> lock(m_proBalanceMutex);
    for(auto& [pid, mem] : procMem) {                uint32_t currentPc = NtApi::getProcessPriority(pid);
        if(currentPc == NORMAL_PRIORITY_CLASS || currentPc == ABOVE_NORMAL_PRIORITY_CLASS || currentPc == HIGH_PRIORITY_CLASS) {            if(m_restoredPriorities.find(pid) == m_restoredPriorities.end()) {                m_restoredPriorities[pid] = currentPc;            }            if(NtApi::setProcessPriority(pid, BELOW_NORMAL_PRIORITY_CLASS)) {                Logger::instance().info(std::string("[FluxScheduler] ProBalance: lowered PID ") + std::to_string(pid) + " with " + std::to_string(mem / (1024*1024)) + " MB");            } else {                m_restoredPriorities.erase(pid);            }        }    }    std::vector<uint32_t> toRestore;    for(auto& [pid, originalPc] : m_restoredPriorities) {        if(procMem.find(pid) == procMem.end()) {            // Always restore the saved original priority (including critical names that
            // might have been recorded by an older build); skipping left them lowered forever.
            if(NtApi::setProcessPriority(pid, originalPc) || !NtApi::isProcessRunning(pid))
                toRestore.push_back(pid);
        }    }    for(uint32_t pid : toRestore) {        m_restoredPriorities.erase(pid);    }
}
void FluxScheduler::setPagePriorityOrchestrationEnabled(bool enabled) {
    m_pagePriorityOrchestrationEnabled.store(enabled);
    if(!enabled) {
        std::lock_guard<std::mutex> lock(m_pagePriorityMutex);
        for(auto it = m_restoredPagePriorities.begin(); it != m_restoredPagePriorities.end(); ) {
            // Restore unconditionally (no critical-name skip): saved values are the true originals.
            if(NtApi::setProcessPagePriority(it->first, it->second) || !NtApi::isProcessRunning(it->first))
                it = m_restoredPagePriorities.erase(it);
            else
                ++it;
        }
    }
    Logger::instance().info(std::string("[FluxScheduler] Page priority orchestration ")
        + (enabled ? "enabled" : "disabled"));
}
bool FluxScheduler::isPagePriorityOrchestrationEnabled() const {
    return m_pagePriorityOrchestrationEnabled.load();
}
void FluxScheduler::applyPagePriorityOrchestration() {
    auto compInfo = NtApi::getCompressionInfo();
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastCompressionCheck).count();
    if(elapsed < 10000) return;
    m_lastCompressionCheck = now;
    if(!compInfo.engineEnabled) return;
    uint64_t compressedSize = NtApi::getCompressedMemorySize();
    uint64_t totalData = NtApi::getCompressionTotalData();
    double ratio = (compressedSize > 0 && totalData > compressedSize)
        ? static_cast<double>(totalData) / compressedSize : 0.0;
    if(ratio > 0.0 && ratio < 1.2) {
        m_consecutiveInefficientSamples++;
    } else {
        m_consecutiveInefficientSamples = std::max(0, m_consecutiveInefficientSamples - 1);
    }
    bool inefficient = (m_consecutiveInefficientSamples >= 2);
    uint64_t thresholdBytes = 512ULL * 1024 * 1024;
    uint64_t highThresholdBytes = 2ULL * thresholdBytes;
    auto* gameMode = dynamic_cast<GameMode::FluxGameMode*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxGameMode"));
    DWORD gamePid = gameMode ? gameMode->currentGamePid() : 0;
    auto* miningMode = dynamic_cast<Mining::FluxMiningMode*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxMiningMode"));
    DWORD minerPid = miningMode ? miningMode->getMinerPid() : 0;
    auto entries = Process::ProcessCache::instance().processes();
    std::unordered_map<uint32_t, int> newPagePriorities;
    uint32_t selfPid = GetCurrentProcessId();
    if(inefficient) {
        for(const auto& e : entries) {
            if(e.pid == selfPid || e.pid <= 4 || e.pid == gamePid || e.pid == minerPid) continue;
            if(isCriticalRestoreName(e.name)) continue; // never lower protected system processes
            if(e.workingSet > highThresholdBytes) {
                newPagePriorities[e.pid] = Constants::PAGE_PRIORITY_LOW;
            } else if(e.workingSet > thresholdBytes) {
                newPagePriorities[e.pid] = Constants::PAGE_PRIORITY_BELOW_NORMAL;
            }
        }
    }
    std::lock_guard<std::mutex> lock(m_pagePriorityMutex);
    for(auto& [pid, newPp] : newPagePriorities) {
        if(m_restoredPagePriorities.find(pid) == m_restoredPagePriorities.end()) {
            int currentPp = NtApi::getProcessPagePriority(pid);
            m_restoredPagePriorities[pid] = (currentPp >= 0) ? currentPp : Constants::PAGE_PRIORITY_NORMAL;
        }
        NtApi::setProcessPagePriority(pid, newPp);
    }
    std::vector<uint32_t> toRestore;
    for(auto& [pid, originalPp] : m_restoredPagePriorities) {
        if(newPagePriorities.find(pid) == newPagePriorities.end()) {
            // Always restore the true original priority; don't drop state on a skipped restore.
            if(NtApi::setProcessPagePriority(pid, originalPp) || !NtApi::isProcessRunning(pid))
                toRestore.push_back(pid);
        }
    }
    for(uint32_t pid : toRestore) {
        m_restoredPagePriorities.erase(pid);
    }
    if(inefficient) {
        Logger::instance().info(std::string("[FluxScheduler] Compression ratio ") + std::to_string(ratio)
            + " inefficient, page priorities lowered for "
            + std::to_string(newPagePriorities.size()) + " processes");
    }
}
void FluxScheduler::setNumaOptimizationEnabled(bool enabled) {
    m_numaOptimizationEnabled.store(enabled);
    Logger::instance().info(std::string("[FluxScheduler] NUMA optimization ")
        + (enabled ? "enabled" : "disabled"));
}
bool FluxScheduler::isNumaOptimizationEnabled() const {
    return m_numaOptimizationEnabled.load();
}
void FluxScheduler::setWsAgingTrimEnabled(bool enabled) {
    m_wsAgingTrimEnabled.store(enabled);
    Logger::instance().info(std::string("[FluxScheduler] WS aging trim ")
        + (enabled ? "enabled" : "disabled"));
}
bool FluxScheduler::isWsAgingTrimEnabled() const {
    return m_wsAgingTrimEnabled.load();
}
void FluxScheduler::setWsAgingIdleSeconds(int seconds) {
    m_wsAgingIdleSeconds.store(std::max(10, seconds));
}
int FluxScheduler::wsAgingIdleSeconds() const {
    return m_wsAgingIdleSeconds.load();
}
void FluxScheduler::setWsAgingThresholdBytes(uint64_t bytes) {
    m_wsAgingThresholdBytes.store(bytes);
}
uint64_t FluxScheduler::wsAgingThresholdBytes() const {
    return m_wsAgingThresholdBytes.load();
}
void FluxScheduler::applyNumaOptimization() {
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastNumaCheck).count();
    if(elapsed < 60000) return;
    m_lastNumaCheck = now;
    auto numaInfo = NtApi::getNumaInfo();
    if(numaInfo.highestNode < 1) return;
    uint64_t maxMem = 0, minMem = UINT64_MAX;
    for(auto m : numaInfo.availableMemoryPerNode) {
        maxMem = std::max(maxMem, m);
        minMem = std::min(minMem, m);
    }
    if(maxMem == 0 || minMem == UINT64_MAX) return;
    double imbalance = 1.0 - static_cast<double>(minMem) / maxMem;
    if(imbalance < 0.20) return;
    auto* gameMode = dynamic_cast<GameMode::FluxGameMode*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxGameMode"));
    DWORD gamePid = gameMode ? gameMode->currentGamePid() : 0;
    auto* miningMode = dynamic_cast<Mining::FluxMiningMode*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxMiningMode"));
    DWORD minerPid = miningMode ? miningMode->getMinerPid() : 0;
    auto entries = Process::ProcessCache::instance().processes();
    uint32_t selfPid = GetCurrentProcessId();
    uint32_t leastUsedNode = 0;
    uint64_t leastMem = UINT64_MAX;
    for(uint32_t i = 0; i < numaInfo.availableMemoryPerNode.size(); ++i) {
        if(numaInfo.availableMemoryPerNode[i] < leastMem) {
            leastMem = numaInfo.availableMemoryPerNode[i];
            leastUsedNode = i;
        }
    }
    for(const auto& e : entries) {
        if(e.pid == selfPid || e.pid <= 4 || e.pid == gamePid || e.pid == minerPid) continue;
        if(e.workingSet > 512ULL * 1024 * 1024) {
            auto procNuma = NtApi::getPreferredNumaForProcess(e.pid);
            if(procNuma.nodeNumber == leastUsedNode && procNuma.availableMb < 512) {
                auto targetNode = (leastUsedNode > 0) ? 0 : 1;
                if(NtApi::setProcessNumaAffinityByNode(e.pid, targetNode)) {
                    Logger::instance().info(std::string("[FluxScheduler] NUMA: moved PID ")
                        + std::to_string(e.pid) + " from node "
                        + std::to_string(leastUsedNode) + " to node "
                        + std::to_string(targetNode));
                }
            }
        }
    }
}
void FluxScheduler::applyWsAgingTrim() {
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastWsTrimCheck).count();
    if(elapsed < 30000) return;
    m_lastWsTrimCheck = now;
    auto* miningMode = dynamic_cast<Mining::FluxMiningMode*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxMiningMode"));
    if(miningMode && miningMode->isMiningRunning()) return;
    int trimmed = NtApi::trimIdleProcesses(
        m_wsAgingThresholdBytes.load(),
        m_wsAgingIdleSeconds.load());
    if(trimmed > 0) {
        Logger::instance().info(std::string("[FluxScheduler] WS aging: trimmed ")
            + std::to_string(trimmed) + " idle processes");
    }
}
void FluxScheduler::applyCompressionTuning() {
    auto eff = NtApi::getCompressionEfficiency();
    if(eff.compressedGB <= 0.0) return;
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastCompressionTuningCheck).count();
    if(elapsed < 30000) return;
    m_lastCompressionTuningCheck = now;
    if(eff.harmful) {
        m_consecutiveCompressionHarmfulSamples++;
    } else {
        m_consecutiveCompressionHarmfulSamples = std::max(0, m_consecutiveCompressionHarmfulSamples - 1);
    }
    bool shouldWarn = (m_consecutiveCompressionHarmfulSamples >= 3);
    if(shouldWarn && !m_lastCompressionWarned) {
        m_lastCompressionWarned = true;
        Logger::instance().warn(std::string("[FluxScheduler] Compression harmful: ")
            + "ratio " + std::to_string(eff.ratio)
            + " compressed " + std::to_string(eff.compressedGB) + "GB"
            + " savings " + std::to_string(eff.savingsPercent) + "%"
            + " - consider disabling Memory Compression");
    } else if(!shouldWarn && m_lastCompressionWarned) {
        m_lastCompressionWarned = false;
        Logger::instance().info("[FluxScheduler] Compression efficiency restored");
    }
}
void FluxScheduler::setPageFileAutoTuningEnabled(bool enabled) {
    m_pageFileAutoTuningEnabled.store(enabled);
    Logger::instance().info(std::string("[FluxScheduler] Page file auto-tuning ")
        + (enabled ? "enabled" : "disabled"));
}
bool FluxScheduler::isPageFileAutoTuningEnabled() const {
    return m_pageFileAutoTuningEnabled.load();
}
void FluxScheduler::applyPageFileTuning() {
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastPageFileCheck).count();
    if(elapsed < 120000) return;
    m_lastPageFileCheck = now;
    auto rec = NtApi::getPageFileRecommendation();
    if(!rec.shouldResize) return;
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    if(!GlobalMemoryStatusEx(&mem)) return;
    uint64_t freeMB = mem.ullAvailPhys / (1024 * 1024);
    if(rec.currentPressure > 80.0 && freeMB < 1024) {
        Logger::instance().warn(std::string("[FluxScheduler] ") + rec.reason);
        auto* cleaner = dynamic_cast<Cleaner::FluxCleaner*>(
            Core::FluxCore::instance().moduleManager().getModule("FluxCleaner"));
        if(cleaner && cleaner->canClean()) {
            cleaner->quickClean();
            Logger::instance().info("[FluxScheduler] Quick clean triggered by page file pressure");
        }
    }
    if(rec.currentPressure > 90.0 && freeMB < 512) {
        Logger::instance().warn(std::string("[FluxScheduler] CRITICAL page file pressure: attempting resize"));
        if(NtApi::setPageFileSize(rec.recommendedDrive, rec.recommendedMinMB, rec.recommendedMaxMB)) {
            Logger::instance().info(std::string("[FluxScheduler] Page file resized: ")
                + std::to_string(rec.recommendedMinMB / 1024) + "GB-"
                + std::to_string(rec.recommendedMaxMB / 1024) + "GB on "
                + std::string(rec.recommendedDrive.begin(), rec.recommendedDrive.end()));
        } else {
            Logger::instance().error("[FluxScheduler] Page file resize failed (need admin rights)");
        }
    }
}
void FluxScheduler::applyAdvancedCompressionTuning() {
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastAdvancedCompressionCheck).count();
    if(elapsed < 60000) return;
    m_lastAdvancedCompressionCheck = now;
    auto adv = NtApi::getAdvancedCompressionInfo();
    auto* gameMode = dynamic_cast<GameMode::FluxGameMode*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxGameMode"));
    bool inGame = gameMode && gameMode->isGameRunning();
    auto* miningMode = dynamic_cast<Mining::FluxMiningMode*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxMiningMode"));
    bool inMine = miningMode && miningMode->isMiningRunning();
    bool perfWorkload = inGame || inMine;
    if(perfWorkload) {
        if(m_advancedCompressionMode != 2) {
            if(NtApi::setCompressionStoreMode(NtApi::CompressionStoreMode::MaxPerformance)) {
                m_advancedCompressionMode = 2;
                Logger::instance().info(std::string("[FluxScheduler] Compression: MaxPerformance for ")
                    + (inGame ? "gaming" : "mining") + " workload");
            }
        }
        if(adv.decoderPoolHitRate < 0.5) {
            auto pool = NtApi::getStoreDecoderPoolInfo();
            uint32_t newSize = pool.maxPages + 256;
            if(NtApi::setStoreDecoderPoolSize(newSize)) {
                Logger::instance().info("[FluxScheduler] Compression: decoder pool expanded to "
                    + std::to_string(newSize) + " pages (low hit rate)");
            }
        }
    } else if(!perfWorkload && adv.harmful && adv.ratio < 1.0) {
        if(m_advancedCompressionMode != 2) {
            if(NtApi::setCompressionStoreMode(NtApi::CompressionStoreMode::MaxPerformance)) {
                m_advancedCompressionMode = 2;
                Logger::instance().info("[FluxScheduler] Compression: MaxPerformance (harmful ratio "
                    + std::to_string(adv.ratio) + ")");
            }
        }
    } else if(!perfWorkload && adv.ratio > 2.0 && !adv.harmful) {
        if(m_advancedCompressionMode != 0) {
            if(NtApi::setCompressionStoreMode(NtApi::CompressionStoreMode::Auto)) {
                m_advancedCompressionMode = 0;
                Logger::instance().info("[FluxScheduler] Compression: restored Auto mode (ratio "
                    + std::to_string(adv.ratio) + ")");
            }
        }
        if(adv.decoderPoolUsagePercent > 80 && adv.decoderPoolHitRate > 0.6) {
            auto pool = NtApi::getStoreDecoderPoolInfo();
            uint32_t newSize = pool.maxPages + 128;
            if(NtApi::setStoreDecoderPoolSize(newSize)) {
                Logger::instance().info("[FluxScheduler] Compression: decoder pool expanded to "
                    + std::to_string(newSize) + " pages (healthy, high hit rate)");
            }
        }
    }
    if(adv.savingsPercent > 5.0 && (m_compressionLogCounter++ % 10 == 0)) {
        Logger::instance().info(std::string("[FluxScheduler] Compression: ")
            + std::to_string(adv.compressedGB) + "GB compressed "
            + std::to_string(adv.uncompressedGB) + "GB uncompressed "
            + "(" + std::to_string(static_cast<int>(adv.savingsPercent)) + "% savings)");
    }
}
void FluxScheduler::applyProcessClassification() {
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastClassificationCheck).count();
    if(elapsed < 30000) return;
    m_lastClassificationCheck = now;
    auto* classifier = dynamic_cast<Classifier::FluxClassifier*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxClassifier"));
    if(!classifier) return;
    auto* miningMode = dynamic_cast<Mining::FluxMiningMode*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxMiningMode"));
    DWORD minerPid = miningMode ? miningMode->getMinerPid() : 0;
    auto entries = Process::ProcessCache::instance().processes();
    for(const auto& e : entries) {
        if(e.pid <= 4 || e.pid == GetCurrentProcessId() || e.pid == minerPid) continue;
        if(e.workingSet > 10ULL * 1024 * 1024) {
            std::string name(e.name.begin(), e.name.end());
            classifier->recordSample(e.pid, name, e.workingSet);
        }
    }
    auto classifications = classifier->classifyAll();
    int trimmed = 0, monitored = 0;
    for(const auto& c : classifications) {
        if(c.shouldTrim && c.currentWsGB > 0.5) {
            NtApi::trimProcessWorkingSet(c.pid);
            trimmed++;
        }
        if(c.shouldMonitor) monitored++;
    }
    if(trimmed > 0 || monitored > 0) {
        Logger::instance().info(std::string("[FluxScheduler] Classification: tracked ")
            + std::to_string(classifier->trackedProcessCount()) + " procs, trimmed "
            + std::to_string(trimmed) + ", monitoring " + std::to_string(monitored));
    }
}
void FluxScheduler::applyProcessSuspender() {
    if(!m_processSuspender.isEnabled()) return;
    auto& core = Core::FluxCore::instance();
    auto* telemetry = dynamic_cast<Telemetry::FluxTelemetry*>(
        core.moduleManager().getModule("FluxTelemetry"));
    auto* optimizer = dynamic_cast<Optimizer::FluxOptimizer*>(
        core.moduleManager().getModule("FluxOptimizer"));
    if(!telemetry || !optimizer) return;
    auto* miningMode = dynamic_cast<Mining::FluxMiningMode*>(
        core.moduleManager().getModule("FluxMiningMode"));
    // Clear exempt PIDs outside of any lock to avoid deadlock
    m_processSuspender.clearExemptPids();
    DWORD minerPid = miningMode && miningMode->isMiningRunning() ? miningMode->getMinerPid() : 0;
    if(minerPid != 0) {
        m_processSuspender.addExemptPid(minerPid);
    }
    auto snap = telemetry->lastSnapshot();
    double score = optimizer->calculatePressureScore(snap);
    uint64_t freeMB = snap.freeRam / (1024 * 1024);
    // Call update() without holding any lock to avoid deadlock with ProcessSuspender's internal mutex
    m_processSuspender.update(score, freeMB);
}
void FluxScheduler::setProcessSuspenderEnabled(bool enabled) {
    m_processSuspender.setEnabled(enabled);
}
bool FluxScheduler::isProcessSuspenderEnabled() const {
    return m_processSuspender.isEnabled();
}
void FluxScheduler::setSuspendThresholdMB(uint64_t mb) {
    m_processSuspender.setSuspendThresholdMB(mb);
}
uint64_t FluxScheduler::suspendThresholdMB() const {
    return m_processSuspender.suspendThresholdMB();
}
void FluxScheduler::applyIoMonitor() { m_ioMonitor.update(); }
void FluxScheduler::setIoMonitorEnabled(bool enabled) { m_ioMonitor.setEnabled(enabled); }
bool FluxScheduler::isIoMonitorEnabled() const { return m_ioMonitor.isEnabled(); }
const IoMonitor& FluxScheduler::ioMonitor() const { return m_ioMonitor; }
void FluxScheduler::applyResponsiveness() {
    int curLevel = m_responsivenessSlider.level();
    bool levelChanged = (curLevel != m_lastResponsivenessLevel);
    if(levelChanged) m_lastResponsivenessLevel = curLevel;
    m_cpuLimiter.setEnabled(m_responsivenessSlider.backgroundCpuLimitingEnabled());
    uint32_t cap = static_cast<uint32_t>(m_responsivenessSlider.cpuHardCapPercent());
    if(cap > 0) m_cpuLimiter.setLimitPercent(cap);
    m_processSuspender.setEnabled(m_responsivenessSlider.processSuspensionEnabled());
    m_processSuspender.setSuspendThresholdMB(m_responsivenessSlider.suspendThresholdMB());
    m_processSuspender.setMinIdleSeconds(static_cast<int>(m_responsivenessSlider.suspendInactivitySeconds()));
    m_networkQoS.setEnabled(m_responsivenessSlider.networkQoSEnabled());
    if(levelChanged) m_powerPlanAutomationEnabled.store(m_responsivenessSlider.powerPlanAutomationEnabled());
}
void FluxScheduler::setResponsivenessLevel(int level) {
    m_responsivenessSlider.setLevel(level);
}
int FluxScheduler::responsivenessLevel() const {
    return m_responsivenessSlider.level();
}
void FluxScheduler::applyNetworkQoS() {
    if(!m_networkQoS.isEnabled()) return;
    auto* gameMode = dynamic_cast<GameMode::FluxGameMode*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxGameMode"));
    DWORD gamePid = gameMode ? gameMode->currentGamePid() : 0;
    bool inGame = gameMode && gameMode->isGameRunning();
    auto* miningMode = dynamic_cast<Mining::FluxMiningMode*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxMiningMode"));
    DWORD minerPid = miningMode ? miningMode->getMinerPid() : 0;
    bool inMine = miningMode && miningMode->isMiningRunning();
    DWORD priorityPid = inGame ? gamePid : (inMine ? minerPid : 0);
    m_networkQoS.update(priorityPid, inGame || inMine);
}
void FluxScheduler::setNetworkQoSEnabled(bool enabled) { m_networkQoS.setEnabled(enabled); }
bool FluxScheduler::isNetworkQoSEnabled() const { return m_networkQoS.isEnabled(); }
void FluxScheduler::setCpuLimiterEnabled(bool enabled) { m_cpuLimiter.setEnabled(enabled); }
bool FluxScheduler::isCpuLimiterEnabled() const { return m_cpuLimiter.isEnabled(); }
void FluxScheduler::setCpuLimitPercent(uint32_t percent) { m_cpuLimiter.setLimitPercent(percent); }
uint32_t FluxScheduler::cpuLimitPercent() const { return m_cpuLimiter.limitPercent(); }
void FluxScheduler::setCpuLimiterThresholdMB(uint64_t mb) { m_cpuLimiter.setProcessThresholdMB(mb); }
uint64_t FluxScheduler::cpuLimiterThresholdMB() const { return m_cpuLimiter.processThresholdMB(); }
void FluxScheduler::setCpuLimiterSystemThreshold(double percent) { m_cpuLimiter.setSystemCpuThreshold(percent); }
double FluxScheduler::cpuLimiterSystemThreshold() const { return m_cpuLimiter.systemCpuThreshold(); }
void FluxScheduler::setPowerPlanAutomationEnabled(bool enabled) {
    m_powerPlanAutomationEnabled.store(enabled);
    Logger::instance().info(std::string("[FluxScheduler] Power plan automation ")
        + (enabled ? "enabled" : "disabled"));
}
bool FluxScheduler::isPowerPlanAutomationEnabled() const {
    return m_powerPlanAutomationEnabled.load();
}
void FluxScheduler::applyPowerPlanAutomation() {
    if(!m_powerPlanAutomationEnabled.load()) return;
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastPowerPlanCheck).count();
    if(elapsed < 30000) return;
    m_lastPowerPlanCheck = now;
    auto* heuristic = dynamic_cast<AI::HeuristicEngine*>(
        Core::FluxCore::instance().moduleManager().getModule("HeuristicEngine"));
    if(!heuristic) return;
    auto report = heuristic->currentReport();
    using WLT = Constants::WorkloadType;
    const GUID* targetPlan = nullptr;
    switch(report.workload) {
        case WLT::Gaming:
        case WLT::Mining:
        case WLT::HeavyComputation:
            targetPlan = &NtApi::POWER_HIGH_PERFORMANCE;
            break;
        case WLT::Media:
        case WLT::Development:
        case WLT::Office:
            targetPlan = &NtApi::POWER_BALANCED;
            break;
        case WLT::Idle:
        {
            auto powerStatus = NtApi::getPowerStatus();
            if(!powerStatus.onAC) targetPlan = &NtApi::POWER_POWER_SAVER;
            break;
        }
        default: break;
    }
    if(!targetPlan) return;
    auto active = NtApi::getActivePowerPlan();
    if(active.isActive && NtApi::isPowerPlanEqual(active.schemeGuid, *targetPlan)) {
        m_lastPowerPlanWasHighPerf = NtApi::isPowerPlanEqual(*targetPlan, NtApi::POWER_HIGH_PERFORMANCE);
        return;
    }
    if(NtApi::setActivePowerPlan(*targetPlan)) {
        auto name = active.friendlyName.empty()
            ? L"unknown" : active.friendlyName;
        Logger::instance().info(std::string("[FluxScheduler] Power plan switched to workload-based plan"));
        m_lastPowerPlanWasHighPerf = NtApi::isPowerPlanEqual(*targetPlan, NtApi::POWER_HIGH_PERFORMANCE);
    }
}
void FluxScheduler::setPredictiveHfEnabled(bool enabled) {
    m_predictiveHfEnabled.store(enabled);
    Logger::instance().info(std::string("[FluxScheduler] Predictive HF management ")
        + (enabled ? "enabled" : "disabled"));
}
bool FluxScheduler::isPredictiveHfEnabled() const {
    return m_predictiveHfEnabled.load();
}
void FluxScheduler::applyPredictiveHardFaultManagement() {
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastHfCheck).count();
    if(elapsed < 10000) return;
    m_lastHfCheck = now;
    auto predInfo = NtApi::getPredictiveHardFaultInfo();
    auto* cleaner = dynamic_cast<Cleaner::FluxCleaner*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxCleaner"));
    if(predInfo.critical) {
        if(!m_hfCriticalActive) {
            NtApi::getSystemFileCacheLimits(m_hfPrevCacheMin, m_hfPrevCacheMax);
            m_hfCriticalActive = true;
        }
        Logger::instance().warn(std::string("[FluxScheduler] Predictive HF: CRITICAL (score=")
            + std::to_string(static_cast<int>(predInfo.currentScore))
            + ", predicted30=" + std::to_string(static_cast<int>(predInfo.predictedScore30s))
            + ", slope=" + std::to_string(predInfo.trendSlope)
            + ") — performing deep clean");
        if(cleaner && cleaner->canClean()) {
            cleaner->deepClean();
        }
        NtApi::setSystemFileCacheSize(Constants::FC_MIN_CACHE_BYTES, Constants::FC_GAME_CACHE_LIMIT_BYTES);
    } else {
        if(m_hfCriticalActive && m_hfPrevCacheMax > 0) {
            NtApi::setSystemFileCacheSize(m_hfPrevCacheMin, m_hfPrevCacheMax);
            m_hfCriticalActive = false;
            Logger::instance().info(std::string("[FluxScheduler] Predictive HF: restored file cache limits"));
        }
        if(predInfo.warning) {
            Logger::instance().info(std::string("[FluxScheduler] Predictive HF: WARNING (score=")
                + std::to_string(static_cast<int>(predInfo.currentScore))
                + ", predicted30=" + std::to_string(static_cast<int>(predInfo.predictedScore30s))
                + ") — selective cleaning");
            if(cleaner && cleaner->canClean()) {
                cleaner->selectiveClean();
            }
        }
    }
}
void FluxScheduler::setPredictiveCleanEnabled(bool enabled) {
    m_predictiveCleanEnabled.store(enabled);
    Logger::instance().info(std::string("[FluxScheduler] Predictive AI clean ")
        + (enabled ? "enabled" : "disabled"));
}
bool FluxScheduler::isPredictiveCleanEnabled() const {
    return m_predictiveCleanEnabled.load();
}
void FluxScheduler::applyPredictiveClean() {
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        now - m_lastPredictiveCleanCheck).count();
    if(elapsed < Constants::PREDICTIVE_CLEAN_CHECK_INTERVAL_MS) return;
    m_lastPredictiveCleanCheck = now;
    auto& core = Core::FluxCore::instance();
    auto* heuristic = dynamic_cast<AI::HeuristicEngine*>(
        core.moduleManager().getModule("HeuristicEngine"));
    auto* cleaner = dynamic_cast<Cleaner::FluxCleaner*>(
        core.moduleManager().getModule("FluxCleaner"));
    auto* telemetry = dynamic_cast<Telemetry::FluxTelemetry*>(
        core.moduleManager().getModule("FluxTelemetry"));
    auto* optimizer = dynamic_cast<Optimizer::FluxOptimizer*>(
        core.moduleManager().getModule("FluxOptimizer"));
    if(!heuristic || !cleaner || !telemetry || !optimizer) return;
    auto report = heuristic->currentReport();
    if(report.predictionConfidence < Constants::AI_PREDICTION_CONFIDENCE_MIN) return;
    auto snap = telemetry->lastSnapshot();
    double currentPressure = optimizer->calculatePressureScore(snap);
    if(currentPressure >= Constants::PRESSURE_HIGH_MAX) return;
    double predicted = report.predictedPressure30s;
    if(predicted < Constants::PRESSURE_HIGH_MAX) return;
    if(report.anomalyDetected && report.anomalyDeviation > 4.0) return;
    auto runElapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        now - m_lastPredictiveCleanRun).count();
    if(runElapsed < Constants::PREDICTIVE_CLEAN_MIN_RUN_INTERVAL_MS) return;
    if(!cleaner->canClean()) return;
    if(report.ioCost.systemIoCost >= 50.0) return;
    m_lastPredictiveCleanRun = now;
    bool imminent = predicted >= Constants::PRESSURE_CRITICAL_MIN;
    if(imminent) {
        Logger::instance().info(std::string("[FluxScheduler] Predictive AI clean: predicted pressure ")
            + std::to_string(static_cast<int>(predicted)) + "% (critical), conf="
            + std::to_string(report.predictionConfidence) + " — deep clean before peak");
        cleaner->deepClean();
    } else {
        Logger::instance().info(std::string("[FluxScheduler] Predictive AI clean: predicted pressure ")
            + std::to_string(static_cast<int>(predicted)) + "% (high), conf="
            + std::to_string(report.predictionConfidence) + " — selective clean before peak");
        cleaner->selectiveClean();
    }
}
void FluxScheduler::setMemoryFirewallEnabled(bool enabled) {
    m_memoryFirewallEnabled.store(enabled);
    if(!enabled) {
        auto entries = Process::ProcessCache::instance().processes();
        for(const auto& e : entries) {
            NtApi::releaseProcessMemoryLimit(e.pid);
        }
        std::lock_guard<std::mutex> lock(m_memoryHistoryMutex);
        m_memoryHistory.clear();
    }
    Logger::instance().info(std::string("[FluxScheduler] Memory firewall ")
        + (enabled ? "enabled" : "disabled"));
}
bool FluxScheduler::isMemoryFirewallEnabled() const {
    return m_memoryFirewallEnabled.load();
}
void FluxScheduler::applyProcessMemoryFirewall() {
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastFirewallCheck).count();
    if(elapsed < 15000) return;
    m_lastFirewallCheck = now;
    auto entries = Process::ProcessCache::instance().processes();
    uint32_t selfPid = GetCurrentProcessId();
    auto* gameMode = dynamic_cast<GameMode::FluxGameMode*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxGameMode"));
    DWORD gamePid = gameMode ? gameMode->currentGamePid() : 0;
    auto* miningMode = dynamic_cast<Mining::FluxMiningMode*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxMiningMode"));
    DWORD minerPid = miningMode ? miningMode->getMinerPid() : 0;
    uint64_t totalPhysMB = 0;
    {
        MEMORYSTATUSEX mem{};
        mem.dwLength = sizeof(mem);
        if(GlobalMemoryStatusEx(&mem)) {
            totalPhysMB = mem.ullTotalPhys / (1024 * 1024);
        }
    }
    if(totalPhysMB == 0) return;
    for(const auto& e : entries) {
        if(e.pid == selfPid || e.pid <= 4 || e.pid == gamePid || e.pid == minerPid) continue;
        if(!e.name.empty() && !ProcessUtils::verifyProcessById(e.pid, e.name)) continue;
        if(e.workingSet < 100ULL * 1024 * 1024) continue;
        uint64_t oldest, newest;
        {
            std::lock_guard<std::mutex> lock(m_memoryHistoryMutex);
            auto& hist = m_memoryHistory[e.pid];
            hist.push_back(e.workingSet);
            while(hist.size() > MEMORY_FIREWALL_SAMPLES) hist.pop_front();
            if(hist.size() < MEMORY_FIREWALL_SAMPLES) continue;
            oldest = hist.front();
            newest = hist.back();
        }
        if(newest > oldest && (newest - oldest) > (MEMORY_FIREWALL_LEAK_THRESHOLD_MB * 1024 * 1024)) {
            HANDLE hCheck = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.pid);
            if(!hCheck) continue;
            CloseHandle(hCheck);
            auto rule = NtApi::getProcessMemoryFirewallRule(e.pid);
            if(!rule.active) {
                uint64_t limitBytes = e.workingSet + (MEMORY_FIREWALL_LEAK_THRESHOLD_MB * 1024 * 1024);
                if(NtApi::setProcessMemoryLimit(e.pid, limitBytes, false)) {
                    Logger::instance().warn(std::string("[FluxScheduler] Memory Firewall: limited PID ")
                        + std::to_string(e.pid) + " (" + std::string(e.name.begin(), e.name.end())
                        + ") to " + std::to_string(limitBytes / (1024*1024)) + "MB"
                        + " (grew " + std::to_string((newest - oldest) / (1024*1024)) + "MB in "
                        + std::to_string(MEMORY_FIREWALL_SAMPLES) + " samples)");
                }
            }
        }
        uint64_t maxWS = totalPhysMB / 2 * 1024 * 1024;
        if(e.workingSet > maxWS) {
            auto rule = NtApi::getProcessMemoryFirewallRule(e.pid);
            if(!rule.active) {
                if(NtApi::trimProcessWorkingSet(e.pid)) {
                    Logger::instance().debug(std::string("[FluxScheduler] Memory Firewall: trimmed PID ")
                        + std::to_string(e.pid));
                }
                if(NtApi::setProcessMemoryLimit(e.pid, maxWS, true)) {
                    Logger::instance().warn(std::string("[FluxScheduler] Memory Firewall: quarantined PID ")
                        + std::to_string(e.pid) + " (" + std::string(e.name.begin(), e.name.end())
                        + ") WS=" + std::to_string(e.workingSet / (1024*1024)) + "MB exceeds 50% of RAM");
                }
            }
        }
    }
    {
        std::lock_guard<std::mutex> lock(m_memoryHistoryMutex);
        size_t total = 0;
        for(const auto& kv : m_memoryHistory) total += kv.second.size();
        if(m_memoryHistory.size() > 4096 || total > 32768) {
            std::unordered_set<uint32_t> live(entries.size() * 2);
            for(const auto& e : entries) live.insert(e.pid);
            for(auto it = m_memoryHistory.begin(); it != m_memoryHistory.end(); ) {
                if(live.find(it->first) == live.end()) it = m_memoryHistory.erase(it);
                else ++it;
            }
        }
    }
}
void FluxScheduler::setStandbyOrchestrationEnabled(bool enabled) {
    m_standbyOrchestrationEnabled.store(enabled);
    Logger::instance().info(std::string("[FluxScheduler] Standby orchestration ")
        + (enabled ? "enabled" : "disabled"));
}
bool FluxScheduler::isStandbyOrchestrationEnabled() const {
    return m_standbyOrchestrationEnabled.load();
}
void FluxScheduler::setFileCacheTuningEnabled(bool enabled) {
    m_fileCacheTuningEnabled.store(enabled);
    Logger::instance().info(std::string("[FluxScheduler] File cache tuning ")
        + (enabled ? "enabled" : "disabled"));
}
bool FluxScheduler::isFileCacheTuningEnabled() const {
    return m_fileCacheTuningEnabled.load();
}
void FluxScheduler::applyStandbyOrchestration() {
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastStandbyCheck).count();
    if(elapsed < Constants::SL_ORCHESTRATION_INTERVAL_MS) return;
    m_lastStandbyCheck = now;
    auto pred = NtApi::getHardFaultPrediction();
    auto *cleaner = dynamic_cast<Cleaner::FluxCleaner*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxCleaner"));
    if(!cleaner || !cleaner->canClean()) return;
    auto telemetry = Core::FluxCore::instance().moduleManager().getModule("FluxTelemetry");
    auto* tele = dynamic_cast<Telemetry::FluxTelemetry*>(telemetry);
    auto snap = tele ? tele->lastSnapshot() : Telemetry::MemorySnapshot{};
    auto* heuristics = dynamic_cast<AI::HeuristicEngine*>(
        Core::FluxCore::instance().moduleManager().getModule("HeuristicEngine"));
    double highCostThreshold = 50.0;
    double systemIoCost = 0.0;
    if(heuristics) {
        auto rpt = heuristics->currentReport();
        systemIoCost = rpt.ioCost.systemIoCost;
    }
    double pressure = snap.pressureScore;
    bool criticalHf = pred.score >= Constants::HF_PREDICTION_WARNING_THRESHOLD;
    bool highPressure = pressure >= Constants::PRESSURE_HIGH_MAX;
    uint64_t standbyMB = NtApi::getStandbyMemorySize() / (1024 * 1024);
    bool highIoCost = systemIoCost >= highCostThreshold;
    if(highIoCost && !criticalHf) {
        return;
    }
    if(criticalHf && highPressure && standbyMB > 256) {
        Logger::instance().info(std::string("[FluxScheduler] Standby: HF=")
            + std::to_string(pred.score) + " pressure=" + std::to_string(pressure)
            + " standby=" + std::to_string(standbyMB) + "MB, gentle clean"
            + " iocost=" + std::to_string(systemIoCost));
        cleaner->gentleStandbyClean();
    } else if(criticalHf && standbyMB > 1024) {
        Logger::instance().info(std::string("[FluxScheduler] Standby: HF=")
            + std::to_string(pred.score) + " standby=" + std::to_string(standbyMB)
            + "MB, selective clean (low pressure)"
            + " iocost=" + std::to_string(systemIoCost));
        cleaner->selectiveClean();
    } else if(!criticalHf && standbyMB > 2048 && !highIoCost) {
        Logger::instance().info(std::string("[FluxScheduler] Standby: large (")
            + std::to_string(standbyMB) + "MB), gentle clean"
            + " iocost=" + std::to_string(systemIoCost));
        cleaner->gentleStandbyClean();
    }
}
void FluxScheduler::applyAutoLearnedProfiles() {
    auto entries = Process::ProcessCache::instance().processes();
    std::vector<Profiles::WorkingSetSample> samples;
    samples.reserve(entries.size());
    for(const auto& e : entries) {
        Profiles::WorkingSetSample s;
        s.pid = e.pid;
        s.exeName = std::string(e.name.begin(), e.name.end());
        s.workingSetBytes = e.workingSet;
        samples.push_back(std::move(s));
    }
    m_autoProfileLearner.observe(samples);
    auto learned = m_autoProfileLearner.takeNewlyLearned();
    if(learned.empty()) return;
    auto* engine = dynamic_cast<Rules::ProcessRulesEngine*>(
        Core::FluxCore::instance().moduleManager().getModule("ProcessRulesEngine"));
    if(!engine) return;
    auto existing = engine->allRules();
    for(const auto& exe : learned) {
        bool already = false;
        for(const auto& r : existing) {
            if(r.type == Rules::RuleType::PagePriority &&
               r.value == static_cast<uint64_t>(Constants::PAGE_PRIORITY_LOW)) {
                std::string pat = r.processPattern;
                std::transform(pat.begin(), pat.end(), pat.begin(),
                    [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if(pat == exe) { already = true; break; }
            }
        }
        if(already) continue;
        Rules::ProcessRule rule;
        rule.processPattern = exe;
        rule.type = Rules::RuleType::PagePriority;
        rule.value = static_cast<uint64_t>(Constants::PAGE_PRIORITY_LOW);
        rule.enabled = true;
        if(engine->addRule(rule)) {
            Logger::instance().info("[FluxScheduler] Auto-learned profile: created PAGE_PRIORITY_LOW rule for " + exe);
        }
    }
}

void FluxScheduler::applyFileCacheTuning() {
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastFileCacheCheck).count();
    if(elapsed < Constants::FC_TUNE_INTERVAL_MS) return;
    m_lastFileCacheCheck = now;
    uint64_t targetMin = Constants::FC_DEFAULT_CACHE_LIMIT_BYTES;
    uint64_t targetMax = Constants::FC_DEFAULT_CACHE_LIMIT_BYTES;
    auto *gameMode = dynamic_cast<GameMode::FluxGameMode*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxGameMode"));
    bool inGame = gameMode && gameMode->isGameRunning();
    auto *miningMode = dynamic_cast<Mining::FluxMiningMode*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxMiningMode"));
    bool inMine = miningMode && miningMode->isMiningRunning();
    if(inGame || inMine) {
        targetMin = Constants::FC_MIN_CACHE_BYTES;
        targetMax = inMine ? Constants::FC_MINING_CACHE_LIMIT_BYTES : Constants::FC_GAME_CACHE_LIMIT_BYTES;
    }
    if(!m_fileCacheLimitsSaved) {
        if(NtApi::getSystemFileCacheLimits(m_originalFileCacheMin, m_originalFileCacheMax)) {
            m_fileCacheLimitsSaved = true;
        }
    }
    uint64_t currentMin = 0, currentMax = 0;
    NtApi::getSystemFileCacheLimits(currentMin, currentMax);
    if(!inGame && !inMine && m_fileCacheLimitsSaved) {
        targetMin = m_originalFileCacheMin;
        targetMax = m_originalFileCacheMax;
    }
    if(currentMax != targetMax) {
        if(NtApi::setSystemFileCacheSize(targetMin, targetMax)) {
            Logger::instance().info(std::string("[FluxScheduler] File cache: ")
                + std::to_string(currentMax / (1024*1024)) + "MB -> "
                + std::to_string(targetMax / (1024*1024)) + "MB"
                + (inGame ? " (gaming)" : inMine ? " (mining)" : " (default)"));
        }
    }
}
void FluxScheduler::setIoBandwidthEnabled(bool enabled) {
    m_iobandwidthEnabled.store(enabled);
    m_ioBandwidth.setEnabled(enabled);
}
bool FluxScheduler::isIoBandwidthEnabled() const {
    return m_iobandwidthEnabled.load();
}
IoBandwidthThrottler& FluxScheduler::ioBandwidthThrottler() {
    return m_ioBandwidth;
}
void FluxScheduler::applyIoBandwidthThrottling() {
    m_ioBandwidth.update();
}
void FluxScheduler::setHibernateAssistEnabled(bool enabled) {
    m_hibernateEnabled.store(enabled);
    m_hibernateAssist.setEnabled(enabled);
}
bool FluxScheduler::isHibernateAssistEnabled() const {
    return m_hibernateEnabled.load();
}
Hibernate::HibernateAssist& FluxScheduler::hibernateAssist() {
    return m_hibernateAssist;
}
void FluxScheduler::applyHibernateAssist() {
    auto* telemetry = dynamic_cast<Telemetry::FluxTelemetry*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxTelemetry"));
    if(!telemetry) return;
    auto snap = telemetry->lastSnapshot();
    auto advice = m_hibernateAssist.evaluate(
        static_cast<double>(snap.pressureScore));
    if(advice.recommendHibernate) {
        Logger::instance().info(std::string("[FluxScheduler] Hibernate advised: ")
            + advice.reason);
    }
}
} // namespace RAMFlux::Scheduler
