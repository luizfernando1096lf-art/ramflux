// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QObject>

class TestDedupAccounting : public QObject {
    Q_OBJECT
private slots:
    void testDetectionOnlyFlag();
    void testGroupPotentialSavings();
};
