// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QWidget>
#include <QLabel>
#include <QListWidget>
#include <QVBoxLayout>
#include <QProgressBar>
#include <QTimer>
#include <QLineSeries>
#include <QChart>
#include <QChartView>
#include <QValueAxis>
#include <memory>
#include <atomic>
#include <vector>
#include "diagnostics/DiagnosticsEngine.h"
namespace RAMFlux::UI {
class HealthDashboardWidget : public QWidget {
    Q_OBJECT
public:
    explicit HealthDashboardWidget(QWidget* parent = nullptr);
    ~HealthDashboardWidget() override;
    void setEngine(std::shared_ptr<Diagnostics::DiagnosticsEngine> engine);
private slots:
    void onHealthUpdate(const Diagnostics::SystemHealthReport& report);
private:
    void setupUI();
    void updateDisplay(const Diagnostics::SystemHealthReport& report);
    QLabel* m_overallScoreLabel;
    QLabel* m_overallStatusLabel;
    QProgressBar* m_overallBar;
    struct CategoryRow {
        QLabel* label;
        QProgressBar* bar;
        QLabel* statusLabel;
    };
    CategoryRow m_memoryRow;
    CategoryRow m_diskRow;
    CategoryRow m_ioRow;
    CategoryRow m_leakRow;
    CategoryRow m_systemRow;
    QListWidget* m_recommendationsList;
    QChart* m_historyChart;
    QChartView* m_historyView;
    QLineSeries* m_scoreSeries;
    QValueAxis* m_historyAxisY;
    std::shared_ptr<Diagnostics::DiagnosticsEngine> m_engine;
    std::shared_ptr<std::atomic<bool>> m_alive{std::make_shared<std::atomic<bool>>(true)};
    uint64_t m_subId{0};
};
} // namespace RAMFlux::UI
