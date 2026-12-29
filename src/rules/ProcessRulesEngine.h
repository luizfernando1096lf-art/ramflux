// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#pragma once
#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <map>
#include <set>
#include <unordered_map>
#include <vector>
#include <cstdint>
#include "core/IModule.h"
#include "RuleTypes.h"
namespace RAMFlux::Rules {
struct AppliedRule {
    uint32_t pid{0};
    RuleType type{RuleType::CpuPriority};
    uint64_t originalValue{0};
    std::chrono::steady_clock::time_point appliedAt;
    uint64_t ruleId{0};
    std::string processName;
};
class ProcessRulesEngine : public Core::IModule {
public:
    ProcessRulesEngine();
    ~ProcessRulesEngine() override;
    bool initialize() override;
    void shutdown() override;
    std::string name() const override;
    bool addRule(const ProcessRule& rule);
    bool removeRule(uint64_t ruleId);
    bool setRuleEnabled(uint64_t ruleId, bool enabled);
    std::vector<ProcessRule> allRules() const;
    std::vector<ProcessRule> watchdogRules() const;
    std::vector<ProcessRule> persistentRules() const;
    bool isEnabled() const { return m_enabled.load(); }
    void setEnabled(bool enabled);
    bool isWatchdogEnabled() const { return m_watchdogEnabled.load(); }
    void setWatchdogEnabled(bool enabled);
    void setCurrentWorkload(int workload);
    int currentWorkload() const;
    void applyRulesToProcess(uint32_t pid, const std::string& processName);
    void removeProcess(uint32_t pid);
    int activeRuleCount() const;
private:
    void watchdogLoop();
    bool applySingleRule(uint32_t pid, const ProcessRule& rule);
    void revertAppliedRule(const AppliedRule& ar, uint32_t pid);
    uint64_t getOriginalPriority(uint32_t pid, RuleType type);
    uint64_t nextRuleId();
    bool matchPattern(const std::string& processName, const std::string& pattern) const;
    void persistRules();
    void loadRules();
    std::thread m_watchdogThread;
    mutable std::mutex m_mutex;
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_enabled{true};
    std::atomic<bool> m_watchdogEnabled{true};
    std::atomic<int> m_currentWorkload{0};
    std::vector<ProcessRule> m_rules;
    std::vector<AppliedRule> m_appliedRules;
    std::atomic<uint64_t> m_nextRuleId{1};
    std::chrono::steady_clock::time_point m_lastWatchdogCheck;
    std::map<std::pair<uint32_t, uint64_t>, std::chrono::steady_clock::time_point> m_watchdogTriggerTimes;
    // Tracks (pid, ruleId) pairs already suspended by a watchdog rule so we never
    // nest NtSuspendProcess calls on the same process.
    std::set<std::pair<uint32_t, uint64_t>> m_watchdogSuspended;
};
} // namespace RAMFlux::Rules
