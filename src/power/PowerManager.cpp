// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "PowerManager.h"
#include "core/FluxCore.h"
#include "core/ModuleManager.h"
#include "core/Logger.h"
#include "scheduler/FluxScheduler.h"
#include "cleaner/FluxCleaner.h"
#include "shared/StartupMarker.h"
#include <algorithm>
#include <thread>

namespace RAMFlux::Power {

static std::string ws2s(const std::wstring& ws) {
    if(ws.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if(len <= 0) return {};
    std::string s(len, 0);
    WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), static_cast<int>(ws.size()), s.data(), len, nullptr, nullptr);
    return s;
}

PowerManager::PowerManager() = default;
PowerManager::~PowerManager() { shutdown(); }

bool PowerManager::initialize() {
    m_running = true;
    m_lastState = PowerState{};
    auto ps = NtApi::getPowerStatus();
    m_lastState.onAC = ps.onAC;
    m_lastState.batteryPercent = ps.batteryPercent;
    m_lastState.batteryLifeSeconds = ps.batteryLifeSeconds;
    m_lastState.charging = ps.charging;
    try {
        auto plan = NtApi::getActivePowerPlan();
        m_lastState.activePlanName = ws2s(plan.friendlyName);
    } catch(...) {
        m_lastState.activePlanName = "Unknown";
    }
    m_thread = std::thread(&PowerManager::monitorLoop, this);
    Core::Logger::instance().info("[PowerManager] Initialized");
    return true;
}

void PowerManager::shutdown() {
    m_running = false;
    if(m_thread.joinable()) m_thread.join();
}

std::string PowerManager::name() const { return "PowerManager"; }

PowerState PowerManager::currentState() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_lastState;
}

std::vector<NtApi::PowerPlanInfo> PowerManager::availablePlans() const {
    return NtApi::getAvailablePowerPlans();
}

bool PowerManager::setPowerPlan(const std::wstring& planName) {
    auto plans = NtApi::getAvailablePowerPlans();
    for(auto& p : plans) {
        if(p.friendlyName == planName) {
            return NtApi::setActivePowerPlan(p.schemeGuid);
        }
    }
    return false;
}

bool PowerManager::setPowerPlanByGuid(const GUID& guid) {
    return NtApi::setActivePowerPlan(guid);
}

bool PowerManager::isOnBattery() const { return !currentState().onAC; }
uint8_t PowerManager::batteryPercent() const { return currentState().batteryPercent; }

bool PowerManager::setBatteryBoostEnabled(bool enabled) { m_batteryBoostEnabled = enabled; return true; }
bool PowerManager::isBatteryBoostEnabled() const { return m_batteryBoostEnabled.load(); }
void PowerManager::setBatteryLowThreshold(int percent) { m_lowThreshold = std::clamp(percent, 5, 50); }
int PowerManager::batteryLowThreshold() const { return m_lowThreshold.load(); }
void PowerManager::setBatteryCriticalThreshold(int percent) { m_criticalThreshold = std::clamp(percent, 3, 25); }
int PowerManager::batteryCriticalThreshold() const { return m_criticalThreshold.load(); }

uint64_t PowerManager::onPowerStateChanged(PowerCallback cb) {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto id = m_nextSubId++;
    m_subs.push_back({id, std::move(cb)});
    return id;
}

bool PowerManager::unsubscribe(uint64_t id) {
    std::lock_guard<std::mutex> lock(m_mutex);
    for(auto it = m_subs.begin(); it != m_subs.end(); ++it) {
        if(it->id == id) {
            m_subs.erase(it);
            return true;
        }
    }
    return false;
}

void PowerManager::monitorLoop() {
    while(m_running) {
        try {
            RAMFlux::markStartup("monitorLoop::getPowerStatus");
            auto ps = NtApi::getPowerStatus();
            RAMFlux::markStartup("monitorLoop::after getPowerStatus");
            bool changed = false;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                PowerState newState;
                newState.onAC = ps.onAC;
                newState.batteryPercent = ps.batteryPercent;
                newState.batteryLifeSeconds = ps.batteryLifeSeconds;
                newState.charging = ps.charging;
                newState.planChanged = false;
                {
                    auto plan = NtApi::getActivePowerPlan();
                    newState.activePlanName = ws2s(plan.friendlyName);
                    newState.planChanged = (newState.activePlanName != m_lastState.activePlanName);
                }
                if(newState.onAC != m_lastState.onAC
                    || newState.charging != m_lastState.charging
                    || abs(static_cast<int>(newState.batteryPercent) - static_cast<int>(m_lastState.batteryPercent)) >= 5
                    || newState.planChanged) {
                    changed = true;
                    m_lastState = newState;
                }
            }
            if(changed) {
                auto state = currentState();
                applyBatteryBoost(!state.onAC, state.batteryPercent);
                std::vector<Sub> subsCopy;
                {
                    std::lock_guard<std::mutex> lock(m_mutex);
                    subsCopy = m_subs;
                }
                for(auto& sub : subsCopy) sub.cb(state);
                std::string msg = "[PowerManager] ";
                if(!state.onAC) {
                    msg += "Battery: " + std::to_string(state.batteryPercent) + "%";
                    if(state.charging) msg += " (charging)";
                    if(state.batteryPercent <= static_cast<uint8_t>(m_criticalThreshold.load()))
                        msg += " CRITICAL";
                    else if(state.batteryPercent <= static_cast<uint8_t>(m_lowThreshold.load()))
                        msg += " LOW";
                } else {
                    msg += "AC power";
                }
                if(state.planChanged)
                    msg += " | Plan: " + state.activePlanName;
                Core::Logger::instance().info(msg);
            }
        } catch(const std::exception& e) {
            Core::Logger::instance().error(std::string("[PowerManager] Monitor error: ") + e.what());
        } catch(...) {
            Core::Logger::instance().error("[PowerManager] Unknown monitor error");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(m_pollIntervalMs.load()));
    }
}

void PowerManager::applyBatteryBoost(bool onBattery, uint8_t percent) {
    if(!m_batteryBoostEnabled.load()) return;
    bool boost = onBattery;
    auto& mm = Core::FluxCore::instance().moduleManager();
    auto* scheduler = dynamic_cast<Scheduler::FluxScheduler*>(mm.getModule("FluxScheduler"));
    if(scheduler) scheduler->setBatteryBoost(boost);
    auto* cleaner = dynamic_cast<Cleaner::FluxCleaner*>(mm.getModule("FluxCleaner"));
    if(cleaner) {
        cleaner->setBatteryAware(boost);
        if(boost) {
            int saved = m_savedCleanerCooldownMs.load();
            if(saved < 0) {
                m_savedCleanerCooldownMs.store(cleaner->cooldownMs());
            }
            cleaner->setCooldownMs(std::max(cleaner->cooldownMs(), 60000));
        } else {
            int saved = m_savedCleanerCooldownMs.exchange(-1);
            if(saved >= 0) cleaner->setCooldownMs(saved);
        }
    }
}

} // namespace RAMFlux::Power
