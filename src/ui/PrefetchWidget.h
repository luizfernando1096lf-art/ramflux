// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QWidget>
#include <QLabel>
#include <QTimer>

namespace RAMFlux::UI {

class PrefetchWidget : public QWidget {
    Q_OBJECT
public:
    explicit PrefetchWidget(QWidget* parent = nullptr);
private slots:
    void refresh();
private:
    void setupUI();
    QLabel* m_statusLabel;
    QLabel* m_targetsLabel;
    QLabel* m_pagesLabel;
    QLabel* m_bytesLabel;
    QLabel* m_totalLabel;
    QTimer* m_timer;
};

} // namespace RAMFlux::UI
