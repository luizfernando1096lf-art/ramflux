// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QWidget>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QCheckBox>
#include <QProgressBar>
#include <QTextEdit>
#include <QThread>
#include <QTimer>
#include <QPointer>
#include <atomic>
#include <memory>
#include "benchmark/BenchmarkTypes.h"
namespace RAMFlux::Benchmark {
class BenchmarkRunner;
}

namespace RAMFlux::UI {

class BenchmarkWorker : public QObject {
    Q_OBJECT
public:
    explicit BenchmarkWorker(const Benchmark::BenchmarkConfig& cfg,
                             std::shared_ptr<std::atomic<bool>> cancelFlag);
    void requestCancel();
public slots:
    void run();
signals:
    void phaseChanged(const QString& phase);
    void progressUpdated(int percent, const QString& detail);
    void finished(const Benchmark::BenchmarkReport& report);
    void error(const QString& msg);
private:
    Benchmark::BenchmarkConfig m_cfg;
    std::shared_ptr<std::atomic<bool>> m_cancelFlag;
};

class BenchmarkWidget : public QWidget {
    Q_OBJECT
public:
    explicit BenchmarkWidget(QWidget* parent = nullptr);
    ~BenchmarkWidget() override;
private slots:
    void onStartStop();
    void onPhaseChanged(const QString& phase);
    void onProgressUpdated(int percent, const QString& detail);
    void onFinished(const Benchmark::BenchmarkReport& report);
    void onError(const QString& msg);
    void onOpenReport();
private:
    void setupUI();
    void setRunning(bool running);
    QSpinBox* m_baselineSpin;
    QSpinBox* m_postOptSpin;
    QSpinBox* m_pressureSpin;
    QCheckBox* m_skipPressureCheck;
    QPushButton* m_startBtn;
    QPushButton* m_openReportBtn;
    QLabel* m_phaseLabel;
    QProgressBar* m_progressBar;
    QLabel* m_detailLabel;
    QTextEdit* m_resultArea;
    QThread* m_workerThread{nullptr};
    QPointer<BenchmarkWorker> m_worker;
    bool m_cancelRequested{false};
    std::unique_ptr<Benchmark::BenchmarkReport> m_lastReport;
    QString m_lastOutputDir;
};

} // namespace RAMFlux::UI
