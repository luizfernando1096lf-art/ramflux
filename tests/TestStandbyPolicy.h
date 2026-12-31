// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QObject>

class TestStandbyPolicy : public QObject {
    Q_OBJECT
private slots:
    void testLowPressureTargetsPriorityZero();
    void testHighPressureDemotesAndPurges();
    void testCriticalPressureFullPurge();
    void testBucketsAndClamping();
    void testPriorityLabels();
};
