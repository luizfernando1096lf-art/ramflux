// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QWidget>
#include <QLabel>
#include <QPushButton>
#include <QCheckBox>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QTimer>

namespace RAMFlux::UI {

class HibernateWidget : public QWidget {
    Q_OBJECT
public:
    explicit HibernateWidget(QWidget* parent = nullptr);
private slots:
    void refresh();
    void onForceHibernate();
    void onForceSleep();
    void onAutoToggle(bool checked);
    void onIdleThresholdChanged(int value);
    void onPressureThresholdChanged(double value);
private:
    void setupUI();
    QLabel* m_statusLabel;
    QLabel* m_idleLabel;
    QLabel* m_pressureLabel;
    QLabel* m_adviceLabel;
    QCheckBox* m_autoHibernateCheck;
    QSpinBox* m_idleSpin;
    QDoubleSpinBox* m_pressureSpin;
    QPushButton* m_hibernateBtn;
    QPushButton* m_sleepBtn;
    QTimer* m_timer;
};

} // namespace RAMFlux::UI
