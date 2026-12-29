// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "UpdateChecker.h"
#include "core/Logger.h"
#include "shared/Constants.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QUrl>
namespace RAMFlux::IO {
UpdateChecker::UpdateChecker(QObject* parent) : QObject(parent) {}
static bool isValidReleaseUrl(const QString& url, const QString& expectedPathPrefix) {
    QUrl u(url);
    if(!u.isValid()) return false;
    if(u.scheme() != "https") return false;
    if(u.host() != "github.com" && u.host() != "objects.githubusercontent.com"
        && u.host() != "release-assets.githubusercontent.com") return false;
    if(u.path().isEmpty() || !u.path().startsWith(expectedPathPrefix)) return false;
    if(u.hasFragment() || u.path().contains("..") || url.contains('@')) return false;
    return true;
}
QVersionNumber UpdateChecker::currentVersion() {
    return QVersionNumber::fromString(Constants::APP_VERSION);
}
void UpdateChecker::checkForUpdates() {
    doCheck(false);
}
void UpdateChecker::checkSilent() {
    doCheck(true);
}
void UpdateChecker::doCheck(bool silent) {
    m_silent = silent;
    auto* manager = new QNetworkAccessManager(this);
    QString url = QString("https://api.github.com/repos/%1/%2/releases/latest")
        .arg(REPO_OWNER).arg(REPO_NAME);
    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::UserAgentHeader, "RAMFlux-Updater/1.0");
    req.setTransferTimeout(10000);
    auto* reply = manager->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, manager]() {
        if(reply->error() != QNetworkReply::NoError) {
            m_lastResult = UpdateInfo{};
            m_lastResult.error = reply->errorString().toStdString();
            if(!m_silent)
                Core::Logger::instance().warn("[UpdateChecker] " + m_lastResult.error);
            emit updateCheckComplete(m_lastResult);
        } else {
            parseResponse(reply->readAll());
            emit updateCheckComplete(m_lastResult);
            if(m_lastResult.available)
                emit updateAvailable(m_lastResult);
        }
        reply->deleteLater();
        manager->deleteLater();
    });
}
UpdateInfo UpdateChecker::lastResult() const { return m_lastResult; }
void UpdateChecker::parseResponse(const QByteArray& data) {
    auto doc = QJsonDocument::fromJson(data);
    if(doc.isNull() || !doc.isObject()) {
        m_lastResult.error = "Invalid JSON response";
        return;
    }
    auto obj = doc.object();
    QString tag = obj["tag_name"].toString();
    if(tag.startsWith('v')) tag = tag.mid(1);
    QVersionNumber remoteVer = QVersionNumber::fromString(tag);
    if(remoteVer.isNull()) {
        m_lastResult.error = std::string("Could not parse version: ") + tag.toStdString();
        return;
    }
    QVersionNumber curVer = currentVersion();
    m_lastResult.latestVersion = remoteVer;
    m_lastResult.releaseName = obj["name"].toString().toStdString();
    m_lastResult.changelogUrl = obj["html_url"].toString().toStdString();
    auto assets = obj["assets"].toArray();
    QString expectedPrefix = QString("/%1/%2/releases/download/").arg(REPO_OWNER).arg(REPO_NAME);
    for(auto a : assets) {
        auto ao = a.toObject();
        QString name = ao["name"].toString();
        QString url = ao["browser_download_url"].toString();
        if(!isValidReleaseUrl(url, expectedPrefix)) continue;
        if(name.endsWith(".msi") || (name.endsWith(".exe") && name.contains("RAMFlux"))) {
            m_lastResult.downloadUrl = url.toStdString();
            break;
        }
    }
    // No fallback to first asset — require a strictly-validated release URL
    m_lastResult.available = remoteVer > curVer;
    if(m_lastResult.available) {
        Core::Logger::instance().info(std::string("[UpdateChecker] v")
            + tag.toStdString() + " available (current: v"
            + curVer.toString().toStdString() + ")");
    }
}
} // namespace RAMFlux::IO
