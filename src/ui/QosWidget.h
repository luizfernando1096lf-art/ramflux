// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QWidget>
#include <QLabel>
#include <QTableWidget>
#include <QCheckBox>
#include <QTimer>

namespace RAMFlux::UI {

class QosWidget : public QWidget {
    Q_OBJECT
public:
    explicit QosWidget(QWidget* parent = nullptr);
private slots:
    void refresh();
    void toggleEnabled(bool checked);
private:
    void setupUI();
    void addRuleDialog();
    void removeSelectedRule();
    void clearAllRules();
    QLabel* m_infoLabel;
    QLabel* m_statsLabel;
    QCheckBox* m_enableCheck;
    QTableWidget* m_ruleTable;
    QTableWidget* m_violationTable;
    QTimer* m_timer;
};

} // namespace RAMFlux::UI
