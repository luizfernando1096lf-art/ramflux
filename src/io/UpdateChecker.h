// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QObject>
#include <QString>
#include <QVersionNumber>
#include <string>
#include <functional>
namespace RAMFlux::IO {

struct UpdateInfo {
    bool available{false};
    QVersionNumber latestVersion;
    std::string downloadUrl;
    std::string changelogUrl;
    std::string releaseName;
    std::string error;
};

class UpdateChecker : public QObject {
    Q_OBJECT
public:
    explicit UpdateChecker(QObject* parent = nullptr);
    void checkForUpdates();
    void checkSilent();
    UpdateInfo lastResult() const;
    static QVersionNumber currentVersion();
    static constexpr const char* REPO_OWNER = "luizfernando1096lf-art";
    static constexpr const char* REPO_NAME = "ramflux";

signals:
    void updateCheckComplete(const RAMFlux::IO::UpdateInfo& info);
    void updateAvailable(const RAMFlux::IO::UpdateInfo& info);

private:
    void parseResponse(const QByteArray& data);
    void doCheck(bool silent);
    UpdateInfo m_lastResult;
    bool m_silent{false};
};

} // namespace RAMFlux::IO
