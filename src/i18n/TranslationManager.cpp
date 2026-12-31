// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "TranslationManager.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QLocale>
#include <QTranslator>
#include <QXmlStreamReader>

namespace RAMFlux::I18n {

namespace {
const QChar kContextSep(0x001F);

class TsTranslator : public QTranslator {
public:
    explicit TsTranslator(QObject* parent = nullptr) : QTranslator(parent) {}

    bool loadTs(const QString& filePath) {
        QFile file(filePath);
        if(!file.open(QIODevice::ReadOnly)) return false;
        QXmlStreamReader xml(&file);
        QString context;
        QString source;
        QString translation;
        QString translationType;
        bool inMessage = false;
        bool hasSource = false;
        bool hasTranslation = false;
        while(!xml.atEnd()) {
            xml.readNext();
            if(xml.isStartElement()) {
                const auto name = xml.name();
                if(name == QLatin1String("context")) {
                    context.clear();
                } else if(name == QLatin1String("name") && !inMessage) {
                    context = xml.readElementText().trimmed();
                } else if(name == QLatin1String("message")) {
                    inMessage = true;
                    source.clear();
                    translation.clear();
                    translationType.clear();
                    hasSource = false;
                    hasTranslation = false;
                } else if(name == QLatin1String("source") && inMessage) {
                    source = xml.readElementText();
                    hasSource = true;
                } else if(name == QLatin1String("translation") && inMessage) {
                    translationType = xml.attributes().value(QLatin1String("type")).toString();
                    translation = xml.readElementText();
                    hasTranslation = true;
                }
            } else if(xml.isEndElement()) {
                if(xml.name() == QLatin1String("message")) {
                    if(inMessage && hasSource && hasTranslation &&
                       !translation.isEmpty() && translationType != QLatin1String("unfinished") &&
                       translationType != QLatin1String("obsolete")) {
                        m_byContext.insert(context + kContextSep + source, translation);
                        // Context fallback: the first translation for a source
                        // string wins so QObject::tr() works even if a class
                        // moved between namespaces.
                        if(!m_bySource.contains(source)) m_bySource.insert(source, translation);
                    }
                    inMessage = false;
                }
            }
        }
        if(xml.hasError()) return false;
        return !m_bySource.isEmpty();
    }

    QString translate(const char* context, const char* sourceText,
        const char* disambiguation, int n) const override {
        Q_UNUSED(disambiguation);
        Q_UNUSED(n);
        if(!sourceText) return {};
        const QString source = QString::fromUtf8(sourceText);
        if(context) {
            const QString key = QString::fromUtf8(context) + kContextSep + source;
            auto it = m_byContext.constFind(key);
            if(it != m_byContext.constEnd()) return it.value();
        }
        auto it = m_bySource.constFind(source);
        if(it != m_bySource.constEnd()) return it.value();
        return {};
    }

    bool isEmpty() const override { return m_bySource.isEmpty(); }

private:
    QHash<QString, QString> m_byContext;
    QHash<QString, QString> m_bySource;
};
} // namespace

TranslationManager& TranslationManager::instance() {
    static TranslationManager manager;
    return manager;
}

QStringList TranslationManager::availableLanguages() {
    return {QStringLiteral("en"), QStringLiteral("pt_BR")};
}

QString TranslationManager::displayName(const QString& code) {
    if(code == QLatin1String("pt_BR")) return QStringLiteral("Português (Brasil)");
    if(code == QLatin1String("en")) return QStringLiteral("English");
    return code;
}

QString TranslationManager::resolveLanguage(const QString& requested) {
    QString lang = requested.trimmed();
    if(lang.isEmpty() || lang.compare(QLatin1String("auto"), Qt::CaseInsensitive) == 0) {
        const QString sys = QLocale::system().name();
        const QString base = sys.section('_', 0, 0).toLower();
        if(base == QLatin1String("pt")) {
            return sys.compare(QLatin1String("pt_BR"), Qt::CaseInsensitive) == 0
                ? QStringLiteral("pt_BR") : QStringLiteral("pt_BR");
        }
        return QStringLiteral("en");
    }
    lang.replace('-', '_');
    for(const QString& supported : availableLanguages()) {
        if(lang.compare(supported, Qt::CaseInsensitive) == 0) return supported;
    }
    if(lang.section('_', 0, 0).compare(QLatin1String("pt"), Qt::CaseInsensitive) == 0) {
        return QStringLiteral("pt_BR");
    }
    return QStringLiteral("en");
}

bool TranslationManager::loadTsFile(const QString& filePath, const QString& language) {
    if(m_translator) {
        QCoreApplication::removeTranslator(m_translator.get());
        m_translator.reset();
    }
    auto* ts = new TsTranslator();
    if(!ts->loadTs(filePath)) {
        delete ts;
        m_language = QStringLiteral("en");
        return false;
    }
    m_translator.reset(ts);
    QCoreApplication::installTranslator(m_translator.get());
    m_language = language;
    return true;
}

bool TranslationManager::install(const QString& requested) {
    const QString lang = resolveLanguage(requested);
    if(lang == QLatin1String("en")) {
        if(m_translator) {
            QCoreApplication::removeTranslator(m_translator.get());
            m_translator.reset();
        }
        m_language = QStringLiteral("en");
        return true;
    }
    const QString path = QStringLiteral(":/i18n/ramflux_%1.ts").arg(lang);
    if(QFile::exists(path) && loadTsFile(path, lang)) return true;
    if(m_translator) {
        QCoreApplication::removeTranslator(m_translator.get());
        m_translator.reset();
    }
    m_language = QStringLiteral("en");
    return false;
}

} // namespace RAMFlux::I18n
