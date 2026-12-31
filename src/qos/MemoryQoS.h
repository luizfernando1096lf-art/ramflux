// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>
#include <unordered_map>
namespace RAMFlux::Telemetry { struct MemorySnapshot; }
namespace RAMFlux::QoS {
struct QoSRule {
    std::wstring processPattern;
    uint64_t minWorkingSetBytes{0};
    uint64_t maxWorkingSetBytes{0};
    uint64_t maxCommitBytes{0};
    int pagePriority{-1};
    int ioPriority{-1};
    bool efficiencyMode{false};
    bool killOnViolation{false};
    bool active{true};
};
struct QoSViolation {
    uint32_t pid{0};
    std::wstring processName;
    std::string reason;
    std::chrono::steady_clock::time_point time;
    bool resolved{false};
};
struct QosSavedState {
    int originalPagePriority{5};
    int originalIoPriority{2};
    bool pagePrioritySaved{false};
    bool ioPrioritySaved{false};
    bool firewallApplied{false};
    bool efficiencyApplied{false};
    bool originalEfficiency{false};
    std::wstring processName;
};
struct QoSEnforcement {
    int rulesApplied{0};
    int violationsFound{0};
    int actionsTaken{0};
    int totalRules{0};
    std::vector<QoSViolation> activeViolations;
};
class MemoryQoS {
public:
    MemoryQoS();
    QoSEnforcement enforce(const Telemetry::MemorySnapshot& snap);
    void addRule(const QoSRule& rule);
    bool removeRule(size_t index);
    void clearRules();
    std::vector<QoSRule> rules() const;
    QoSEnforcement lastEnforcement() const;
    void reset();
    void setEnabled(bool enabled);
    bool isEnabled() const;
    // Persistence (QSettings shared INI: RAMFlux/RAMFlux, keys qosRules/qosEnabled)
    void loadRules();
    void saveRules() const;
    static constexpr int ENFORCE_INTERVAL_MS{5000};
    static constexpr int MAX_RULES{100};
    static constexpr size_t MAX_PATTERN_LEN{64};
private:
    bool matchPattern(const std::wstring& name, const std::wstring& pattern) const;
    void applyRule(uint32_t pid, const std::wstring& name, const QoSRule& rule,
        QoSEnforcement& enforcement);
    void persistLocked() const;
    std::vector<QoSRule> m_rules;
    QoSEnforcement m_lastEnforcement;
    mutable std::mutex m_mtx;
    std::atomic<bool> m_enabled{true};
    std::chrono::steady_clock::time_point m_lastEnforce;
    std::unordered_map<uint32_t, QosSavedState> m_qosApplied;
    bool revertQosState(uint32_t pid, QosSavedState& st);
    void revertAllQos();
};
} // namespace RAMFlux::QoS
