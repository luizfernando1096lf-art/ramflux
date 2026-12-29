// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QObject>

class TestCliSettings : public QObject {
    Q_OBJECT
private slots:
    void testFindProfileIndex();
    void testBoolSettingKeys();
    void testParseBoolSetting();
    void testParseClampedIntSetting();
    void testInternalConfigKey();
    void testCanonicalSettingKey();
};
