// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "ForecastWidget.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QGridLayout>
#include <QHeaderView>
#include <QDateTime>
#include <QPen>
#include <QtCharts/QScatterSeries>
namespace RAMFlux::UI {
ForecastWidget::ForecastWidget(QWidget* parent) : QWidget(parent) {
    setupUI();
}
void ForecastWidget::setupUI() {
    auto* mainLayout = new QVBoxLayout(this);
    auto* topInfo = new QHBoxLayout;
    auto* accuracyGroup = new QGroupBox("Prediction Accuracy");
    auto* accLayout = new QVBoxLayout(accuracyGroup);
    m_accuracyLabel = new QLabel("Accuracy: --");
    m_predictionsLabel = new QLabel("Total: -- | Correct: -- | FP: -- | FN: --");
    accLayout->addWidget(m_accuracyLabel);
    accLayout->addWidget(m_predictionsLabel);
    topInfo->addWidget(accuracyGroup);
    auto* mlGroup = new QGroupBox("ML Engine");
    auto* mlLayout = new QVBoxLayout(mlGroup);
    m_mlScoreLabel = new QLabel("Score: --");
    m_confidenceLabel = new QLabel("Confidence: --");
    m_trendLabel = new QLabel("Trend: --");
    mlLayout->addWidget(m_mlScoreLabel);
    mlLayout->addWidget(m_confidenceLabel);
    mlLayout->addWidget(m_trendLabel);
    topInfo->addWidget(mlGroup);
    mainLayout->addLayout(topInfo);
    m_chart = new QChart;
    m_chart->setTitle("Pressure Forecast");
    m_chart->setAnimationOptions(QChart::SeriesAnimations);
    m_chart->legend()->setVisible(true);
    m_chart->legend()->setAlignment(Qt::AlignBottom);
    m_actualSeries = new QLineSeries;
    m_actualSeries->setName("Actual Pressure");
    m_actualSeries->setPen(QPen(Qt::blue, 2));
    m_predictedSeries = new QLineSeries;
    m_predictedSeries->setName("Predicted (past)");
    m_predictedSeries->setPen(QPen(Qt::green, 1, Qt::DashLine));
    m_forecast30Series = new QLineSeries;
    m_forecast30Series->setName("Forecast 30s");
    m_forecast30Series->setPen(QPen(Qt::red, 2, Qt::DotLine));
    m_forecast60Series = new QLineSeries;
    m_forecast60Series->setName("Forecast 60s");
    m_forecast60Series->setPen(QPen(Qt::darkRed, 1, Qt::DotLine));
    m_forecast120Series = new QLineSeries;
    m_forecast120Series->setName("Forecast 120s");
    m_forecast120Series->setPen(QPen(Qt::magenta, 1, Qt::DotLine));
    m_chart->addSeries(m_actualSeries);
    m_chart->addSeries(m_predictedSeries);
    m_chart->addSeries(m_forecast30Series);
    m_chart->addSeries(m_forecast60Series);
    m_chart->addSeries(m_forecast120Series);
    m_axisX = new QDateTimeAxis;
    m_axisX->setFormat("HH:mm:ss");
    m_axisX->setTitleText("Time");
    m_chart->addAxis(m_axisX, Qt::AlignBottom);
    m_axisY = new QValueAxis;
    m_axisY->setTitleText("Pressure Score");
    m_axisY->setRange(0, 100);
    m_axisY->setLabelFormat("%d");
    m_chart->addAxis(m_axisY, Qt::AlignLeft);
    m_actualSeries->attachAxis(m_axisX);
    m_actualSeries->attachAxis(m_axisY);
    m_predictedSeries->attachAxis(m_axisX);
    m_predictedSeries->attachAxis(m_axisY);
    m_forecast30Series->attachAxis(m_axisX);
    m_forecast30Series->attachAxis(m_axisY);
    m_forecast60Series->attachAxis(m_axisX);
    m_forecast60Series->attachAxis(m_axisY);
    m_forecast120Series->attachAxis(m_axisX);
    m_forecast120Series->attachAxis(m_axisY);
    m_chartView = new QChartView(m_chart);
    m_chartView->setRenderHint(QPainter::Antialiasing);
    mainLayout->addWidget(m_chartView, 1);
    auto* metricsGroup = new QGroupBox("Forecast Metrics");
    auto* metricsLayout = new QVBoxLayout(metricsGroup);
    m_metricsTable = new QTableWidget(4, 3);
    m_metricsTable->setHorizontalHeaderLabels({"Metric", "Current", "Forecast"});
    m_metricsTable->setItem(0, 0, new QTableWidgetItem("Pressure"));
    m_metricsTable->setItem(1, 0, new QTableWidgetItem("Confidence"));
    m_metricsTable->setItem(2, 0, new QTableWidgetItem("ML Score"));
    m_metricsTable->setItem(3, 0, new QTableWidgetItem("Trend"));
    m_metricsTable->horizontalHeader()->setStretchLastSection(true);
    m_metricsTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    metricsLayout->addWidget(m_metricsTable);
    mainLayout->addWidget(metricsGroup);
}
void ForecastWidget::updateChart() {
    m_actualSeries->clear();
    m_predictedSeries->clear();
    for(size_t i = 0; i < m_timestamps.size() && i < m_actualValues.size(); ++i) {
        m_actualSeries->append(m_timestamps[i].toMSecsSinceEpoch(), m_actualValues[i]);
    }
    for(size_t i = 0; i < m_timestamps.size() && i < m_predictedValues.size(); ++i) {
        m_predictedSeries->append(m_timestamps[i].toMSecsSinceEpoch(), m_predictedValues[i]);
    }
}
void ForecastWidget::updateForecast(double currentPressure, double predicted30,
    double predicted60, double predicted120, double confidence,
    double trendSlope, double accuracy, double mlScore,
    int mlSamples, uint64_t totalPredictions, uint64_t correctPredictions,
    uint64_t falsePos, uint64_t falseNeg)
{
    auto now = QDateTime::currentDateTime();
    m_timestamps.push_back(now);
    m_actualValues.push_back(currentPressure);
    m_predictedValues.push_back(predicted30);
    while(m_timestamps.size() > MAX_POINTS) {
        m_timestamps.pop_front();
        m_actualValues.pop_front();
        m_predictedValues.pop_front();
    }
    updateChart();
    m_forecast30Series->clear();
    m_forecast60Series->clear();
    m_forecast120Series->clear();
    auto t = now.toMSecsSinceEpoch();
    m_forecast30Series->append(t, currentPressure);
    m_forecast30Series->append(t + 30000, predicted30);
    m_forecast60Series->append(t, currentPressure);
    m_forecast60Series->append(t + 60000, predicted60);
    m_forecast120Series->append(t, currentPressure);
    m_forecast120Series->append(t + 120000, predicted120);
    m_accuracyLabel->setText(QString("Accuracy: %1%").arg(accuracy * 100.0, 0, 'f', 1));
    m_predictionsLabel->setText(QString("Total: %1 | Correct: %2 | FP: %3 | FN: %4")
        .arg(totalPredictions).arg(correctPredictions).arg(falsePos).arg(falseNeg));
    m_mlScoreLabel->setText(QString("Score: %1 (samples: %2)").arg(mlScore, 0, 'f', 1).arg(mlSamples));
    m_confidenceLabel->setText(QString("Confidence: %1%").arg(confidence * 100.0, 0, 'f', 1));
    QString trendText;
    if(trendSlope > 5) trendText = "Rising";
    else if(trendSlope > 1) trendText = "Slightly rising";
    else if(trendSlope < -5) trendText = "Falling";
    else if(trendSlope < -1) trendText = "Slightly falling";
    else trendText = "Stable";
    m_trendLabel->setText(QString("Trend: %1 (%2/s)").arg(trendText).arg(trendSlope, 0, 'f', 2));
    if(m_metricsTable) {
        m_metricsTable->setItem(0, 1, new QTableWidgetItem(QString::number(currentPressure, 'f', 1)));
        m_metricsTable->setItem(0, 2, new QTableWidgetItem(QString("%1 / %2 / %3")
            .arg(predicted30, 0, 'f', 1).arg(predicted60, 0, 'f', 1).arg(predicted120, 0, 'f', 1)));
        m_metricsTable->setItem(1, 1, new QTableWidgetItem(QString::number(confidence * 100.0, 'f', 0) + "%"));
        m_metricsTable->setItem(1, 2, new QTableWidgetItem("--"));
        m_metricsTable->setItem(2, 1, new QTableWidgetItem(QString::number(mlScore, 'f', 1)));
        m_metricsTable->setItem(2, 2, new QTableWidgetItem(QString("(%1 samples)").arg(mlSamples)));
        m_metricsTable->setItem(3, 1, new QTableWidgetItem(trendText));
        m_metricsTable->setItem(3, 2, new QTableWidgetItem(QString::number(trendSlope, 'f', 2) + "/s"));
    }
}
} // namespace RAMFlux::UI
