// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QWidget>
#include <QSlider>
#include <QLabel>

namespace RAMFlux::UI {

class ResponsivenessWidget : public QWidget {
    Q_OBJECT
public:
    explicit ResponsivenessWidget(QWidget* parent = nullptr);
    void refresh();
private slots:
    void onSliderChanged(int value);
private:
    void setupUI();
    QSlider* m_slider;
    QLabel* m_levelLabel;
    QLabel* m_descLabel;
    QLabel* m_cpuLabel;
    QLabel* m_suspendLabel;
    QLabel* m_netLabel;
    QLabel* m_powerLabel;
};

} // namespace RAMFlux::UI
