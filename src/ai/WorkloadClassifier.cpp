// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "WorkloadClassifier.h"
#include <algorithm>
#include <cctype>
#include <windows.h>
namespace RAMFlux::AI {
using RAMFlux::Constants::WorkloadType;
WorkloadClassifier::WorkloadClassifier() = default;
static std::string exeFromPath(const std::wstring& path) {
    auto pos = path.find_last_of(L"\\/");
    std::wstring name = (pos != std::wstring::npos) ? path.substr(pos + 1) : path;
    for(auto& c : name) c = towlower(c);
    int len = WideCharToMultiByte(CP_UTF8, 0, name.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if(len <= 1) return {};
    std::string result(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, name.c_str(), -1, result.data(), len, nullptr, nullptr);
    result.resize(static_cast<size_t>(len) - 1);
    return result;
}
bool WorkloadClassifier::hasKnownMiner(const std::vector<Telemetry::ProcessMemoryBreakdown>& procs) const {
    auto miners = Constants::knownMiners();
    for(const auto& p : procs) {
        std::string exe = exeFromPath(p.name);
        if(std::find(miners.begin(), miners.end(), exe) != miners.end())
            return true;
    }
    return false;
}
bool WorkloadClassifier::hasKnownGame(const std::vector<Telemetry::ProcessMemoryBreakdown>& procs) const {
    auto games = Constants::knownGames();
    for(const auto& p : procs) {
        std::string exe = exeFromPath(p.name);
        if(std::find(games.begin(), games.end(), exe) != games.end())
            return true;
    }
    return false;
}
bool WorkloadClassifier::hasKnownDev(const std::vector<Telemetry::ProcessMemoryBreakdown>& procs) const {
    auto devs = Constants::knownDevelopment();
    for(const auto& p : procs) {
        std::string exe = exeFromPath(p.name);
        if(std::find(devs.begin(), devs.end(), exe) != devs.end())
            return true;
    }
    return false;
}
bool WorkloadClassifier::hasKnownMedia(const std::vector<Telemetry::ProcessMemoryBreakdown>& procs) const {
    auto media = Constants::knownMedia();
    for(const auto& p : procs) {
        std::string exe = exeFromPath(p.name);
        if(std::find(media.begin(), media.end(), exe) != media.end())
            return true;
    }
    return false;
}
bool WorkloadClassifier::hasKnownHeavy(const std::vector<Telemetry::ProcessMemoryBreakdown>& procs) const {
    auto heavy = Constants::knownHeavyCompute();
    for(const auto& p : procs) {
        std::string exe = exeFromPath(p.name);
        if(std::find(heavy.begin(), heavy.end(), exe) != heavy.end())
            return true;
    }
    return false;
}
double WorkloadClassifier::estimateIdleConfidence(double cpuUsage, uint64_t memoryLoad) const {
    double score = 0.0;
    if(cpuUsage < 5.0) score += 0.5;
    else if(cpuUsage < 15.0) score += 0.25;
    if(memoryLoad < 30) score += 0.5;
    else if(memoryLoad < 50) score += 0.25;
    return std::min(1.0, score);
}
WorkloadType WorkloadClassifier::classify(const Telemetry::MemorySnapshot& snap) {
    auto& procs = snap.topProcesses;
    m_hasChanged = false;
    WorkloadType newType = WorkloadType::Unknown;
    double newConfidence = 0.0;
    std::string newTrigger;
    if(hasKnownMiner(procs)) {
        newType = WorkloadType::Mining;
        newConfidence = 0.90;
        newTrigger = "miner_process";
    } else if(hasKnownGame(procs)) {
        newType = WorkloadType::Gaming;
        newConfidence = 0.85;
        newTrigger = "game_process";
    } else if(hasKnownHeavy(procs)) {
        newType = WorkloadType::HeavyComputation;
        newConfidence = 0.80;
        newTrigger = "heavy_process";
    } else if(hasKnownDev(procs)) {
        newType = WorkloadType::Development;
        newConfidence = 0.75;
        newTrigger = "dev_process";
    } else if(hasKnownMedia(procs)) {
        newType = WorkloadType::Media;
        newConfidence = 0.70;
        newTrigger = "media_process";
    } else {
        double idleConf = estimateIdleConfidence(snap.cpuUsage, snap.memoryLoad);
        if(idleConf >= 0.5) {
            newType = WorkloadType::Idle;
            newConfidence = idleConf;
            newTrigger = "low_activity";
        } else {
            newType = WorkloadType::Office;
            newConfidence = 0.50;
            newTrigger = "default_general";
        }
    }
    if(newType != m_currentType) {
        m_hasChanged = true;
    }
    m_currentType = newType;
    m_currentConfidence = newConfidence;
    m_triggeredBy = newTrigger;
    return m_currentType;
}
double WorkloadClassifier::confidence() const { return m_currentConfidence; }
std::string WorkloadClassifier::triggeredBy() const { return m_triggeredBy; }
WorkloadType WorkloadClassifier::currentType() const { return m_currentType; }
bool WorkloadClassifier::hasChanged() const { return m_hasChanged; }
} // namespace RAMFlux::AI
