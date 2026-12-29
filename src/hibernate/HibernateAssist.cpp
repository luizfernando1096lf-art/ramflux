// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "HibernateAssist.h"
#include "core/Logger.h"
#include "ntapi/FluxNTAPI.h"
#include <powrprof.h>
namespace RAMFlux::Hibernate {
using Core::Logger;
HibernateAssist::HibernateAssist() {
    m_lastAdvice = std::chrono::steady_clock::now();
}
bool HibernateAssist::setSuspendState(bool hibernate) {
    NtApi::ScopedPrivilege _priv(SE_SHUTDOWN_NAME);
    return SetSuspendState(hibernate ? TRUE : FALSE, FALSE, FALSE) == TRUE;
}
double HibernateAssist::getIdleMinutes() const {
    LASTINPUTINFO lii;
    lii.cbSize = sizeof(LASTINPUTINFO);
    if(!GetLastInputInfo(&lii)) return 0.0;
    ULONGLONG now = GetTickCount64();
    ULONGLONG lastInput = (now & ~0xFFFFFFFFULL) | lii.dwTime;
    if(lastInput > now) lastInput -= 0x100000000ULL;
    ULONGLONG idleMs = now - lastInput;
    return static_cast<double>(idleMs) / 60000.0;
}
HibernateAdvice HibernateAssist::evaluate(double pressureScore) {
    HibernateAdvice adv;
    if(!m_enabled.load()) return adv;
    double idleMin = getIdleMinutes();
    adv.idleMinutes = idleMin;
    adv.pressureScore = pressureScore;
    auto now = std::chrono::steady_clock::now();
    bool hibernateCondition = (idleMin >= static_cast<double>(m_idleThresholdMin.load()) &&
                               pressureScore >= m_pressureThreshold.load());
    bool sleepCondition = (idleMin >= static_cast<double>(m_idleThresholdMin.load()) / 2.0 &&
                           pressureScore >= m_pressureThreshold.load() * 0.8);
    bool shouldHibernate = false;
    if(hibernateCondition) {
        std::lock_guard<std::mutex> lock(m_adviceMutex);
        int cooldown = static_cast<int>(std::chrono::duration_cast<std::chrono::minutes>(
            now - m_lastAdvice).count());
        bool due = cooldown >= 15;
        if(due) {
            m_lastAdvice = now;
            m_adviceCount++;
            adv.recommendHibernate = true;
            adv.reason = "Idle " + std::to_string(static_cast<int>(idleMin))
                + "min, pressure " + std::to_string(static_cast<int>(pressureScore));
            Logger::instance().info(std::string("[HibernateAssist] Recommend: ")
                + adv.reason);
            shouldHibernate = m_autoHibernate.load();
        }
    }
    if(shouldHibernate) {
        Logger::instance().info("[HibernateAssist] Auto-hibernating...");
        this->setSuspendState(true);
    }
    if(!hibernateCondition && sleepCondition) {
        adv.recommendSleep = true;
        adv.reason = "High pressure + moderate idle";
    }
    return adv;
}
void HibernateAssist::setEnabled(bool enabled) {
    m_enabled = enabled;
    Logger::instance().info(std::string("[HibernateAssist] ") + (enabled ? "enabled" : "disabled"));
}
bool HibernateAssist::isEnabled() const { return m_enabled.load(); }
void HibernateAssist::setIdleThresholdMinutes(int minutes) {
    m_idleThresholdMin.store(std::max(5, minutes));
}
int HibernateAssist::idleThresholdMinutes() const { return m_idleThresholdMin.load(); }
void HibernateAssist::setPressureThreshold(double score) {
    m_pressureThreshold.store(std::clamp(score, 0.0, 100.0));
}
double HibernateAssist::pressureThreshold() const { return m_pressureThreshold.load(); }
void HibernateAssist::setAutoHibernate(bool autoMode) { m_autoHibernate = autoMode; }
bool HibernateAssist::isAutoHibernate() const { return m_autoHibernate.load(); }
bool HibernateAssist::forceHibernate() {
    NtApi::ScopedPrivilege _priv(SE_SHUTDOWN_NAME);
    return SetSuspendState(TRUE, FALSE, FALSE) == TRUE;
}
bool HibernateAssist::forceSleep() {
    NtApi::ScopedPrivilege _priv(SE_SHUTDOWN_NAME);
    return SetSuspendState(FALSE, FALSE, FALSE) == TRUE;
}
int HibernateAssist::adviceCount() const {
    std::lock_guard<std::mutex> lock(m_adviceMutex);
    return m_adviceCount;
}
} // namespace RAMFlux::Hibernate
