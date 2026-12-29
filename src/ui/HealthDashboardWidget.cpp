// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "HealthDashboardWidget.h"
#include <QApplication>
#include <QHBoxLayout>
#include <QFrame>
#include <QFont>
#include <QScrollArea>
namespace RAMFlux::UI {
HealthDashboardWidget::HealthDashboardWidget(QWidget* parent)
    : QWidget(parent) {
    setupUI();
}
HealthDashboardWidget::~HealthDashboardWidget() {
    m_alive->store(false);
    if(m_engine && m_subId) m_engine->unsubscribe(m_subId);
}
void HealthDashboardWidget::setEngine(std::shared_ptr<Diagnostics::DiagnosticsEngine> engine) {
    if(m_engine && m_subId) {
        m_engine->unsubscribe(m_subId);
        m_subId = 0;
    }
    m_engine = engine;
    if(m_engine) {
        auto alive = m_alive;
        m_subId = m_engine->onHealthUpdate(
            [this, alive](const Diagnostics::SystemHealthReport& r) {
                if(!alive->load()) return;
                // Use qApp as queued-connection context and re-check the alive flag on
                // the UI thread so the callback can never touch a destroyed widget.
                QMetaObject::invokeMethod(qApp, [this, alive, r]() {
                    if(!alive->load()) return;
                    onHealthUpdate(r);
                }, Qt::QueuedConnection);
            });
        auto report = m_engine->lastReport();
        if(report.timestamp.time_since_epoch().count() > 0)
            updateDisplay(report);
    }
}
void HealthDashboardWidget::setupUI() {
    auto* outerLayout = new QVBoxLayout(this);
    outerLayout->setContentsMargins(12, 12, 12, 12);
    outerLayout->setSpacing(8);
    auto* overallFrame = new QFrame;
    overallFrame->setFrameShape(QFrame::StyledPanel);
    auto* overallLayout = new QVBoxLayout(overallFrame);
    auto* overallTitle = new QLabel("System Health Score");
    QFont titleFont = overallTitle->font();
    titleFont.setPointSize(14);
    titleFont.setBold(true);
    overallTitle->setFont(titleFont);
    overallTitle->setAlignment(Qt::AlignCenter);
    overallLayout->addWidget(overallTitle);
    m_overallScoreLabel = new QLabel("--");
    QFont scoreFont = m_overallScoreLabel->font();
    scoreFont.setPointSize(36);
    scoreFont.setBold(true);
    m_overallScoreLabel->setFont(scoreFont);
    m_overallScoreLabel->setAlignment(Qt::AlignCenter);
    overallLayout->addWidget(m_overallScoreLabel);
    m_overallStatusLabel = new QLabel("Initializing...");
    QFont statusFont = m_overallStatusLabel->font();
    statusFont.setPointSize(12);
    m_overallStatusLabel->setFont(statusFont);
    m_overallStatusLabel->setAlignment(Qt::AlignCenter);
    overallLayout->addWidget(m_overallStatusLabel);
    m_overallBar = new QProgressBar;
    m_overallBar->setRange(0, 100);
    m_overallBar->setTextVisible(false);
    m_overallBar->setFixedHeight(16);
    overallLayout->addWidget(m_overallBar);
    outerLayout->addWidget(overallFrame);
    auto* categoriesLabel = new QLabel("Category Breakdown");
    QFont catFont = categoriesLabel->font();
    catFont.setPointSize(11);
    catFont.setBold(true);
    categoriesLabel->setFont(catFont);
    outerLayout->addWidget(categoriesLabel);
    auto addRow = [&](CategoryRow& row, const char* name) {
        auto* frame = new QFrame;
        frame->setFrameShape(QFrame::StyledPanel);
        auto* hbox = new QHBoxLayout(frame);
        hbox->setContentsMargins(8, 4, 8, 4);
        row.label = new QLabel(name);
        row.label->setMinimumWidth(80);
        hbox->addWidget(row.label);
        row.bar = new QProgressBar;
        row.bar->setRange(0, 100);
        row.bar->setTextVisible(true);
        row.bar->setFixedHeight(20);
        hbox->addWidget(row.bar, 1);
        row.statusLabel = new QLabel;
        row.statusLabel->setMinimumWidth(60);
        row.statusLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        hbox->addWidget(row.statusLabel);
        outerLayout->addWidget(frame);
    };
    addRow(m_memoryRow, "Memory");
    addRow(m_diskRow, "Disk");
    addRow(m_ioRow, "I/O");
    addRow(m_leakRow, "Leaks");
    addRow(m_systemRow, "System");
    auto* trendLabel = new QLabel("Health Score Trend");
    QFont trendFont = trendLabel->font();
    trendFont.setPointSize(11);
    trendFont.setBold(true);
    trendLabel->setFont(trendFont);
    outerLayout->addWidget(trendLabel);
    m_historyChart = new QChart();
    m_historyChart->setTitle("Overall score over time");
    m_historyChart->setMargins(QMargins(8, 4, 8, 4));
    m_historyChart->setBackgroundBrush(QColor("#1e1e2e"));
    m_historyChart->setPlotAreaBackgroundBrush(QColor("#181825"));
    m_historyChart->setPlotAreaBackgroundVisible(true);
    m_historyChart->legend()->setVisible(false);
    m_historyChart->setTitleBrush(QColor("#cdd6f4"));
    m_scoreSeries = new QLineSeries();
    QPen scorePen(QColor("#a6e3a1"));
    scorePen.setWidth(2);
    m_scoreSeries->setPen(scorePen);
    m_historyChart->addSeries(m_scoreSeries);
    m_historyAxisY = new QValueAxis();
    m_historyAxisY->setRange(0, 100);
    m_historyAxisY->setLabelsColor(QColor("#a6adc8"));
    m_historyAxisY->setLinePenColor(QColor("#45475a"));
    m_historyAxisY->setGridLineColor(QColor("#313244"));
    m_historyChart->addAxis(m_historyAxisY, Qt::AlignLeft);
    m_scoreSeries->attachAxis(m_historyAxisY);
    m_historyView = new QChartView(m_historyChart);
    m_historyView->setRenderHint(QPainter::Antialiasing);
    m_historyView->setStyleSheet("background: transparent");
    m_historyView->setMinimumHeight(120);
    outerLayout->addWidget(m_historyView);
    auto* recsLabel = new QLabel("Recommendations");
    QFont recsFont = recsLabel->font();
    recsFont.setPointSize(11);
    recsFont.setBold(true);
    recsLabel->setFont(recsFont);
    outerLayout->addWidget(recsLabel);
    m_recommendationsList = new QListWidget;
    m_recommendationsList->setMaximumHeight(120);
    outerLayout->addWidget(m_recommendationsList, 1);
    outerLayout->addStretch();
}
void HealthDashboardWidget::onHealthUpdate(const Diagnostics::SystemHealthReport& report) {
    updateDisplay(report);
}
static QString statusColor(const std::string& status) {
    if(status == "Good") return "#27ae60";
    if(status == "Fair") return "#f39c12";
    if(status == "Poor") return "#e67e22";
    return "#e74c3c";
}
void HealthDashboardWidget::updateDisplay(const Diagnostics::SystemHealthReport& report) {
    m_overallScoreLabel->setText(QString::number(static_cast<int>(report.overallScore)) + "%");
    m_overallScoreLabel->setStyleSheet("color: " + statusColor(report.overallStatus) + ";");
    m_overallStatusLabel->setText(QString::fromStdString(report.overallStatus));
    m_overallStatusLabel->setStyleSheet("color: " + statusColor(report.overallStatus) + ";");
    m_overallBar->setValue(static_cast<int>(report.overallScore));
    m_overallBar->setStyleSheet(
        "QProgressBar::chunk { background-color: " + statusColor(report.overallStatus) + "; }");
    auto updateRow = [](CategoryRow& row, const Diagnostics::CategoryHealth& cat) {
        row.bar->setValue(static_cast<int>(cat.score));
        row.statusLabel->setText(QString::fromStdString(cat.status));
        row.statusLabel->setStyleSheet("color: " + statusColor(cat.status) + ";");
        QString barStyle = "QProgressBar::chunk { background-color: " + statusColor(cat.status) + "; }";
        row.bar->setStyleSheet(barStyle);
    };
    updateRow(m_memoryRow, report.memory);
    updateRow(m_diskRow, report.disk);
    updateRow(m_ioRow, report.io);
    updateRow(m_leakRow, report.leaks);
    updateRow(m_systemRow, report.system);
    if(m_engine) {
        auto history = m_engine->healthHistory();
        m_scoreSeries->clear();
        if(history.size() == 1) {
            m_scoreSeries->append(0, history[0]);
            m_scoreSeries->append(1, history[0]);
        } else {
            for(size_t i = 0; i < history.size(); ++i)
                m_scoreSeries->append(static_cast<qreal>(i), history[i]);
        }
    }
    m_recommendationsList->clear();
    for(auto& rec : report.recommendations) {
        m_recommendationsList->addItem(QString::fromStdString(rec));
    }
}
} // namespace RAMFlux::UI
