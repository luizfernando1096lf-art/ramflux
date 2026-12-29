// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <string>
#include <vector>
#include <chrono>
#include "shared/Constants.h"
#include "telemetry/MemorySnapshot.h"
namespace RAMFlux::AI {
struct WorkloadInfo {
    Constants::WorkloadType type{Constants::WorkloadType::Unknown};
    double confidence{0.0};
    std::string triggeredBy;
    std::chrono::steady_clock::time_point detectedAt;
};
class WorkloadClassifier {
public:
    WorkloadClassifier();
    Constants::WorkloadType classify(const Telemetry::MemorySnapshot& snap);
    double confidence() const;
    std::string triggeredBy() const;
    Constants::WorkloadType currentType() const;
    bool hasChanged() const;
private:
    Constants::WorkloadType m_currentType{Constants::WorkloadType::Unknown};
    double m_currentConfidence{0.0};
    std::string m_triggeredBy;
    bool m_hasChanged{false};
    bool hasKnownGame(const std::vector<Telemetry::ProcessMemoryBreakdown>& processes) const;
    bool hasKnownMiner(const std::vector<Telemetry::ProcessMemoryBreakdown>& processes) const;
    bool hasKnownDev(const std::vector<Telemetry::ProcessMemoryBreakdown>& processes) const;
    bool hasKnownMedia(const std::vector<Telemetry::ProcessMemoryBreakdown>& processes) const;
    bool hasKnownHeavy(const std::vector<Telemetry::ProcessMemoryBreakdown>& processes) const;
    double estimateIdleConfidence(double cpuUsage, uint64_t memoryLoad) const;
};
} // namespace RAMFlux::AI
