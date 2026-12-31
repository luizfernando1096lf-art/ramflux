// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "TestTranslationManager.h"
#include "i18n/TranslationManager.h"
#include <QCoreApplication>
#include <QTest>

using namespace RAMFlux::I18n;

void TestTranslationManager::testResolveLanguage() {
    QCOMPARE(TranslationManager::resolveLanguage("en"), QStringLiteral("en"));
    QCOMPARE(TranslationManager::resolveLanguage("EN"), QStringLiteral("en"));
    QCOMPARE(TranslationManager::resolveLanguage("pt_BR"), QStringLiteral("pt_BR"));
    QCOMPARE(TranslationManager::resolveLanguage("pt-BR"), QStringLiteral("pt_BR"));
    QCOMPARE(TranslationManager::resolveLanguage("pt"), QStringLiteral("pt_BR"));
    QCOMPARE(TranslationManager::resolveLanguage("english"), QStringLiteral("en"));
    QCOMPARE(TranslationManager::resolveLanguage("klingon"), QStringLiteral("en"));
    QVERIFY(TranslationManager::availableLanguages().contains("pt_BR"));
    QCOMPARE(TranslationManager::displayName("pt_BR"), QStringLiteral("Português (Brasil)"));
}

void TestTranslationManager::testInstallPortuguese() {
    auto& mgr = TranslationManager::instance();
    QVERIFY(mgr.install("pt_BR"));
    QCOMPARE(mgr.currentLanguage(), QStringLiteral("pt_BR"));
    QCOMPARE(QCoreApplication::translate("MainWindow", "Dashboard"), QStringLiteral("Painel"));
    QCOMPARE(QCoreApplication::translate("MainWindow", "Processes"), QStringLiteral("Processos"));
    QCOMPARE(QCoreApplication::translate("MainWindow", "&File"), QStringLiteral("&Arquivo"));
    QCOMPARE(QCoreApplication::translate("SettingsDialog", "RAMFlux Settings"),
        QStringLiteral("Configurações do RAMFlux"));
    // Unknown source strings fall through to the original text.
    QCOMPARE(QCoreApplication::translate("MainWindow", "Unmapped String"),
        QStringLiteral("Unmapped String"));
}

void TestTranslationManager::testFallbackEnglish() {
    auto& mgr = TranslationManager::instance();
    QVERIFY(mgr.install("en"));
    QCOMPARE(mgr.currentLanguage(), QStringLiteral("en"));
    QCOMPARE(QCoreApplication::translate("MainWindow", "Dashboard"), QStringLiteral("Dashboard"));
    // Unknown language code also falls back to the source language.
    QVERIFY(mgr.install("does_not_exist"));
    QCOMPARE(mgr.currentLanguage(), QStringLiteral("en"));
}

void TestTranslationManager::testMissingFile() {
    auto& mgr = TranslationManager::instance();
    QVERIFY(!mgr.loadTsFile(QStringLiteral("Z:/definitely/missing/file.ts"), QStringLiteral("pt_BR")));
    QCOMPARE(mgr.currentLanguage(), QStringLiteral("en"));
}
