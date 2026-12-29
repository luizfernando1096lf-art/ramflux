// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "PowerPlanWidget.h"
#include "core/FluxCore.h"
#include "scheduler/FluxScheduler.h"
#include "power/PowerManager.h"
#include "shared/StartupMarker.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>

namespace RAMFlux::UI {

PowerPlanWidget::PowerPlanWidget(QWidget* parent) : QWidget(parent) {
    setupUI();
    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, &PowerPlanWidget::refresh);
    m_timer->start(5000);
}

void PowerPlanWidget::setupUI() {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    auto* group = new QGroupBox("Power Plan");
    auto* groupLayout = new QVBoxLayout(group);

    m_statusLabel = new QLabel("Status: --");
    m_statusLabel->setStyleSheet("font-size: 13px; font-weight: bold; padding: 2px;");
    groupLayout->addWidget(m_statusLabel);

    m_planLabel = new QLabel("Active plan: --");
    m_planLabel->setStyleSheet("padding: 2px;");
    groupLayout->addWidget(m_planLabel);

    auto* comboLayout = new QHBoxLayout;
    m_planCombo = new QComboBox;
    m_planCombo->setMinimumWidth(200);
    connect(m_planCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
        this, &PowerPlanWidget::onPlanSelected);
    comboLayout->addWidget(new QLabel("Switch plan:"));
    comboLayout->addWidget(m_planCombo, 1);
    groupLayout->addLayout(comboLayout);

    m_noteLabel = new QLabel;
    m_noteLabel->setStyleSheet("font-size: 11px; padding: 2px;");
    m_noteLabel->setWordWrap(true);
    groupLayout->addWidget(m_noteLabel);

    layout->addWidget(group);
}

void PowerPlanWidget::refresh() {
    RAMFlux::markStartup("PowerPlanWidget::refresh begin");
    auto* pm = dynamic_cast<Power::PowerManager*>(
        Core::FluxCore::instance().moduleManager().getModule("PowerManager"));
    auto* sched = dynamic_cast<Scheduler::FluxScheduler*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxScheduler"));
    if(!pm) return;

    auto state = pm->currentState();
    if(state.onAC)
        m_statusLabel->setText("Status: AC power");
    else
        m_statusLabel->setText(QString("Status: Battery (%1%)%2")
            .arg(state.batteryPercent)
            .arg(state.charging ? " (charging)" : ""));

    QString planName = QString::fromStdString(state.activePlanName);
    m_planLabel->setText(QString("Active plan: %1").arg(planName));

    bool automationActive = sched && sched->responsivenessSlider().powerPlanAutomationEnabled();
    if(automationActive) {
        m_noteLabel->setText("Plan switching is controlled by Responsiveness Slider. Manual selection disabled.");
        m_planCombo->setEnabled(false);
    } else {
        m_noteLabel->setText("Select a power plan manually.");
        m_planCombo->setEnabled(true);
    }

    auto plans = pm->availablePlans();
    if(plans.empty()) return;

    m_planCombo->blockSignals(true);
    m_planCombo->clear();
    for(const auto& plan : plans) {
        QString name = QString::fromStdWString(plan.friendlyName);
        m_planCombo->addItem(name);
    }
    int selIdx = m_planCombo->findText(planName);
    m_planCombo->setCurrentIndex(selIdx >= 0 ? selIdx : 0);
    m_planCombo->blockSignals(false);
    RAMFlux::markStartup("PowerPlanWidget::refresh end");
}

void PowerPlanWidget::onPlanSelected(int index) {
    if(index < 0) return;
    auto* pm = dynamic_cast<Power::PowerManager*>(
        Core::FluxCore::instance().moduleManager().getModule("PowerManager"));
    if(!pm) return;
    auto plans = pm->availablePlans();
    if(index >= static_cast<int>(plans.size())) return;
    if(pm->setPowerPlanByGuid(plans[index].schemeGuid))
        m_planLabel->setText(QString("Active plan: %1").arg(m_planCombo->currentText()));
}

} // namespace RAMFlux::UI
