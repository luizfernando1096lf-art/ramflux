// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QWidget>
#include <QLabel>
#include <QTableWidget>
#include <QChart>
#include <QChartView>
#include <QLineSeries>
#include <QValueAxis>
#include <QDateTimeAxis>
#include <deque>
#include <cstdint>
namespace RAMFlux::UI {
class ForecastWidget : public QWidget {
    Q_OBJECT
public:
    explicit ForecastWidget(QWidget* parent = nullptr);
    void updateForecast(double currentPressure, double predicted30, double predicted60,
        double predicted120, double confidence, double trendSlope,
        double accuracy, double mlScore, int mlSamples,
        uint64_t totalPredictions, uint64_t correctPredictions,
        uint64_t falsePos, uint64_t falseNeg);
private:
    void setupUI();
    void updateChart();
    QChart* m_chart;
    QChartView* m_chartView;
    QValueAxis* m_axisY;
    QDateTimeAxis* m_axisX;
    QLineSeries* m_actualSeries;
    QLineSeries* m_predictedSeries;
    QLineSeries* m_forecast30Series;
    QLineSeries* m_forecast60Series;
    QLineSeries* m_forecast120Series;
    QLabel* m_accuracyLabel;
    QLabel* m_predictionsLabel;
    QLabel* m_mlScoreLabel;
    QLabel* m_trendLabel;
    QLabel* m_confidenceLabel;
    QTableWidget* m_metricsTable;
    std::deque<QDateTime> m_timestamps;
    std::deque<double> m_actualValues;
    std::deque<double> m_predictedValues;
    static constexpr size_t MAX_POINTS = 120;
};
} // namespace RAMFlux::UI
