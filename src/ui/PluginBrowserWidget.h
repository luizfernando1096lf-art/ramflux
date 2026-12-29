// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QWidget>
#include <QLabel>
#include <QTableWidget>
#include <QPushButton>
#include <QTimer>
#include "plugins/PluginManager.h"
namespace RAMFlux::UI {
class PluginBrowserWidget : public QWidget {
    Q_OBJECT
public:
    explicit PluginBrowserWidget(QWidget* parent = nullptr);
private slots:
    void refreshList();
    void onPluginToggled(int row, int col);
private:
    void setupUI();
    QTableWidget* m_table;
    QLabel* m_countLabel;
    QPushButton* m_refreshBtn;
    QPushButton* m_executeBtn;
    QPushButton* m_reloadBtn;
};
} // namespace RAMFlux::UI
