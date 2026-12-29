// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <cstdint>
#include <windows.h>
#include "core/IModule.h"
#include "ntapi/FluxNTAPI.h"
namespace RAMFlux::Power {

struct PowerState {
    bool onAC{true};
    uint8_t batteryPercent{100};
    uint32_t batteryLifeSeconds{0};
    bool charging{false};
    std::string activePlanName;
    bool planChanged{false};
};

class PowerManager : public Core::IModule {
public:
    PowerManager();
    ~PowerManager() override;
    bool initialize() override;
    void shutdown() override;
    std::string name() const override;
    PowerState currentState() const;
    std::vector<NtApi::PowerPlanInfo> availablePlans() const;
    bool setPowerPlan(const std::wstring& planName);
    bool setPowerPlanByGuid(const GUID& guid);
    bool isOnBattery() const;
    uint8_t batteryPercent() const;
    bool setBatteryBoostEnabled(bool enabled);
    bool isBatteryBoostEnabled() const;
    void setBatteryLowThreshold(int percent);
    int batteryLowThreshold() const;
    void setBatteryCriticalThreshold(int percent);
    int batteryCriticalThreshold() const;

    using PowerCallback = std::function<void(const PowerState&)>;
    uint64_t onPowerStateChanged(PowerCallback cb);
    bool unsubscribe(uint64_t id);

private:
    void monitorLoop();
    void applyBatteryBoost(bool onBattery, uint8_t percent);
    std::thread m_thread;
    std::atomic<bool> m_running{false};
    std::atomic<int> m_pollIntervalMs{5000};
    std::atomic<bool> m_batteryBoostEnabled{true};
    std::atomic<int> m_savedCleanerCooldownMs{-1};
    std::atomic<int> m_lowThreshold{20};
    std::atomic<int> m_criticalThreshold{10};
    mutable std::mutex m_mutex;
    PowerState m_lastState;
    struct Sub { uint64_t id; PowerCallback cb; };
    std::vector<Sub> m_subs;
    uint64_t m_nextSubId{1};
    static constexpr const wchar_t* PLAN_HIGH_PERF = L"High performance";
    static constexpr const wchar_t* PLAN_BALANCED = L"Balanced";
    static constexpr const wchar_t* PLAN_POWER_SAVER = L"Power saver";
};

} // namespace RAMFlux::Power
