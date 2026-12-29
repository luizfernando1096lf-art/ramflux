// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "HibernateWidget.h"
#include "core/FluxCore.h"
#include "scheduler/FluxScheduler.h"
#include "telemetry/FluxTelemetry.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QFormLayout>

namespace RAMFlux::UI {

static Scheduler::FluxScheduler* getScheduler() {
    return dynamic_cast<Scheduler::FluxScheduler*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxScheduler"));
}

HibernateWidget::HibernateWidget(QWidget* parent) : QWidget(parent) {
    setupUI();
    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, &HibernateWidget::refresh);
    m_timer->start(3000);
}

void HibernateWidget::setupUI() {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    auto* group = new QGroupBox("Hibernate Assist");
    auto* groupLayout = new QVBoxLayout(group);

    m_statusLabel = new QLabel("Hibernate Assist is monitoring system activity...");
    m_statusLabel->setStyleSheet("font-size: 13px; font-weight: bold; padding: 4px;");
    groupLayout->addWidget(m_statusLabel);

    auto* infoLayout = new QHBoxLayout;
    m_idleLabel = new QLabel("Idle: -- min");
    m_idleLabel->setStyleSheet("padding: 2px 8px;");
    infoLayout->addWidget(m_idleLabel);
    m_pressureLabel = new QLabel("Pressure: --");
    m_pressureLabel->setStyleSheet("padding: 2px 8px;");
    infoLayout->addWidget(m_pressureLabel);
    m_adviceLabel = new QLabel("Advice: --");
    m_adviceLabel->setStyleSheet("font-weight: bold; padding: 2px 8px;");
    infoLayout->addWidget(m_adviceLabel);
    infoLayout->addStretch();
    groupLayout->addLayout(infoLayout);

    auto* btnLayout = new QHBoxLayout;
    m_hibernateBtn = new QPushButton("Hibernate Now");
    m_hibernateBtn->setMinimumHeight(32);
    connect(m_hibernateBtn, &QPushButton::clicked, this, &HibernateWidget::onForceHibernate);
    btnLayout->addWidget(m_hibernateBtn);
    m_sleepBtn = new QPushButton("Sleep Now");
    m_sleepBtn->setMinimumHeight(32);
    connect(m_sleepBtn, &QPushButton::clicked, this, &HibernateWidget::onForceSleep);
    btnLayout->addWidget(m_sleepBtn);
    groupLayout->addLayout(btnLayout);

    auto* form = new QFormLayout;
    m_autoHibernateCheck = new QCheckBox("Auto-hibernate when idle + high pressure");
    connect(m_autoHibernateCheck, &QCheckBox::toggled, this, &HibernateWidget::onAutoToggle);
    form->addRow(m_autoHibernateCheck);

    m_idleSpin = new QSpinBox;
    m_idleSpin->setRange(5, 240);
    m_idleSpin->setSuffix(" min");
    connect(m_idleSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, &HibernateWidget::onIdleThresholdChanged);
    form->addRow("Idle threshold:", m_idleSpin);

    m_pressureSpin = new QDoubleSpinBox;
    m_pressureSpin->setRange(10.0, 100.0);
    m_pressureSpin->setSuffix(" pts");
    m_pressureSpin->setSingleStep(5.0);
    m_pressureSpin->setDecimals(0);
    connect(m_pressureSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &HibernateWidget::onPressureThresholdChanged);
    form->addRow("Pressure threshold:", m_pressureSpin);

    groupLayout->addLayout(form);
    layout->addWidget(group);
}

void HibernateWidget::refresh() {
    auto* sched = getScheduler();
    if(!sched) return;
    auto& ha = sched->hibernateAssist();

    m_autoHibernateCheck->blockSignals(true);
    m_autoHibernateCheck->setChecked(ha.isAutoHibernate());
    m_autoHibernateCheck->blockSignals(false);
    m_idleSpin->blockSignals(true);
    m_idleSpin->setValue(ha.idleThresholdMinutes());
    m_idleSpin->blockSignals(false);
    m_pressureSpin->blockSignals(true);
    m_pressureSpin->setValue(ha.pressureThreshold());
    m_pressureSpin->blockSignals(false);

    double pressure = 0.0;
    auto* telemetry = dynamic_cast<Telemetry::FluxTelemetry*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxTelemetry"));
    if(telemetry) pressure = telemetry->lastSnapshot().pressureScore;
    auto advice = ha.evaluate(pressure);
    m_idleLabel->setText(QString("Idle: %1 min").arg(advice.idleMinutes, 0, 'f', 1));
    m_pressureLabel->setText(QString("Pressure: %1").arg(advice.pressureScore, 0, 'f', 0));
    if(advice.recommendHibernate) {
        m_adviceLabel->setText(QString("Advice: HIBERNATE (%1)").arg(QString::fromStdString(advice.reason)));
        m_adviceLabel->setStyleSheet("font-weight: bold; color: #f38ba8; padding: 2px 8px;");
    } else if(advice.recommendSleep) {
        m_adviceLabel->setText(QString("Advice: SLEEP (%1)").arg(QString::fromStdString(advice.reason)));
        m_adviceLabel->setStyleSheet("font-weight: bold; color: #f9e2af; padding: 2px 8px;");
    } else {
        m_adviceLabel->setText("Advice: none needed");
        m_adviceLabel->setStyleSheet("font-weight: bold; color: #a6e3a1; padding: 2px 8px;");
    }
}

void HibernateWidget::onForceHibernate() {
    auto* sched = getScheduler();
    if(sched && sched->hibernateAssist().forceHibernate())
        m_statusLabel->setText("System hibernating...");
}

void HibernateWidget::onForceSleep() {
    auto* sched = getScheduler();
    if(sched && sched->hibernateAssist().forceSleep())
        m_statusLabel->setText("System sleeping...");
}

void HibernateWidget::onAutoToggle(bool checked) {
    auto* sched = getScheduler();
    if(sched) sched->hibernateAssist().setAutoHibernate(checked);
}

void HibernateWidget::onIdleThresholdChanged(int value) {
    auto* sched = getScheduler();
    if(sched) sched->hibernateAssist().setIdleThresholdMinutes(value);
}

void HibernateWidget::onPressureThresholdChanged(double value) {
    auto* sched = getScheduler();
    if(sched) sched->hibernateAssist().setPressureThreshold(value);
}

} // namespace RAMFlux::UI
