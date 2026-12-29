// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "ResponsivenessWidget.h"
#include "core/FluxCore.h"
#include "scheduler/FluxScheduler.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <algorithm>

namespace RAMFlux::UI {

static const char* LEVEL_DESCRIPTIONS[] = {
    "Maximum performance — no background restrictions",
    "Minimal background policing",
    "Light background CPU limiting",
    "Moderate CPU + suspend for heavy processes",
    "Balanced CPU, suspend, and network QoS",
    "Moderate responsiveness — balanced (default)",
    "Increased responsiveness — stricter suspend",
    "Strong responsiveness — aggressive suspend",
    "High responsiveness — low tolerance for background I/O",
    "Very high responsiveness — minimal background allowed",
    "Maximum responsiveness — all optimizations deployed"
};

static Scheduler::FluxScheduler* getScheduler() {
    return dynamic_cast<Scheduler::FluxScheduler*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxScheduler"));
}

ResponsivenessWidget::ResponsivenessWidget(QWidget* parent) : QWidget(parent) {
    setupUI();
    refresh();
}

void ResponsivenessWidget::setupUI() {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    auto* group = new QGroupBox("Responsiveness Slider");
    auto* groupLayout = new QVBoxLayout(group);

    auto* sliderLayout = new QHBoxLayout;
    auto* minLabel = new QLabel("Max\nPerformance");
    minLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    minLabel->setStyleSheet("font-size: 10px;");
    sliderLayout->addWidget(minLabel);

    m_slider = new QSlider(Qt::Horizontal);
    m_slider->setRange(0, 10);
    m_slider->setValue(5);
    m_slider->setTickPosition(QSlider::TicksBelow);
    m_slider->setTickInterval(1);
    connect(m_slider, &QSlider::valueChanged, this, &ResponsivenessWidget::onSliderChanged);
    sliderLayout->addWidget(m_slider, 1);

    auto* maxLabel = new QLabel("Max\nResponsiveness");
    maxLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    maxLabel->setStyleSheet("font-size: 10px;");
    sliderLayout->addWidget(maxLabel);
    groupLayout->addLayout(sliderLayout);

    m_levelLabel = new QLabel("Level 5 (Balanced)");
    m_levelLabel->setStyleSheet("font-size: 14px; font-weight: bold;");
    groupLayout->addWidget(m_levelLabel);

    m_descLabel = new QLabel(LEVEL_DESCRIPTIONS[5]);
    m_descLabel->setWordWrap(true);
    groupLayout->addWidget(m_descLabel);

    auto* infoLayout = new QHBoxLayout;
    m_cpuLabel = new QLabel;
    m_suspendLabel = new QLabel;
    m_netLabel = new QLabel;
    m_powerLabel = new QLabel;
    for(auto* l : {m_cpuLabel, m_suspendLabel, m_netLabel, m_powerLabel}) {
        l->setStyleSheet("font-size: 11px; padding: 2px 6px;");
        infoLayout->addWidget(l);
    }
    groupLayout->addLayout(infoLayout);
    layout->addWidget(group);
}

void ResponsivenessWidget::refresh() {
    auto* sched = getScheduler();
    if(!sched) return;
    m_slider->blockSignals(true);
    int level = sched->responsivenessLevel();
    m_slider->setValue(level);
    m_slider->blockSignals(false);
    onSliderChanged(level);
}

void ResponsivenessWidget::onSliderChanged(int value) {
    auto* sched = getScheduler();
    if(!sched) return;
    value = std::clamp(value, 0, 10);
    sched->setResponsivenessLevel(value);
    auto& slider = sched->responsivenessSlider();
    m_levelLabel->setText(QString("Level %1 — %2").arg(value)
        .arg(QString::fromUtf8(slider.label().data(), static_cast<int>(slider.label().size()))));
    m_descLabel->setText(LEVEL_DESCRIPTIONS[value]);
    m_cpuLabel->setText(slider.backgroundCpuLimitingEnabled()
        ? QString("CPU: %1% cap").arg(slider.cpuHardCapPercent()) : "CPU: unrestricted");
    m_suspendLabel->setText(slider.processSuspensionEnabled()
        ? QString("Suspend: >%1 MB").arg(slider.suspendThresholdMB()) : "Suspend: off");
    m_netLabel->setText(slider.networkQoSEnabled() ? "Net QoS: on" : "Net QoS: off");
    m_powerLabel->setText(slider.powerPlanAutomationEnabled() ? "Power: auto" : "Power: default");
}

} // namespace RAMFlux::UI
