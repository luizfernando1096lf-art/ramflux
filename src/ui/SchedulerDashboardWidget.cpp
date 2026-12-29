#include "SchedulerDashboardWidget.h"
#include "core/FluxCore.h"
#include "scheduler/FluxScheduler.h"
#include "shared/StartupMarker.h"
#include "ai/HeuristicEngine.h"
#include "ntapi/FluxNTAPI.h"
#include <QVBoxLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QFrame>

namespace RAMFlux::UI {

SchedulerDashboardWidget::SchedulerDashboardWidget(QWidget* parent) : QWidget(parent) {
    setupUI();
    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, &SchedulerDashboardWidget::refresh);
    m_timer->start(5000);
}

void SchedulerDashboardWidget::setupUI() {
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(8, 8, 8, 8);

    auto* mlGroup = new QGroupBox("ML Engine");
    auto* mlGrid = new QGridLayout(mlGroup);
    m_mlScore = new QLabel("Score: 0.0"); m_mlConf = new QLabel("Confidence: 0%"); m_mlSamples = new QLabel("Samples: 0");
    for(auto* l : {m_mlScore, m_mlConf, m_mlSamples}) l->setStyleSheet("padding: 2px 8px; font-size: 12px;");
    mlGrid->addWidget(m_mlScore, 0, 0); mlGrid->addWidget(m_mlConf, 0, 1); mlGrid->addWidget(m_mlSamples, 0, 2);
    mlGrid->setColumnStretch(3, 1);
    outer->addWidget(mlGroup);

    auto* cpuGroup = new QGroupBox("CPU Limiter");
    auto* cpuGrid = new QGridLayout(cpuGroup);
    m_cpuEnable = new QCheckBox("Enabled");
    cpuGrid->addWidget(m_cpuEnable, 0, 0, 1, 4);
    m_cpuPct = new QLabel("Limit: 50%"); m_cpuThresh = new QLabel("Process threshold: 512 MB"); m_cpuCount = new QLabel("Limited: 0 processes");
    for(auto* l : {m_cpuPct, m_cpuThresh, m_cpuCount}) l->setStyleSheet("padding: 2px 8px;");
    cpuGrid->addWidget(m_cpuPct, 1, 0); cpuGrid->addWidget(m_cpuThresh, 1, 1); cpuGrid->addWidget(m_cpuCount, 1, 2);
    cpuGrid->setColumnStretch(3, 1);
    outer->addWidget(cpuGroup);

    auto* susGroup = new QGroupBox("Process Suspender");
    auto* susGrid = new QGridLayout(susGroup);
    m_suspendEnable = new QCheckBox("Enabled");
    susGrid->addWidget(m_suspendEnable, 0, 0, 1, 4);
    m_suspendThresh = new QLabel("Threshold: 1024 MB"); m_suspendCount = new QLabel("Suspended: 0"); m_suspendTotal = new QLabel("Total: 0");
    for(auto* l : {m_suspendThresh, m_suspendCount, m_suspendTotal}) l->setStyleSheet("padding: 2px 8px;");
    susGrid->addWidget(m_suspendThresh, 1, 0); susGrid->addWidget(m_suspendCount, 1, 1); susGrid->addWidget(m_suspendTotal, 1, 2);
    susGrid->setColumnStretch(3, 1);
    outer->addWidget(susGroup);

    auto* netGroup = new QGroupBox("Network QoS");
    auto* netGrid = new QGridLayout(netGroup);
    m_netEnable = new QCheckBox("Enabled");
    netGrid->addWidget(m_netEnable, 0, 0, 1, 4);
    m_netCount = new QLabel("Prioritized: 0 processes");
    m_netCount->setStyleSheet("padding: 2px 8px;");
    netGrid->addWidget(m_netCount, 1, 0); netGrid->setColumnStretch(1, 1);
    outer->addWidget(netGroup);
    outer->addStretch();
}

void SchedulerDashboardWidget::refresh() {
    markStartup("SchedulerDashboardWidget::refresh begin");
    auto* scheduler = dynamic_cast<Scheduler::FluxScheduler*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxScheduler"));

    auto* engine = dynamic_cast<AI::HeuristicEngine*>(
        Core::FluxCore::instance().moduleManager().getModule("HeuristicEngine"));
    if(engine) {
        auto r = engine->currentReport();
        m_mlScore->setText(QString("Score: %1").arg(r.mlScore, 0, 'f', 1));
        m_mlConf->setText(QString("Confidence: %1%").arg(r.mlConfidence * 100.0, 0, 'f', 0));
        m_mlSamples->setText(QString("Samples: %1").arg(r.mlSampleCount));
    }

    if(scheduler) {
        auto& cpu = scheduler->cpuLimiter();
        m_cpuEnable->setChecked(cpu.isEnabled());
        m_cpuPct->setText(QString("Limit: %1%").arg(cpu.limitPercent()));
        m_cpuThresh->setText(QString("Process threshold: %1 MB").arg(cpu.processThresholdMB()));
        auto cpuPids = cpu.limitedPids();
        m_cpuCount->setText(QString("Limited: %1 processes").arg(cpuPids.size()));

        auto& sus = scheduler->processSuspender();
        m_suspendEnable->setChecked(sus.isEnabled());
        m_suspendThresh->setText(QString("Threshold: %1 MB").arg(sus.suspendThresholdMB()));
        auto susPids = sus.suspendedPids();
        m_suspendCount->setText(QString("Suspended: %1").arg(susPids.size()));
        m_suspendTotal->setText(QString("Total: %1").arg(sus.totalSuspended()));

        auto& net = scheduler->networkQoS();
        m_netEnable->setChecked(net.isEnabled());
        auto netPids = net.prioritizedPids();
        m_netCount->setText(QString("Prioritized: %1 processes").arg(netPids.size()));
    }
}

} // namespace RAMFlux::UI
