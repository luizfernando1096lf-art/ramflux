// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QWidget>
#include <QLabel>
#include <QTableWidget>
#include <QTimer>

namespace RAMFlux::UI {

class ClassifierWidget : public QWidget {
    Q_OBJECT
public:
    explicit ClassifierWidget(QWidget* parent = nullptr);
private slots:
    void refresh();
private:
    void setupUI();
    QLabel* m_infoLabel;
    QTableWidget* m_table;
    QTimer* m_timer;
};

} // namespace RAMFlux::UI
