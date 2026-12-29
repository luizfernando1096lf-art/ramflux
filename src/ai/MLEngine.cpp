// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "MLEngine.h"
#include <algorithm>
#include <cmath>
#include <cfloat>
namespace RAMFlux::AI {
MLEngine::MLEngine() {
    for(int i = 0; i <= NUM_FEATURES; ++i) m_weights[i] = 0.0;
    for(int i = 0; i < NUM_FEATURES; ++i) { m_featureMean[i] = 0.0; m_featureStd[i] = 1.0; }
}
MLFeatures MLEngine::extractFeatures(const Telemetry::MemorySnapshot& snap,
    const std::chrono::steady_clock::time_point& lastCleanTime)
{
    MLFeatures f;
    f.hardFaultsPerSec = static_cast<double>(snap.hardFaultsPerSec);
    f.diskQueueLength = static_cast<double>(snap.diskQueueLength);
    f.standbyGB = snap.standbyRamGB();
    f.memoryPressure = static_cast<double>(snap.pressureScore);
    f.totalWsGB = static_cast<double>(snap.usedRam) / (1024.0 * 1024 * 1024);
    auto now = std::chrono::steady_clock::now();
    f.secondsSinceLastClean = std::chrono::duration<double>(now - lastCleanTime).count();
    std::lock_guard<std::mutex> lock(m_mtx);
    HistoryEntry entry{now, f};
    m_history.push_back(entry);
    while(m_history.size() > MAX_HISTORY) m_history.pop_front();
    size_t n = m_history.size();
    if(n >= 5) {
        double sum5 = 0.0;
        for(size_t i = n - 5; i < n; ++i)
            sum5 += m_history[i].features.hardFaultsPerSec;
        f.hardFaultsAvg5 = sum5 / 5.0;
    } else {
        f.hardFaultsAvg5 = f.hardFaultsPerSec;
    }
    auto slope = [&](size_t count, double MLFeatures::*field) -> double {
        if(n < 3 || count < 3) return 0.0;
        size_t start = count > n ? 0 : n - count;
        size_t pts = n - start;
        if(pts < 3) return 0.0;
        auto t0 = m_history[start].time;
        double sumX = 0.0, sumY = 0.0, sumXY = 0.0, sumX2 = 0.0;
        for(size_t i = start; i < n; ++i) {
            double x = std::chrono::duration<double>(m_history[i].time - t0).count();
            double y = m_history[i].features.*field;
            sumX += x; sumY += y; sumXY += x * y; sumX2 += x * x;
        }
        double denom = pts * sumX2 - sumX * sumX;
        return (std::abs(denom) > 1e-10) ? (pts * sumXY - sumX * sumY) / denom : 0.0;
    };
    f.hardFaultSlope = slope(10, &MLFeatures::hardFaultsPerSec);
    f.diskQueueSlope = slope(10, &MLFeatures::diskQueueLength);
    f.standbySlope = slope(10, &MLFeatures::standbyGB);
    return f;
}
double MLEngine::normalize(double value, size_t idx) const {
    double stddev = m_featureStd[idx];
    return (stddev > 1e-10) ? (value - m_featureMean[idx]) / stddev : value;
}
double MLEngine::predictRaw(const double normFeats[NUM_FEATURES]) const {
    double sum = m_weights[NUM_FEATURES];
    for(int i = 0; i < NUM_FEATURES; ++i)
        sum += normFeats[i] * m_weights[i];
    return sum;
}
MLPrediction MLEngine::predict(const MLFeatures& f) {
    MLPrediction pred;
    if(!m_enabled) return pred;
    std::lock_guard<std::mutex> lock(m_mtx);
    double feats[NUM_FEATURES];
    feats[0] = normalize(f.hardFaultsPerSec, 0);
    feats[1] = normalize(f.hardFaultsAvg5, 1);
    feats[2] = normalize(f.hardFaultSlope, 2);
    feats[3] = normalize(f.diskQueueLength, 3);
    feats[4] = normalize(f.diskQueueSlope, 4);
    feats[5] = normalize(f.standbyGB, 5);
    feats[6] = normalize(f.standbySlope, 6);
    feats[7] = normalize(f.memoryPressure, 7);
    feats[8] = normalize(f.totalWsGB, 8);
    feats[9] = normalize(f.secondsSinceLastClean, 9);
    double raw = predictRaw(feats);
    pred.score30s = std::clamp(raw, 0.0, 100.0);
    pred.sampleCount = m_totalSamples.load();
    double sampleConf = std::min(1.0, static_cast<double>(pred.sampleCount) / MIN_TRAIN_SAMPLES);
    pred.confidence = sampleConf * 0.8 + 0.2 * std::min(1.0, std::abs(raw) / 50.0);
    pred.warning = pred.score30s >= 50.0;
    pred.critical = pred.score30s >= 80.0;
    TrainRecord rec;
    rec.features = f;
    rec.predictedScore = pred.score30s;
    rec.time = std::chrono::steady_clock::now();
    m_pendingTrain.push_back(rec);
    while(m_pendingTrain.size() > MAX_HISTORY) m_pendingTrain.pop_front();
    return pred;
}
void MLEngine::trainUnlocked(const MLFeatures& before, double predictedScore, double actualScore) {
    if(!m_enabled) return;
    double error = predictedScore - actualScore;
    double feats[NUM_FEATURES];
    feats[0] = normalize(before.hardFaultsPerSec, 0);
    feats[1] = normalize(before.hardFaultsAvg5, 1);
    feats[2] = normalize(before.hardFaultSlope, 2);
    feats[3] = normalize(before.diskQueueLength, 3);
    feats[4] = normalize(before.diskQueueSlope, 4);
    feats[5] = normalize(before.standbyGB, 5);
    feats[6] = normalize(before.standbySlope, 6);
    feats[7] = normalize(before.memoryPressure, 7);
    feats[8] = normalize(before.totalWsGB, 8);
    feats[9] = normalize(before.secondsSinceLastClean, 9);
    for(int i = 0; i < NUM_FEATURES; ++i) {
        m_weights[i] -= m_learningRate * error * feats[i];
    }
    m_weights[NUM_FEATURES] -= m_learningRate * error;
    for(int i = 0; i < NUM_FEATURES; ++i) {
        double alpha = 1e-4;
        double oldMean = m_featureMean[i];
        m_featureMean[i] = oldMean * (1.0 - alpha) + feats[i] * alpha;
        double diff = feats[i] - oldMean;
        m_featureStd[i] = m_featureStd[i] * (1.0 - alpha) + std::abs(diff) * alpha;
        if(m_featureStd[i] < 1e-10) m_featureStd[i] = 1.0;
    }
    m_totalSamples++;
    double absErr = std::abs(error);
    double prevErr = m_totalError.load();
    m_totalError.store(prevErr + (absErr - prevErr) / static_cast<double>(m_totalSamples.load()));
}
void MLEngine::train(const MLFeatures& before, double predictedScore, double actualScore) {
    if(!m_enabled) return;
    std::lock_guard<std::mutex> lock(m_mtx);
    trainUnlocked(before, predictedScore, actualScore);
}
void MLEngine::processTraining(double currentPressureScore) {
    if(!m_enabled) return;
    std::lock_guard<std::mutex> lock(m_mtx);
    auto now = std::chrono::steady_clock::now();
    while(!m_pendingTrain.empty()) {
        auto& rec = m_pendingTrain.front();
        double elapsed = std::chrono::duration<double>(now - rec.time).count();
        if(elapsed >= 30.0) {
            trainUnlocked(rec.features, rec.predictedScore, currentPressureScore);
            m_pendingTrain.pop_front();
        } else {
            break;
        }
    }
}
MLTrainingStats MLEngine::stats() const {
    MLTrainingStats s;
    std::lock_guard<std::mutex> lock(m_mtx);
    s.totalSamples = m_totalSamples.load();
    s.meanError = m_totalError.load();
    s.accuracy = (s.totalSamples > 0)
        ? std::max(0.0, 100.0 - s.meanError) : 0.0;
    double mag = 0.0;
    for(int i = 0; i <= NUM_FEATURES; ++i) mag += m_weights[i] * m_weights[i];
    s.weightMagnitude = std::sqrt(mag);
    return s;
}
void MLEngine::reset() {
    std::lock_guard<std::mutex> lock(m_mtx);
    for(int i = 0; i <= NUM_FEATURES; ++i) m_weights[i] = 0.0;
    for(int i = 0; i < NUM_FEATURES; ++i) { m_featureMean[i] = 0.0; m_featureStd[i] = 1.0; }
    m_history.clear();
    m_pendingTrain.clear();
    m_totalSamples = 0;
    m_totalError = 0.0;
}
void MLEngine::setLearningRate(double lr) { m_learningRate = lr; }
double MLEngine::learningRate() const { return m_learningRate; }
void MLEngine::setEnabled(bool enabled) { m_enabled = enabled; }
bool MLEngine::isEnabled() const { return m_enabled.load(); }
} // namespace RAMFlux::AI
