// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QWidget>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <memory>

namespace RAMFlux::UI {

class DedupWidget : public QWidget {
    Q_OBJECT
public:
    explicit DedupWidget(QWidget* parent = nullptr);
private slots:
    void refreshData();
    void onScanNow();
private:
    void setupUI();
    QLabel* m_infoLabel;
    QLabel* m_noticeLabel;
    QLabel* m_lastScanLabel;
    QLabel* m_savingsLabel;
    QTableWidget* m_table;
    QPushButton* m_scanBtn;
    QTimer* m_timer;
};

} // namespace RAMFlux::UI
