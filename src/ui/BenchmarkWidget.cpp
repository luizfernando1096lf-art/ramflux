// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "BenchmarkWidget.h"
#include "benchmark/BenchmarkRunner.h"
#include "benchmark/BenchmarkTypes.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QFormLayout>
#include <QDesktopServices>
#include <QUrl>
#include <QDir>
#include <QDateTime>
#include <sstream>

namespace RAMFlux::UI {

BenchmarkWorker::BenchmarkWorker(const RAMFlux::Benchmark::BenchmarkConfig& cfg,
                                 std::shared_ptr<std::atomic<bool>> cancelFlag)
    : m_cfg(cfg), m_cancelFlag(std::move(cancelFlag)) {}

void BenchmarkWorker::requestCancel() {
    if(m_cancelFlag) m_cancelFlag->store(true);
}

void BenchmarkWorker::run() {
    RAMFlux::Benchmark::BenchmarkRunner runner(m_cfg);
    runner.setCancelFlag(m_cancelFlag);
    emit phaseChanged("Warmup");
    emit progressUpdated(5, "Starting...");
    if(!runner.run()) {
        if(runner.wasCancelled()) emit error("Benchmark cancelled");
        else emit error("Benchmark run failed");
        return;
    }
    if(runner.wasCancelled()) {
        emit error("Benchmark cancelled");
        return;
    }
    emit phaseChanged("Generating report");
    emit progressUpdated(90, "Writing output files...");
    runner.generateReport();
    emit progressUpdated(100, "Complete");
    auto rep = runner.report();
    emit finished(rep);
}

BenchmarkWidget::BenchmarkWidget(QWidget* parent) : QWidget(parent) {
    qRegisterMetaType<RAMFlux::Benchmark::BenchmarkReport>("RAMFlux::Benchmark::BenchmarkReport");
    setupUI();
}
BenchmarkWidget::~BenchmarkWidget() {
    if(m_worker) m_worker->requestCancel();
    if(m_workerThread) {
        QThread* thread = m_workerThread;
        m_workerThread = nullptr;
        m_worker = nullptr;
        if(thread->isRunning()) {
            if(!thread->wait(15000)) {
                // Never destroy a running QThread. Detach it and let it clean up itself.
                thread->setParent(nullptr);
                QObject::disconnect(thread, nullptr, this, nullptr);
                QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
                return;
            }
        }
    }
}
void BenchmarkWidget::setupUI() {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    auto* cfgGroup = new QGroupBox("Benchmark Configuration");
    auto* form = new QFormLayout(cfgGroup);
    m_baselineSpin = new QSpinBox;
    m_baselineSpin->setRange(10, 600);
    m_baselineSpin->setValue(60);
    m_baselineSpin->setSuffix(" sec");
    form->addRow("Baseline:", m_baselineSpin);
    m_postOptSpin = new QSpinBox;
    m_postOptSpin->setRange(10, 600);
    m_postOptSpin->setValue(120);
    m_postOptSpin->setSuffix(" sec");
    form->addRow("Post-optimization:", m_postOptSpin);
    m_pressureSpin = new QSpinBox;
    m_pressureSpin->setRange(5, 300);
    m_pressureSpin->setValue(30);
    m_pressureSpin->setSuffix(" sec");
    form->addRow("Pressure duration:", m_pressureSpin);
    m_skipPressureCheck = new QCheckBox("Skip pressure phase");
    form->addRow("", m_skipPressureCheck);
    layout->addWidget(cfgGroup);
    auto* ctrlLayout = new QHBoxLayout;
    m_startBtn = new QPushButton("Run Benchmark");
    m_startBtn->setMinimumHeight(36);
    connect(m_startBtn, &QPushButton::clicked, this, &BenchmarkWidget::onStartStop);
    ctrlLayout->addWidget(m_startBtn);
    m_openReportBtn = new QPushButton("Open Report Folder");
    m_openReportBtn->setEnabled(false);
    connect(m_openReportBtn, &QPushButton::clicked, this, &BenchmarkWidget::onOpenReport);
    ctrlLayout->addWidget(m_openReportBtn);
    layout->addLayout(ctrlLayout);
    m_phaseLabel = new QLabel("Ready");
    QFont pf = m_phaseLabel->font();
    pf.setBold(true);
    m_phaseLabel->setFont(pf);
    layout->addWidget(m_phaseLabel);
    m_progressBar = new QProgressBar;
    m_progressBar->setRange(0, 100);
    m_progressBar->setValue(0);
    layout->addWidget(m_progressBar);
    m_detailLabel = new QLabel("");
    m_detailLabel->setStyleSheet("color: #585b70;");
    layout->addWidget(m_detailLabel);
    m_resultArea = new QTextEdit;
    m_resultArea->setReadOnly(true);
    m_resultArea->setMaximumHeight(250);
    layout->addWidget(m_resultArea, 1);
}
void BenchmarkWidget::onStartStop() {
    if(m_workerThread && m_workerThread->isRunning()) {
        if(m_worker && !m_cancelRequested) {
            m_cancelRequested = true;
            m_worker->requestCancel();
            m_startBtn->setEnabled(false);
            m_startBtn->setText("Cancelling...");
            m_phaseLabel->setText("Cancelling...");
        }
        return;
    }
    m_cancelRequested = false;
    RAMFlux::Benchmark::BenchmarkConfig cfg;
    cfg.baselineDurationSec = m_baselineSpin->value();
    cfg.postOptDurationSec = m_postOptSpin->value();
    cfg.pressureDurationSec = m_pressureSpin->value();
    cfg.skipPressure = m_skipPressureCheck->isChecked();
    QString dirName = QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss");
    m_lastOutputDir = QDir("benchmark_results").absoluteFilePath(dirName);
    cfg.outputDir = m_lastOutputDir.toStdString();
    cfg.verbose = false;
    m_resultArea->clear();
    m_resultArea->append("Starting benchmark...\n");
    m_progressBar->setValue(0);
    setRunning(true);
    auto cancelFlag = std::make_shared<std::atomic<bool>>(false);
    m_worker = new BenchmarkWorker(cfg, cancelFlag);
    m_workerThread = new QThread(this);
    m_worker->moveToThread(m_workerThread);
    connect(m_workerThread, &QThread::started, m_worker, &BenchmarkWorker::run);
    connect(m_worker, &BenchmarkWorker::phaseChanged, this, &BenchmarkWidget::onPhaseChanged);
    connect(m_worker, &BenchmarkWorker::progressUpdated, this, &BenchmarkWidget::onProgressUpdated);
    connect(m_worker, &BenchmarkWorker::finished, m_workerThread, &QThread::quit, Qt::DirectConnection);
    connect(m_worker, &BenchmarkWorker::error, m_workerThread, &QThread::quit, Qt::DirectConnection);
    connect(m_worker, &BenchmarkWorker::finished, this, &BenchmarkWidget::onFinished);
    connect(m_worker, &BenchmarkWorker::error, this, &BenchmarkWidget::onError);
    connect(m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);
    QThread* thread = m_workerThread;
    connect(thread, &QThread::finished, this, [this, thread]() {
        if(m_workerThread == thread) {
            m_workerThread = nullptr;
            m_worker = nullptr;
            m_cancelRequested = false;
            setRunning(false);
        }
        thread->deleteLater();
    });
    m_workerThread->start();
}
void BenchmarkWidget::onPhaseChanged(const QString& phase) {
    m_phaseLabel->setText(phase);
}
void BenchmarkWidget::onProgressUpdated(int percent, const QString& detail) {
    m_progressBar->setValue(percent);
    m_detailLabel->setText(detail);
}
void BenchmarkWidget::onFinished(const RAMFlux::Benchmark::BenchmarkReport& report) {
    m_lastReport = std::make_unique<RAMFlux::Benchmark::BenchmarkReport>(report);
    std::ostringstream ss;
    ss << "=== RESULTS ===\n";
    ss << "Efficiency Score: " << report.efficiencyScore << " / 100\n";
    ss << "Free RAM Improvement: " << report.freeMemImprovementPct << "%\n";
    ss << "Standby Reduction: " << report.standbyReductionPct << "%\n";
    ss << "Standby Reclaimed: " << (report.standbyReclaimedBytes / (1024*1024)) << " MB\n";
    ss << "Hard Fault Change: " << report.hardFaultChangePct << "%\n";
    ss << "Hard Faults Delta: " << report.hardFaultsDelta << " /s\n";
    ss << "Pressure Reduction: " << report.pressureReductionPct << "%\n";
    ss << "Total Recovered: " << (report.totalBytesRecovered / (1024*1024)) << " MB\n";
    ss << "\nDetailed baseline stats:\n";
    ss << "  Avg free RAM: " << report.baselineStats.freeRamGB_mean << " GB\n";
    ss << "  Avg standby: " << report.baselineStats.standbyGB_mean << " GB\n";
    ss << "  Avg faults: " << report.baselineStats.hardFaults_mean << "/s\n";
    ss << "\nDetailed post-opt stats:\n";
    ss << "  Avg free RAM: " << report.postOptStats.freeRamGB_mean << " GB\n";
    ss << "  Avg standby: " << report.postOptStats.standbyGB_mean << " GB\n";
    ss << "  Avg faults: " << report.postOptStats.hardFaults_mean << "/s\n";
    m_resultArea->setPlainText(QString::fromStdString(ss.str()));
    m_openReportBtn->setEnabled(true);
}
void BenchmarkWidget::onError(const QString& msg) {
    m_resultArea->append("ERROR: " + msg);
}
void BenchmarkWidget::onOpenReport() {
    if(!m_lastOutputDir.isEmpty())
        QDesktopServices::openUrl(QUrl::fromLocalFile(m_lastOutputDir));
}
void BenchmarkWidget::setRunning(bool running) {
    m_startBtn->setText(running ? "Cancel" : "Run Benchmark");
    m_startBtn->setEnabled(true);
    m_baselineSpin->setEnabled(!running);
    m_postOptSpin->setEnabled(!running);
    m_pressureSpin->setEnabled(!running);
    m_skipPressureCheck->setEnabled(!running);
}
} // namespace RAMFlux::UI
