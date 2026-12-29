// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "PrefetchWidget.h"
#include "core/FluxCore.h"
#include "ai/HeuristicEngine.h"
#include "shared/StartupMarker.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>

namespace RAMFlux::UI {

static QString formatBytes(uint64_t bytes) {
    if(bytes >= 1073741824ULL) return QString("%1 GB").arg(bytes / 1073741824.0, 0, 'f', 2);
    if(bytes >= 1048576ULL) return QString("%1 MB").arg(bytes / 1048576.0, 0, 'f', 1);
    if(bytes >= 1024ULL) return QString("%1 KB").arg(bytes / 1024.0, 0, 'f', 0);
    return QString("%1 B").arg(bytes);
}

PrefetchWidget::PrefetchWidget(QWidget* parent) : QWidget(parent) {
    setupUI();
    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, &PrefetchWidget::refresh);
    m_timer->start(5000);
}

void PrefetchWidget::setupUI() {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    auto* group = new QGroupBox("Page Prefetcher");
    auto* groupLayout = new QVBoxLayout(group);

    m_statusLabel = new QLabel("Status: idle");
    m_statusLabel->setStyleSheet("font-size: 13px; font-weight: bold; padding: 2px;");
    groupLayout->addWidget(m_statusLabel);

    auto* grid = new QHBoxLayout;
    m_targetsLabel = new QLabel("Targets: 0");
    m_pagesLabel = new QLabel("Pages: 0");
    m_bytesLabel = new QLabel("Data: 0");
    m_totalLabel = new QLabel("Total ops: 0");
    for(auto* l : {m_targetsLabel, m_pagesLabel, m_bytesLabel, m_totalLabel}) {
        l->setStyleSheet("padding: 2px 8px;");
        grid->addWidget(l);
    }
    grid->addStretch();
    groupLayout->addLayout(grid);
    layout->addWidget(group);
}

void PrefetchWidget::refresh() {
    markStartup("PrefetchWidget::refresh begin");
    auto* engine = dynamic_cast<AI::HeuristicEngine*>(
        Core::FluxCore::instance().moduleManager().getModule("HeuristicEngine"));
    if(!engine) return;
    auto pf = engine->currentReport().prefetch;

    if(pf.triggered)
        m_statusLabel->setText(QString("Status: prefetched — %1").arg(QString::fromStdString(pf.reason)));
    else if(pf.rateLimited)
        m_statusLabel->setText("Status: rate limited (cooldown active)");
    else
        m_statusLabel->setText("Status: idle");

    if(pf.rateLimited)
        m_statusLabel->setStyleSheet("font-size: 13px; font-weight: bold; color: #f9e2af; padding: 2px;");
    else if(pf.triggered)
        m_statusLabel->setStyleSheet("font-size: 13px; font-weight: bold; color: #a6e3a1; padding: 2px;");
    else
        m_statusLabel->setStyleSheet("font-size: 13px; font-weight: bold; color: #a6adc8; padding: 2px;");

    m_targetsLabel->setText(QString("Targets: %1").arg(pf.processesTargeted));
    m_pagesLabel->setText(QString("Pages: %1").arg(pf.pagesPrefetched));
    m_bytesLabel->setText(QString("Data: %1").arg(formatBytes(pf.bytesPrefetched)));
    m_totalLabel->setText(QString("Total ops: %1 (%2 pages)")
        .arg(pf.totalPrefetches).arg(pf.totalPagesEver));
}

} // namespace RAMFlux::UI
