// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "ProfileManager.h"
#include "core/EventBus.h"
#include "shared/Constants.h"
#include "core/Logger.h"
#include <algorithm>
namespace RAMFlux::Profiles {
using RAMFlux::Core::Logger;
ProfileManager::ProfileManager() = default;
bool ProfileManager::initialize() {    Logger::instance().info("[ProfileManager] Initializing with Balanced profile");    m_initialized = true;
    return true;
}
void ProfileManager::shutdown() {    m_initialized = false;
    Logger::instance().info("[ProfileManager] Shutdown complete");
}
std::string ProfileManager::name() const {
return "ProfileManager";
}
Constants::ProfileType ProfileManager::activeProfile() const {
return m_activeProfile.load();
}
void ProfileManager::setProfile(Constants::ProfileType profile) {    int pidx = static_cast<int>(profile);    constexpr int MAX_PROFILE = static_cast<int>(Constants::ProfileType::Custom);    if(pidx < 0 || pidx > MAX_PROFILE) {        Logger::instance().warn(std::string("[ProfileManager] Invalid profile index: ")        + std::to_string(pidx) + ", defaulting to Balanced");        pidx = 1;        profile = Constants::ProfileType::Balanced;    }    m_activeProfile.store(profile);
    Logger::instance().info(std::string("[ProfileManager] Switched to profile: ")        + Constants::ProfileNames[pidx]);    Core::EventBus::instance().post(Constants::EventType::ProfileChanged);
    std::vector<ProfileCallback> cbs;    {        std::lock_guard<std::mutex> lock(m_mutex);        for(auto& sub : m_callbacks) cbs.push_back(sub.cb);    }    for(auto& cb : cbs) {        cb(profile);    }}
ProfileConfig ProfileManager::configForProfile(Constants::ProfileType profile) const {    ProfileConfig cfg;
    switch(profile) {
case Constants::ProfileType::Economy:            cfg.cooldownMs = 90000;            cfg.autoCleanEnabled = true;            cfg.aggressiveTrim = false;            cfg.gameMode = false;            cfg.leakDetection = true;            cfg.pollingIntervalMs = 20000;            cfg.pressureThreshold = 65;            cfg.standbyThresholdMB = 4096;            cfg.freeMemThresholdMB = 512;            cfg.name = "Economy";
     break;
case Constants::ProfileType::Balanced:            cfg.cooldownMs = 45000;            cfg.autoCleanEnabled = true;            cfg.aggressiveTrim = false;            cfg.gameMode = true;            cfg.leakDetection = true;            cfg.pollingIntervalMs = 15000;            cfg.pressureThreshold = 55;            cfg.standbyThresholdMB = 2048;            cfg.freeMemThresholdMB = 1024;            cfg.name = "Balanced";
     break;
case Constants::ProfileType::Performance:            cfg.cooldownMs = 30000;            cfg.autoCleanEnabled = true;            cfg.aggressiveTrim = false;            cfg.gameMode = false;            cfg.leakDetection = true;            cfg.pollingIntervalMs = 10000;            cfg.pressureThreshold = 45;            cfg.standbyThresholdMB = 2048;            cfg.freeMemThresholdMB = 2048;            cfg.name = "Performance";
     break;
case Constants::ProfileType::Gaming:            cfg.cooldownMs = 120000;            cfg.autoCleanEnabled = false;            cfg.aggressiveTrim = false;            cfg.gameMode = true;            cfg.leakDetection = false;            cfg.pollingIntervalMs = 20000;            cfg.pressureThreshold = 75;            cfg.standbyThresholdMB = 2048;            cfg.freeMemThresholdMB = 4096;            cfg.name = "Gaming";
    break;
case Constants::ProfileType::Mining:            cfg.cooldownMs = 90000;            cfg.autoCleanEnabled = true;            cfg.aggressiveTrim = false;            cfg.gameMode = false;            cfg.leakDetection = false;            cfg.pollingIntervalMs = 20000;            cfg.pressureThreshold = 65;            cfg.standbyThresholdMB = 8192;            cfg.freeMemThresholdMB = 512;            cfg.name = "Mining";
     break;
case Constants::ProfileType::Custom: {            std::lock_guard<std::mutex> lock(m_mutex);            cfg = m_customConfig;            cfg.name = "Custom";
    break; }
    }
return cfg;
}
ProfileConfig ProfileManager::currentConfig() const {
return configForProfile(m_activeProfile.load());
}
void ProfileManager::setCustomConfig(const ProfileConfig& cfg) {
    ProfileConfig v = cfg;
    v.cooldownMs = std::clamp(v.cooldownMs, 5000, 3600000);
    v.pollingIntervalMs = std::clamp(v.pollingIntervalMs, 1000, 60000);
    v.pressureThreshold = std::clamp(v.pressureThreshold, 10, 95);
    v.standbyThresholdMB = std::clamp<uint64_t>(v.standbyThresholdMB, 256, 16384);
    v.freeMemThresholdMB = std::clamp<uint64_t>(v.freeMemThresholdMB, 256, 16384);
    if(v.name.size() > 32) v.name = v.name.substr(0,32);
    std::lock_guard<std::mutex> lock(m_mutex);
    m_customConfig = v;
}
ProfileConfig ProfileManager::customConfig() const {    std::lock_guard<std::mutex> lock(m_mutex);    return m_customConfig;
}
uint64_t ProfileManager::onProfileChanged(ProfileCallback cb) {    std::lock_guard<std::mutex> lock(m_mutex);    uint64_t tok = m_nextToken++;    m_callbacks.push_back({tok, std::move(cb)});    return tok;
}
bool ProfileManager::unsubscribeProfileChanged(uint64_t token) {
    std::lock_guard<std::mutex> lock(m_mutex);
    for(auto it = m_callbacks.begin(); it != m_callbacks.end(); ++it) {
        if(it->token == token) {
            m_callbacks.erase(it);
            return true;
        }
    }
    return false;
}} // namespace RAMFlux::Profiles


