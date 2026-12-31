// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QObject>

class TestTranslationManager : public QObject {
    Q_OBJECT
private slots:
    void testResolveLanguage();
    void testInstallPortuguese();
    void testFallbackEnglish();
    void testMissingFile();
};
