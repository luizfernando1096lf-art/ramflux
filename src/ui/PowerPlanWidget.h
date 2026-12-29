// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QWidget>
#include <QLabel>
#include <QComboBox>
#include <QTimer>

namespace RAMFlux::UI {

class PowerPlanWidget : public QWidget {
    Q_OBJECT
public:
    explicit PowerPlanWidget(QWidget* parent = nullptr);
private slots:
    void refresh();
    void onPlanSelected(int index);
private:
    void setupUI();
    QLabel* m_statusLabel;
    QLabel* m_planLabel;
    QComboBox* m_planCombo;
    QLabel* m_noteLabel;
    QTimer* m_timer;
};

} // namespace RAMFlux::UI
