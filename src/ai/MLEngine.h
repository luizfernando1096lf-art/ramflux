// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <atomic>
#include <deque>
#include <mutex>
#include <chrono>
#include <cstddef>
#include "telemetry/MemorySnapshot.h"
namespace RAMFlux::AI {
struct MLFeatures {
    double hardFaultsPerSec{0.0};
    double hardFaultsAvg5{0.0};
    double hardFaultSlope{0.0};
    double diskQueueLength{0.0};
    double diskQueueSlope{0.0};
    double standbyGB{0.0};
    double standbySlope{0.0};
    double memoryPressure{0.0};
    double totalWsGB{0.0};
    double secondsSinceLastClean{0.0};
};
struct MLPrediction {
    double score30s{0.0};
    double confidence{0.0};
    bool warning{false};
    bool critical{false};
    int sampleCount{0};
};
struct MLTrainingStats {
    int totalSamples{0};
    double meanError{0.0};
    double accuracy{0.0};
    double weightMagnitude{0.0};
};
class MLEngine {
public:
    MLEngine();
    MLFeatures extractFeatures(const Telemetry::MemorySnapshot& snap,
        const std::chrono::steady_clock::time_point& lastCleanTime);
    MLPrediction predict(const MLFeatures& f);
    void train(const MLFeatures& before, double predictedScore, double actualScore);
    void processTraining(double currentPressureScore);
    MLTrainingStats stats() const;
    void reset();
    void setLearningRate(double lr);
    double learningRate() const;
    void setEnabled(bool enabled);
    bool isEnabled() const;
    static constexpr size_t MAX_HISTORY{60};
    static constexpr int NUM_FEATURES{10};
    static constexpr int MIN_TRAIN_SAMPLES{10};
private:
    struct HistoryEntry {
        std::chrono::steady_clock::time_point time;
        MLFeatures features;
    };
    struct TrainRecord {
        MLFeatures features;
        double predictedScore{0.0};
        std::chrono::steady_clock::time_point time;
    };
    void trainUnlocked(const MLFeatures& before, double predictedScore, double actualScore);
    double normalize(double value, size_t featureIdx) const;
    double predictRaw(const double normFeats[NUM_FEATURES]) const;
    double m_weights[NUM_FEATURES + 1]{};
    double m_featureMean[NUM_FEATURES]{};
    double m_featureStd[NUM_FEATURES]{};
    std::atomic<double> m_learningRate{0.01};
    std::deque<HistoryEntry> m_history;
    std::deque<TrainRecord> m_pendingTrain;
    mutable std::mutex m_mtx;
    std::atomic<bool> m_enabled{true};
    std::atomic<int> m_totalSamples{0};
    std::atomic<double> m_totalError{0.0};
};
} // namespace RAMFlux::AI
