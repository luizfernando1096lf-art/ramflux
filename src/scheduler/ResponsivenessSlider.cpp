// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#include "ResponsivenessSlider.h"
#include <algorithm>
namespace RAMFlux::Scheduler {
ResponsivenessSlider::ResponsivenessSlider() = default;
void ResponsivenessSlider::setLevel(int level) {
    m_level = std::clamp(level, 0, 10);
}
int ResponsivenessSlider::level() const { return m_level.load(); }
float ResponsivenessSlider::normalized() const {
    return static_cast<float>(m_level) / 10.0f;
}
std::string_view ResponsivenessSlider::label() const {
    static constexpr std::string_view labels[] = {
        "Maximum Performance",  // 0
        "Performance",          // 1
        "Performance",          // 2
        "Performance",          // 3
        "Light",                // 4
        "Balanced",             // 5
        "Balanced",             // 6
        "Responsive",           // 7
        "Responsive",           // 8
        "Maximum Responsive",   // 9
        "Maximum Responsiveness" // 10
    };
    if(m_level < 0 || m_level >= 11) return "Unknown";
    return labels[m_level];
}
bool ResponsivenessSlider::backgroundCpuLimitingEnabled() const {
    return m_level >= 3; // Enable from "Light" onward
}
int ResponsivenessSlider::cpuHardCapPercent() const {
    if(m_level <= 2) return 0; // Disabled on Performance
    if(m_level <= 4) return 80; // Light cap
    if(m_level <= 6) return 50; // Balanced
    if(m_level <= 8) return 35; // Responsive
    return 20; // Max responsiveness
}
bool ResponsivenessSlider::processSuspensionEnabled() const {
    return m_level >= 4;
}
uint64_t ResponsivenessSlider::suspendThresholdMB() const {
    if(m_level <= 4) return 3000;  // Very high threshold (almost never suspend)
    if(m_level <= 6) return 1024;  // Default
    if(m_level <= 8) return 512;   // Aggressive
    return 256;                     // Ultra aggressive
}
uint64_t ResponsivenessSlider::suspendInactivitySeconds() const {
    if(m_level <= 4) return 300;  // 5 min
    if(m_level <= 6) return 120;  // 2 min (default)
    if(m_level <= 8) return 45;   // 45 sec
    return 20;                    // 20 sec
}
bool ResponsivenessSlider::networkQoSEnabled() const {
    return m_level >= 4;
}
int ResponsivenessSlider::netLowPriorityThreshold() const {
    if(m_level <= 4) return 200;  // Very high (rarely deprioritize)
    if(m_level <= 6) return 100;  // Default
    if(m_level <= 8) return 50;   // Aggressive
    return 20;                    // Very aggressive
}
bool ResponsivenessSlider::powerPlanAutomationEnabled() const {
    return m_level != 0; // Enabled at any level above 0
}
int ResponsivenessSlider::powerPlanMode() const {
    if(m_level <= 2) return 0;  // Always performance
    if(m_level <= 7) return 1;  // Balanced (auto)
    return 2;                   // Power save leaning
}
} // namespace RAMFlux::Scheduler