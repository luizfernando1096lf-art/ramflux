// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QObject>

class TestAutoProfileLearner : public QObject {
    Q_OBJECT
private slots:
    void testThresholdRequiresThreeExecutions();
    void testStrictBounds();
    void testCriticalProcessIgnored();
    void testPidReuseFinalizesRun();
    void testPersistenceRoundTrip();
};
