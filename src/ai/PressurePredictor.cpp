// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "PressurePredictor.h"
#include "shared/Constants.h"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <cfloat>
namespace RAMFlux::AI {
PressurePredictor::PressurePredictor() = default;
void PressurePredictor::feed(const Telemetry::MemorySnapshot& snap) {
    Sample s;
    s.time = std::chrono::steady_clock::now();
    s.pressureScore = static_cast<double>(snap.pressureScore);
    s.usedRamGB = snap.usedRamGB();
    s.freeRamGB = snap.freeRamGB();
    s.hardFaultsPerSec = static_cast<double>(snap.hardFaultsPerSec);
    m_samples.push_back(s);
    while (m_samples.size() > m_maxSamples) {
        m_samples.pop_front();
    }
}
PredictionResult PressurePredictor::predict(int secondsAhead) const {
    PredictionResult result;
    if (m_samples.size() < 5) {
        result.confidence = 0.0;
        return result;
    }
    auto lastN = [&](int n) -> std::deque<Sample> {
        if (static_cast<int>(m_samples.size()) < n) n = static_cast<int>(m_samples.size());
        return std::deque<Sample>(m_samples.end() - n, m_samples.end());
    };
    auto shortSamp = lastN(m_shortWindow);
    auto medSamp = lastN(m_mediumWindow);
    double slopeShort = computeSlope(shortSamp);
    double slopeMed = computeSlope(medSamp);
    double slopeLong = computeSlope(m_samples);
    double r2Short = computeRSquared(shortSamp, slopeShort);
    double r2Med = computeRSquared(medSamp, slopeMed);
    const auto& latest = m_samples.back();
    double blendShort = std::clamp(1.0 - secondsAhead / 120.0, 0.0, 1.0);
    double blendMed = std::clamp(1.0 - std::abs(secondsAhead - 60) / 60.0, 0.0, 1.0);
    double blendLong = std::clamp(secondsAhead / 120.0, 0.0, 1.0);
    double total = blendShort + blendMed + blendLong;
    if (total > 0.0) {
        blendShort /= total; blendMed /= total; blendLong /= total;
    }
    double effectiveSlope = slopeShort * blendShort + slopeMed * blendMed + slopeLong * blendLong;
    double predicted = latest.pressureScore + effectiveSlope * secondsAhead;
    result.predictedPressure = std::clamp(predicted, 0.0, 100.0);
    result.predictedFreeGB = std::max(0.0, latest.freeRamGB + (-effectiveSlope * secondsAhead * 0.02));
    result.predictedHardFaults = std::max(0.0, latest.hardFaultsPerSec + effectiveSlope * secondsAhead * 0.5);
    result.trendSlope = slopeLong;
    result.shortTermSlope = slopeShort;
    result.mediumTermSlope = slopeMed;
    result.rSquared = r2Med > 0.0 ? r2Med : r2Short;
    result.validUntil = latest.time + std::chrono::seconds(secondsAhead);
    double horizonDecay = std::clamp(1.0 - secondsAhead / 300.0, 0.1, 1.0);
    double sampleConf = std::clamp(static_cast<double>(m_samples.size()) / 30.0, 0.1, 1.0);
    double fitConf = std::clamp(result.rSquared, 0.0, 1.0);
    result.confidence = std::clamp(fitConf * horizonDecay * sampleConf, 0.0, 0.95);
    return result;
}
AnomalyResult PressurePredictor::detectAnomaly() const {
    if (m_samples.size() < Constants::AI_ANOMALY_WINDOW_SIZE) {
        return AnomalyResult{};
    }
    size_t start = m_samples.size() - Constants::AI_ANOMALY_WINDOW_SIZE;
    std::vector<double> pressVals, freeVals, faultVals;
    pressVals.reserve(Constants::AI_ANOMALY_WINDOW_SIZE);
    freeVals.reserve(Constants::AI_ANOMALY_WINDOW_SIZE);
    faultVals.reserve(Constants::AI_ANOMALY_WINDOW_SIZE);
    for (size_t i = start; i < m_samples.size(); ++i) {
        pressVals.push_back(m_samples[i].pressureScore);
        freeVals.push_back(m_samples[i].freeRamGB);
        faultVals.push_back(m_samples[i].hardFaultsPerSec);
    }
    auto pressureAnom = detectAnomalyOn(pressVals, "pressure");
    auto freeAnom = detectAnomalyOn(freeVals, "freeRam");
    auto faultAnom = detectAnomalyOn(faultVals, "hardFaults");
    if (pressureAnom.isAnomaly && pressureAnom.deviation > freeAnom.deviation && pressureAnom.deviation > faultAnom.deviation)
        return pressureAnom;
    if (freeAnom.isAnomaly && freeAnom.deviation > faultAnom.deviation)
        return freeAnom;
    return faultAnom;
}
double PressurePredictor::trendSlope() const {
    return computeSlope(m_samples);
}
size_t PressurePredictor::sampleCount() const { return m_samples.size(); }
void PressurePredictor::reset() { m_samples.clear(); }
double PressurePredictor::computeSlope(const std::deque<Sample>& samples) const {
    if (samples.size() < 2) return 0.0;
    auto t0 = samples.front().time;
    size_t n = samples.size();
    double sumX = 0.0, sumY = 0.0, sumXY = 0.0, sumX2 = 0.0;
    for (size_t i = 0; i < n; ++i) {
        double x = std::chrono::duration<double>(samples[i].time - t0).count();
        double y = samples[i].pressureScore;
        sumX += x; sumY += y; sumXY += x * y; sumX2 += x * x;
    }
    double denom = n * sumX2 - sumX * sumX;
    return (denom > 1e-10) ? (n * sumXY - sumX * sumY) / denom : 0.0;
}
double PressurePredictor::computeRSquared(const std::deque<Sample>& samples, double slope) const {
    if (samples.size() < 3) return 0.0;
    auto t0 = samples.front().time;
    size_t n = samples.size();
    double sumX = 0.0, sumY = 0.0;
    for (const auto& s : samples) {
        double x = std::chrono::duration<double>(s.time - t0).count();
        sumX += x;
        sumY += s.pressureScore;
    }
    double xMean = sumX / n;
    double yMean = sumY / n;
    double intercept = yMean - slope * xMean;
    double ssRes = 0.0, ssTot = 0.0;
    for (const auto& s : samples) {
        double x = std::chrono::duration<double>(s.time - t0).count();
        double yPred = intercept + slope * x;
        double resid = s.pressureScore - yPred;
        ssRes += resid * resid;
        double diff = s.pressureScore - yMean;
        ssTot += diff * diff;
    }
    if (ssTot < 1e-10) return 0.0;
    return 1.0 - ssRes / ssTot;
}
double PressurePredictor::meanPressure() const {
    if (m_samples.empty()) return 0.0;
    double sum = 0.0;
    for (const auto& s : m_samples) sum += s.pressureScore;
    return sum / m_samples.size();
}
double PressurePredictor::stddevPressure() const {
    if (m_samples.size() < 2) return 0.0;
    double m = meanPressure();
    double accum = 0.0;
    for (const auto& s : m_samples) accum += (s.pressureScore - m) * (s.pressureScore - m);
    return std::sqrt(accum / (m_samples.size() - 1));
}
AnomalyResult PressurePredictor::detectAnomalyOn(const std::vector<double>& values, const std::string& metricName) const {
    AnomalyResult result;
    result.metricName = metricName;
    if (values.size() < 2) return result;
    double sum = std::accumulate(values.begin(), values.end(), 0.0);
    double m = sum / values.size();
    double accum = 0.0;
    for (double v : values) accum += (v - m) * (v - m);
    double sd = std::sqrt(accum / (values.size() - 1));
    double current = values.back();
    double deviation = (sd > 1e-10) ? std::abs(current - m) / sd : 0.0;
    result.currentValue = current;
    result.expectedValue = m;
    result.deviation = deviation;
    result.isAnomaly = (deviation >= Constants::AI_ANOMALY_STDDEV_THRESHOLD);
    return result;
}
} // namespace RAMFlux::AI
