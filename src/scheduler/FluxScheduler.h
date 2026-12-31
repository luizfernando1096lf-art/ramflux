// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <cstdint>
#include "core/IModule.h"
#include "shared/Constants.h"
#include "CpuLimiter.h"
#include "ProcessSuspender.h"
#include "NetworkQoS.h"
#include "ResponsivenessSlider.h"
#include "IoMonitor.h"
#include "IoBandwidthThrottler.h"
#include "hibernate/HibernateAssist.h"
#include "profiles/AutoProfileLearner.h"
namespace RAMFlux::Telemetry { class FluxTelemetry; }
namespace RAMFlux::Optimizer { class FluxOptimizer; }
namespace RAMFlux::Cleaner { class FluxCleaner; }
namespace RAMFlux::Plugins { class PluginManager; }
namespace RAMFlux::Scheduler {
class FluxScheduler : public Core::IModule {
public:
    FluxScheduler();    ~FluxScheduler() override;
bool initialize() override;
void shutdown() override;
std::string name() const override;
void setAutomationEnabled(bool enabled);
bool isAutomationEnabled() const;
    void setBatteryBoost(bool active);
    bool isBatteryBoost() const { return m_batteryBoost.load(); }
    void setIntervalMs(int ms);
    void setProBalanceEnabled(bool enabled);
    bool isProBalanceEnabled() const;
    void setProBalanceMemoryMB(uint64_t mb);
    void setPagePriorityOrchestrationEnabled(bool enabled);
    bool isPagePriorityOrchestrationEnabled() const;
    void setScheduleIntervalMs(int ms);
    int scheduleIntervalMs() const;
    void setScheduleEnabled(bool enabled);
    bool isScheduleEnabled() const;
    void setNumaOptimizationEnabled(bool enabled);
    bool isNumaOptimizationEnabled() const;
    void setWsAgingTrimEnabled(bool enabled);
    bool isWsAgingTrimEnabled() const;
    void setWsAgingIdleSeconds(int seconds);
    int wsAgingIdleSeconds() const;
    void setWsAgingThresholdBytes(uint64_t bytes);
    uint64_t wsAgingThresholdBytes() const;
    void setPageFileAutoTuningEnabled(bool enabled);
    bool isPageFileAutoTuningEnabled() const;
    void setIoMonitorEnabled(bool enabled);
    bool isIoMonitorEnabled() const;
    const IoMonitor& ioMonitor() const;
    void setIoBandwidthEnabled(bool enabled);
    bool isIoBandwidthEnabled() const;
    IoBandwidthThrottler& ioBandwidthThrottler();
    void setHibernateAssistEnabled(bool enabled);
    bool isHibernateAssistEnabled() const;
    Hibernate::HibernateAssist& hibernateAssist();
    ResponsivenessSlider& responsivenessSlider() { return m_responsivenessSlider; }
    void setResponsivenessLevel(int level);
    int responsivenessLevel() const;
    CpuLimiter& cpuLimiter() { return m_cpuLimiter; }
    const CpuLimiter& cpuLimiter() const { return m_cpuLimiter; }
    ProcessSuspender& processSuspender() { return m_processSuspender; }
    const ProcessSuspender& processSuspender() const { return m_processSuspender; }
    NetworkQoS& networkQoS() { return m_networkQoS; }
    const NetworkQoS& networkQoS() const { return m_networkQoS; }
public:
    void setPredictiveCleanEnabled(bool enabled);
    bool isPredictiveCleanEnabled() const;
    void setCpuLimiterEnabled(bool enabled);
    bool isCpuLimiterEnabled() const;
    void setCpuLimitPercent(uint32_t percent);
    uint32_t cpuLimitPercent() const;
    void setCpuLimiterThresholdMB(uint64_t mb);
    uint64_t cpuLimiterThresholdMB() const;
    void setCpuLimiterSystemThreshold(double percent);
    double cpuLimiterSystemThreshold() const;
    void setMemoryFirewallEnabled(bool enabled);
    bool isMemoryFirewallEnabled() const;
    void setPredictiveHfEnabled(bool enabled);
    bool isPredictiveHfEnabled() const;
    void setStandbyOrchestrationEnabled(bool enabled);
    bool isStandbyOrchestrationEnabled() const;
    void setFileCacheTuningEnabled(bool enabled);
    bool isFileCacheTuningEnabled() const;
    void setPowerPlanAutomationEnabled(bool enabled);
    bool isPowerPlanAutomationEnabled() const;
    void setProcessSuspenderEnabled(bool enabled);
    bool isProcessSuspenderEnabled() const;
    void setSuspendThresholdMB(uint64_t mb);
    uint64_t suspendThresholdMB() const;
    void setNetworkQoSEnabled(bool enabled);
    bool isNetworkQoSEnabled() const;
private:
    void schedulerLoop();
    void applyProBalance();
    void applyPagePriorityOrchestration();
    void applyNumaOptimization();
    void applyWsAgingTrim();
    void applyCompressionTuning();
    void applyPageFileTuning();
    void applyAdvancedCompressionTuning();
    void applyProcessClassification();
    void applyAutoLearnedProfiles();
    void applyPredictiveHardFaultManagement();
    void applyPredictiveClean();
    void applyProcessMemoryFirewall();
    void applyStandbyOrchestration();
    void applyFileCacheTuning();
    void applyPowerPlanAutomation();
    void applyProcessSuspender();
    void applyNetworkQoS();
    void applyResponsiveness();
    void applyIoMonitor();
    void applyIoBandwidthThrottling();
    void applyHibernateAssist();
std::thread m_thread;
std::atomic<bool> m_running{
false};
std::atomic<bool> m_automationEnabled{
false};
std::atomic<int> m_intervalMs{
5000};
std::atomic<bool> m_proBalanceEnabled{false};
std::atomic<uint64_t> m_proBalanceMemMB{512};
std::atomic<bool> m_scheduleEnabled{false};
std::atomic<int> m_scheduleIntervalMs{3600000};
std::atomic<int64_t> m_lastScheduleCleanEpoch{0};
mutable std::mutex m_proBalanceMutex;
std::unordered_map<uint32_t, uint32_t> m_restoredPriorities;
    std::atomic<bool> m_batteryBoost{false};
    std::atomic<int> m_originalIntervalMs{5000};
    std::atomic<bool> m_pagePriorityOrchestrationEnabled{false};
    mutable std::mutex m_pagePriorityMutex;
    std::unordered_map<uint32_t, int> m_restoredPagePriorities;
    std::chrono::steady_clock::time_point m_lastCompressionCheck;
    int m_consecutiveInefficientSamples{0};
    int m_consecutiveCompressionHarmfulSamples{0};
    std::atomic<bool> m_numaOptimizationEnabled{false};
    std::atomic<bool> m_wsAgingTrimEnabled{false};
    std::atomic<int> m_wsAgingIdleSeconds{60};
    std::atomic<uint64_t> m_wsAgingThresholdBytes{104857600};
    std::chrono::steady_clock::time_point m_lastNumaCheck;
    std::chrono::steady_clock::time_point m_lastWsTrimCheck;
    bool m_lastCompressionWarned{false};
    std::atomic<bool> m_pageFileAutoTuningEnabled{false};
    std::chrono::steady_clock::time_point m_lastPageFileCheck;
    std::chrono::steady_clock::time_point m_lastAdvancedCompressionCheck;
    std::chrono::steady_clock::time_point m_lastClassificationCheck;
    std::chrono::steady_clock::time_point m_lastCompressionTuningCheck;
    int m_advancedCompressionMode{0};
    int m_compressionLogCounter{0};
    CpuLimiter m_cpuLimiter;
    ProcessSuspender m_processSuspender;
    NetworkQoS m_networkQoS;
    ResponsivenessSlider m_responsivenessSlider;
    IoMonitor m_ioMonitor;
    IoBandwidthThrottler m_ioBandwidth;
    Hibernate::HibernateAssist m_hibernateAssist;
    std::atomic<bool> m_hibernateEnabled{false};
    bool m_lastDiskQueueHigh{false};
    bool m_lastBatteryLow{false};
    std::atomic<bool> m_iobandwidthEnabled{false};
    std::atomic<bool> m_powerPlanAutomationEnabled{false};
    int m_lastResponsivenessLevel{-1};
    std::chrono::steady_clock::time_point m_lastPowerPlanCheck;
    bool m_lastPowerPlanWasHighPerf{false};
    std::atomic<bool> m_memoryFirewallEnabled{false};
    std::chrono::steady_clock::time_point m_lastFirewallCheck;
    std::unordered_map<uint32_t, std::deque<uint64_t>> m_memoryHistory;
    std::mutex m_memoryHistoryMutex;
    static constexpr size_t MEMORY_FIREWALL_SAMPLES = 10;
    static constexpr uint64_t MEMORY_FIREWALL_LEAK_THRESHOLD_MB = 200;
    std::atomic<bool> m_predictiveHfEnabled{false};
    std::chrono::steady_clock::time_point m_lastHfCheck;
    std::atomic<bool> m_predictiveCleanEnabled{false};
    std::chrono::steady_clock::time_point m_lastPredictiveCleanCheck;
    std::chrono::steady_clock::time_point m_lastPredictiveCleanRun;
    std::atomic<bool> m_standbyOrchestrationEnabled{false};
    std::chrono::steady_clock::time_point m_lastStandbyCheck;
    std::atomic<bool> m_fileCacheTuningEnabled{false};
    std::chrono::steady_clock::time_point m_lastFileCacheCheck;
    uint64_t m_originalFileCacheMin{0};
    uint64_t m_originalFileCacheMax{0};
    bool m_fileCacheLimitsSaved{false};
    bool m_hfCriticalActive{false};
    uint64_t m_hfPrevCacheMin{0};
    uint64_t m_hfPrevCacheMax{0};
    Telemetry::FluxTelemetry* m_cachedTelemetry{nullptr};
    Optimizer::FluxOptimizer* m_cachedOptimizer{nullptr};
    Cleaner::FluxCleaner* m_cachedCleaner{nullptr};
    Plugins::PluginManager* m_cachedPluginMgr{nullptr};
    Profiles::AutoProfileLearner m_autoProfileLearner;
    int m_cachedModuleTicks{0};
    static constexpr int MODULE_CACHE_REFRESH_TICKS = 6;
};
} // namespace RAMFlux::Scheduler


