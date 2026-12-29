// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#include "FluxClassifier.h"
#include "core/Logger.h"
#include "process/ProcessCache.h"
#include "shared/Constants.h"
#include <algorithm>
#include <cmath>
#include <numeric>
namespace RAMFlux::Classifier {
using RAMFlux::Core::Logger;
FluxClassifier::FluxClassifier() = default;
bool FluxClassifier::initialize() {
    Logger::instance().info("[FluxClassifier] Initializing...");
    m_initialized.store(true);
    return true;
}
void FluxClassifier::shutdown() {
    m_initialized.store(false);
    std::lock_guard<std::mutex> lock(m_mutex);
    m_history.clear();
    Logger::instance().info("[FluxClassifier] Shutdown complete");
}
std::string FluxClassifier::name() const {
    return "FluxClassifier";
}
void FluxClassifier::recordSample(uint32_t pid, const std::string& processName, uint64_t workingSet) {
    if(!m_initialized.load()) return;
    std::lock_guard<std::mutex> lock(m_mutex);
    auto now = std::chrono::steady_clock::now();
    if(++m_recordCounter % 50 == 0) {
        constexpr auto staleThreshold = std::chrono::minutes(10);
        for (auto it = m_history.begin(); it != m_history.end(); ) {
            if (now - it->second.lastSampleTime > staleThreshold)
                it = m_history.erase(it);
            else
                ++it;
        }
    }
    auto& hist = m_history[pid];
    if(!hist.name.empty() && hist.name != processName) {
        hist.wsSamples.clear();
    }
    hist.name = processName;
    hist.wsSamples.push_back(workingSet);
    if(hist.wsSamples.size() > m_config.maxSamplesPerProcess) {
        hist.wsSamples.pop_front();
    }
    hist.lastSampleTime = now;
}
ProcessClassification FluxClassifier::classifyImpl(uint32_t pid) {
    auto it = m_history.find(pid);
    if(it == m_history.end() || it->second.wsSamples.empty()) {
        ProcessClassification c{};
        c.pid = pid;
        c.profile = ProcessMemoryProfile::Unknown;
        return c;
    }
    ProcessClassification c{};
    c.pid = pid;
    c.processName = it->second.name;
    const auto& samples = it->second.wsSamples;
    c.sampleCount = samples.size();
    c.currentWsGB = samples.back() / (1024.0 * 1024 * 1024);
    double sum = std::accumulate(samples.begin(), samples.end(), 0.0);
    c.meanWsGB = sum / samples.size() / (1024.0 * 1024 * 1024);
    double variance = 0.0;
    for(auto v : samples) {
        double diff = static_cast<double>(v) / (1024.0 * 1024 * 1024) - c.meanWsGB;
        variance += diff * diff;
    }
    c.stddevWsGB = std::sqrt(variance / samples.size());
    uint64_t maxSample = *std::max_element(samples.begin(), samples.end());
    c.peakToMeanRatio = (c.meanWsGB > 0.0) ? (static_cast<double>(maxSample) / (1024.0 * 1024 * 1024)) / c.meanWsGB : 1.0;
    if(samples.size() >= 10) {
        size_t window = samples.size() / 3;
        double firstThird = std::accumulate(samples.begin(), samples.begin() + window, 0.0) / window;
        double lastThird = std::accumulate(samples.end() - window, samples.end(), 0.0) / window;
        double minutes = ((samples.size() - window) * static_cast<double>(m_config.sampleInterval.count())) / 60.0;
        if(minutes > 0.0) {
            c.growthRateMBperMin = (static_cast<double>(lastThird) - firstThird) / (1024.0 * 1024) / minutes;
        }
    }
    c.profile = classifyPattern(samples);
    it->second.lastProfile = c.profile;
    switch(c.profile) {
        case ProcessMemoryProfile::Leaky:
            c.shouldTrim = (c.growthRateMBperMin > m_config.leakyGrowthThresholdMBperMin);
            c.shouldMonitor = true;
            c.recommendation = c.shouldTrim ? "Trim periodically — leak detected" : "Monitor for leakage";
            break;
        case ProcessMemoryProfile::Burst:
            c.shouldTrim = (c.currentWsGB > c.meanWsGB * 1.5);
            c.shouldMonitor = false;
            c.recommendation = c.shouldTrim ? "Trim after burst peak" : "Let burst settle";
            break;
        case ProcessMemoryProfile::Periodic:
            c.shouldMonitor = true;
            c.recommendation = "Track cycle — prepare trim at peak";
            break;
        case ProcessMemoryProfile::Steady:
            c.shouldMonitor = false;
            c.recommendation = "No action needed — stable usage";
            break;
        default:
            c.recommendation = "Need more samples";
            break;
    }
    double cv = (c.meanWsGB > 0.0) ? c.stddevWsGB / c.meanWsGB : 0.0;
    double confidence = 0.0;
    switch(c.profile) {
        case ProcessMemoryProfile::Steady: confidence = (cv < 0.1) ? 0.9 : (cv < 0.2) ? 0.7 : 0.5; break;
        case ProcessMemoryProfile::Burst: confidence = (c.peakToMeanRatio > 2.0) ? 0.85 : 0.6; break;
        case ProcessMemoryProfile::Periodic: confidence = (cv > 0.3 && c.sampleCount > 30) ? 0.8 : 0.5; break;
        case ProcessMemoryProfile::Leaky: confidence = (c.growthRateMBperMin > m_config.leakyGrowthThresholdMBperMin) ? 0.9 : 0.6; break;
        default: confidence = 0.3; break;
    }
    c.confidence = confidence;
    return c;
}
ProcessClassification FluxClassifier::classify(uint32_t pid) {
    std::lock_guard<std::mutex> lock(m_mutex);
    return classifyImpl(pid);
}
std::vector<ProcessClassification> FluxClassifier::classifyAll() {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<ProcessClassification> results;
    for(const auto& [pid, _] : m_history) {
        results.push_back(classifyImpl(pid));
    }
    return results;
}
ProcessMemoryProfile FluxClassifier::classifyPattern(const std::deque<uint64_t>& samples) {
    if(samples.size() < 10) return ProcessMemoryProfile::Unknown;
    uint64_t max_ws = *std::max_element(samples.begin(), samples.end());
    double mean = std::accumulate(samples.begin(), samples.end(), 0.0) / samples.size();
    double variance = 0.0;
    for(auto v : samples) {
        double diff = static_cast<double>(v) - mean;
        variance += diff * diff;
    }
    double stddev = std::sqrt(variance / samples.size());
    double cv = (mean > 0.0) ? stddev / mean : 0.0;
    double peakToMean = (mean > 0.0) ? static_cast<double>(max_ws) / mean : 1.0;
    size_t window = samples.size() / 3;
    double firstThird = std::accumulate(samples.begin(), samples.begin() + window, 0.0) / window;
    double lastThird = std::accumulate(samples.end() - window, samples.end(), 0.0) / window;
    double minutes = ((samples.size() - window) * static_cast<double>(m_config.sampleInterval.count())) / 60.0;
    double growthRate = (minutes > 0.0) ? (lastThird - firstThird) / minutes : 0.0;
    bool isLeaky = (growthRate > m_config.leakyGrowthThresholdMBperMin * 1024 * 1024)
        && samples.size() >= static_cast<size_t>(Constants::CL_LEAKY_MIN_SAMPLES);
    if(isLeaky) return ProcessMemoryProfile::Leaky;
    bool isBurst = (peakToMean > m_config.burstPeakToMeanRatio) && (cv > Constants::CL_BURST_CV_THRESHOLD);
    if(isBurst && samples.size() >= 15) return ProcessMemoryProfile::Burst;
    int zeroCrossings = 0;
    for(size_t i = 2; i < samples.size(); i++) {
        auto prev = samples[i-1];
        auto curr = samples[i];
        if((curr > prev && prev < samples[i-2]) || (curr < prev && prev > samples[i-2])) {
            zeroCrossings++;
        }
    }
    bool isPeriodic = (zeroCrossings >= static_cast<int>(m_config.periodicCyclesRequired))
        && (cv > Constants::CL_PERIODIC_CV_MIN) && (cv < Constants::CL_PERIODIC_CV_MAX);
    if(isPeriodic) return ProcessMemoryProfile::Periodic;
    bool isSteady = (cv < Constants::CL_STEADY_CV_THRESHOLD) && (peakToMean < Constants::CL_STEADY_PEAK_THRESHOLD);
    if(isSteady) return ProcessMemoryProfile::Steady;
    return ProcessMemoryProfile::Unknown;
}
void FluxClassifier::clearHistory(uint32_t pid) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_history.erase(pid);
}
void FluxClassifier::setConfig(const ClassifierConfig& cfg) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_config = cfg;
}
ClassifierConfig FluxClassifier::config() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_config;
}
size_t FluxClassifier::trackedProcessCount() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_history.size();
}
} // namespace RAMFlux::Classifier