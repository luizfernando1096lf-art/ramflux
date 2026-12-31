// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QHash>
#include <QString>
#include <QStringList>
#include <memory>

class QTranslator;

namespace RAMFlux::I18n {

// Lightweight Qt i18n loader that reads the versioned Qt Linguist .ts files
// from the ":/i18n" Qt resource prefix directly (no lrelease/.qm needed).
// The files live in translations/ so they can still be edited with Linguist
// or a text editor and tested on every build.
class TranslationManager {
public:
    static TranslationManager& instance();

    // Languages supported by the application. "en" is the source language.
    static QStringList availableLanguages();
    static QString displayName(const QString& code);
    // Resolves "auto" (or empty) using the system locale; unknown codes fall
    // back to English.
    static QString resolveLanguage(const QString& requested);

    // Installs the requested language (or removes the translator for "en").
    // Returns true on success (always true for English).
    bool install(const QString& requested);
    QString currentLanguage() const { return m_language; }
    // Loads a .ts file directly (used by tests and custom deployments).
    bool loadTsFile(const QString& filePath, const QString& language);

private:
    TranslationManager() = default;
    std::unique_ptr<QTranslator> m_translator;
    QString m_language{"en"};
};

} // namespace RAMFlux::I18n
