// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include <QCoreApplication>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>
#include "TestBenchmarkAnalyzer.h"
#include "TestCliSettings.h"
#include "TestConfigSerialization.h"
#include "TestDedupAccounting.h"
#include "TestQosPersistence.h"
#include "TestAutoProfileLearner.h"
#include "TestTranslationManager.h"
#include "TestStandbyPolicy.h"
#include "TestPluginContract.h"
#include "TestTransactionJournal.h"
#include "TestColdPagePolicy.h"
#include "TestQosRollback.h"

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    // Redirect every QSettings(IniFormat, UserScope) access to an isolated
    // temporary directory so tests never touch the real %APPDATA%\RAMFlux.
    QTemporaryDir tempDir;
    if(!tempDir.isValid()) {
        qCritical("Failed to create temporary settings directory");
        return 2;
    }
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tempDir.path());
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, tempDir.path());

    int status = 0;
    {
        TestBenchmarkAnalyzer tc;
        status |= QTest::qExec(&tc, argc, argv);
    }
    {
        TestDedupAccounting tc;
        status |= QTest::qExec(&tc, argc, argv);
    }
    {
        TestCliSettings tc;
        status |= QTest::qExec(&tc, argc, argv);
    }
    {
        TestConfigSerialization tc;
        status |= QTest::qExec(&tc, argc, argv);
    }
    {
        TestQosPersistence tc;
        status |= QTest::qExec(&tc, argc, argv);
    }
    {
        TestAutoProfileLearner tc;
        status |= QTest::qExec(&tc, argc, argv);
    }
    {
        TestTranslationManager tc;
        status |= QTest::qExec(&tc, argc, argv);
    }
    {
        TestStandbyPolicy tc;
        status |= QTest::qExec(&tc, argc, argv);
    }
    {
        TestPluginContract tc;
        status |= QTest::qExec(&tc, argc, argv);
    }
    {
        TestTransactionJournal tc;
        status |= QTest::qExec(&tc, argc, argv);
    }
    {
        TestColdPagePolicy tc;
        status |= QTest::qExec(&tc, argc, argv);
    }
    {
        TestQosRollback tc;
        status |= QTest::qExec(&tc, argc, argv);
    }
    return status;
}
