// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <deque>
#include <cstdint>
#include <chrono>
#include "telemetry/MemorySnapshot.h"
namespace RAMFlux::AI {
struct PredictionResult {
    double predictedPressure{0.0};
    double predictedFreeGB{0.0};
    double predictedHardFaults{0.0};
    double confidence{0.0};
    double trendSlope{0.0};
    double shortTermSlope{0.0};
    double mediumTermSlope{0.0};
    double rSquared{0.0};
    std::chrono::steady_clock::time_point validUntil;
};
struct AnomalyResult {
    bool isAnomaly{false};
    double deviation{0.0};
    double currentValue{0.0};
    double expectedValue{0.0};
    std::string metricName;
};
class PressurePredictor {
public:
    PressurePredictor();
    void feed(const Telemetry::MemorySnapshot& snap);
    PredictionResult predict(int secondsAhead) const;
    AnomalyResult detectAnomaly() const;
    double trendSlope() const;
    size_t sampleCount() const;
    void reset();
private:
    struct Sample {
        std::chrono::steady_clock::time_point time;
        double pressureScore;
        double usedRamGB;
        double freeRamGB;
        double hardFaultsPerSec;
    };
    std::deque<Sample> m_samples;
    size_t m_maxSamples{3600};
    int m_shortWindow{6};
    int m_mediumWindow{30};
    double computeSlope(const std::deque<Sample>& samples) const;
    double computeRSquared(const std::deque<Sample>& samples, double slope) const;
    double meanPressure() const;
    double stddevPressure() const;
    AnomalyResult detectAnomalyOn(const std::vector<double>& values, const std::string& metricName) const;
};
} // namespace RAMFlux::AI
