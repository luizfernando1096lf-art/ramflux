// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QWidget>
#include <QTableWidget>
#include <QPushButton>
#include <QLabel>
namespace RAMFlux::UI {
class ProcessListWidget : public QWidget {
    Q_OBJECT
public:
    explicit ProcessListWidget(QWidget* parent = nullptr);
    void refreshProcessList();
signals:    void trimRequested(int pid);
public slots:
void onTrimClicked();
void onProcessDoubleClicked(int row, int column);
void onContextMenu(const QPoint& pos);
    private:
    void setupUI();    QTableWidget* m_table;    QPushButton* m_trimBtn;    QPushButton* m_refreshBtn;    QLabel* m_infoLabel;
};
} // namespace RAMFlux::UI


