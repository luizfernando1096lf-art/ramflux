// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QObject>

class TestBenchmarkAnalyzer : public QObject {
    Q_OBJECT
private slots:
    void testStatisticsHelpers();
    void testStatisticsHelpersEmpty();
    void testCalculateStats();
    void testComputeReportAbsoluteMetrics();
    void testComputeReportClampsNegativeStandby();
    void testComputeReportMissingPhases();
    void testSanitizeReportPrefix();
};
