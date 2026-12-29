// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QObject>

class TestQosPersistence : public QObject {
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void testAddRemoveAndPersist();
    void testRuleValidation();
    void testRuleCap();
    void testEnabledPersists();
    void testLoadRulesFiltersAndClamps();
};
