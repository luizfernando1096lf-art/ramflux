// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QObject>

class TestColdPagePolicy : public QObject {
    Q_OBJECT
private slots:
    void testEligibleColdProcess();
    void testThresholdsAndBoundaries();
    void testSafetyExclusions();
    void testRatioClamping();
};
