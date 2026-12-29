// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QObject>

class TestConfigSerialization : public QObject {
    Q_OBJECT
private slots:
    void testKeyFilters();
    void testRoundTrip();
    void testRejectInvalidDocuments();
    void testSettingsCapsAndFilters();
    void testRuleSanitization();
    void testQosValidationAndCaps();
    void testProfileIndexClamp();
};
