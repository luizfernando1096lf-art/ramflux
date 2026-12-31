// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QWidget>
#include <QLabel>
#include <QTableWidget>
#include <QTimer>

namespace RAMFlux::UI {

class StandbyWidget : public QWidget {
    Q_OBJECT
public:
    explicit StandbyWidget(QWidget* parent = nullptr);
private slots:
    void refresh();
private:
    void setupUI();
    QLabel* m_infoLabel;
    QLabel* m_statsLabel;
    QLabel* m_priorityLabel;
    QTableWidget* m_table;
    QTimer* m_timer;
};

} // namespace RAMFlux::UI
