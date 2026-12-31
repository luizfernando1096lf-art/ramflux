// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QObject>

class TestTransactionJournal : public QObject {
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void testSanitizeRejectsInvalid();
    void testAppendLoadRoundtripAndRemove();
    void testCorruptedDataIgnored();
    void testRecoverScopesAndRetry();
    void testChaosCrashMidApplyRecovery();
    void testRealRecoveryDeadAliveAndFileCache();
    void testHandlerExceptionKeepsEntry();
};
