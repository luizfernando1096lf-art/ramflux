// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QObject>

class TestPluginContract : public QObject {
    Q_OBJECT
private slots:
    void testAbiContract();
};
