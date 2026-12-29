// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <windows.h>
namespace RAMFlux::Hibernate {
struct HibernateAdvice {
    bool recommendHibernate{false};
    bool recommendSleep{false};
    double idleMinutes{0.0};
    double pressureScore{0.0};
    std::string reason;
};
class HibernateAssist {
public:
    HibernateAssist();
    HibernateAdvice evaluate(double pressureScore);
    void setEnabled(bool enabled);
    bool isEnabled() const;
    void setIdleThresholdMinutes(int minutes);
    int idleThresholdMinutes() const;
    void setPressureThreshold(double score);
    double pressureThreshold() const;
    void setAutoHibernate(bool autoMode);
    bool isAutoHibernate() const;
    bool forceHibernate();
    bool forceSleep();
    int adviceCount() const;
    static constexpr double DEFAULT_PRESSURE_THRESHOLD = 75.0;
    static constexpr int DEFAULT_IDLE_THRESHOLD_MIN = 30;
private:
    bool setSuspendState(bool hibernate);
    double getIdleMinutes() const;
    std::atomic<bool> m_enabled{false};
    std::atomic<int> m_idleThresholdMin{DEFAULT_IDLE_THRESHOLD_MIN};
    std::atomic<double> m_pressureThreshold{DEFAULT_PRESSURE_THRESHOLD};
    std::atomic<bool> m_autoHibernate{false};
    mutable std::mutex m_adviceMutex;
    std::chrono::steady_clock::time_point m_lastAdvice;
    int m_adviceCount{0};
};
} // namespace RAMFlux::Hibernate
