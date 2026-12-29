// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "PluginBrowserWidget.h"
#include "core/FluxCore.h"
#include "core/ModuleManager.h"
#include "core/Logger.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
namespace RAMFlux::UI {
PluginBrowserWidget::PluginBrowserWidget(QWidget* parent) : QWidget(parent) {
    setupUI();
    refreshList();
}
void PluginBrowserWidget::setupUI() {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    auto* topBar = new QHBoxLayout;
    m_countLabel = new QLabel("Plugins: 0");
    QFont f = m_countLabel->font();
    f.setBold(true);
    m_countLabel->setFont(f);
    topBar->addWidget(m_countLabel);
    topBar->addStretch();
    m_refreshBtn = new QPushButton("Refresh");
    connect(m_refreshBtn, &QPushButton::clicked, this, &PluginBrowserWidget::refreshList);
    topBar->addWidget(m_refreshBtn);
    m_executeBtn = new QPushButton("Execute All");
    connect(m_executeBtn, &QPushButton::clicked, this, [this]() {
        auto* pm = dynamic_cast<Plugins::PluginManager*>(
            Core::FluxCore::instance().moduleManager().getModule("PluginManager"));
        if(pm) {
            pm->executeAll();
            Core::Logger::instance().info("[PluginBrowser] Executed all plugins");
        }
    });
    topBar->addWidget(m_executeBtn);
    m_reloadBtn = new QPushButton("Reload All");
    connect(m_reloadBtn, &QPushButton::clicked, this, [this]() {
        auto* pm = dynamic_cast<Plugins::PluginManager*>(
            Core::FluxCore::instance().moduleManager().getModule("PluginManager"));
        if(pm) {
            pm->unloadAll();
            pm->initialize();
            refreshList();
        }
    });
    topBar->addWidget(m_reloadBtn);
    layout->addLayout(topBar);
    m_table = new QTableWidget(0, 5);
    m_table->setHorizontalHeaderLabels({"Name", "Version", "Author", "Status", "File"});
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setAlternatingRowColors(true);
    connect(m_table, &QTableWidget::cellClicked, this, &PluginBrowserWidget::onPluginToggled);
    layout->addWidget(m_table);
    auto* infoLabel = new QLabel("Click a row to toggle plugin enable/disable. Plugins are loaded from the 'plugins/' directory.");
    infoLabel->setStyleSheet("color: #585b70; padding: 4px;");
    layout->addWidget(infoLabel);
}
void PluginBrowserWidget::refreshList() {
    auto* pm = dynamic_cast<Plugins::PluginManager*>(
        Core::FluxCore::instance().moduleManager().getModule("PluginManager"));
    if(!pm) {
        m_countLabel->setText("Plugins: 0 (PluginManager not available)");
        return;
    }
    m_countLabel->setText(QString("Plugins: %1").arg(pm->pluginCount()));
    m_table->setRowCount(0);
    m_table->setRowCount(pm->pluginCount());
    auto plugins = pm->plugins();
    for(int i = 0; i < static_cast<int>(plugins.size()); ++i) {
        auto& p = plugins[i];
        m_table->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(p.info.name)));
        m_table->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(p.info.version)));
        m_table->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(p.info.author)));
        m_table->setItem(i, 3, new QTableWidgetItem(p.instance ? "Loaded" : "Error"));
        auto* fileItem = new QTableWidgetItem(QString::fromStdString(p.filePath));
        fileItem->setToolTip(QString::fromStdString(p.filePath));
        m_table->setItem(i, 4, fileItem);
    }
}
void PluginBrowserWidget::onPluginToggled(int row, int col) {
    Q_UNUSED(col);
    auto* pm = dynamic_cast<Plugins::PluginManager*>(
        Core::FluxCore::instance().moduleManager().getModule("PluginManager"));
    if(!pm || row < 0 || row >= pm->pluginCount()) return;
    auto plugins = pm->plugins();
    if(row >= static_cast<int>(plugins.size())) return;
    auto& p = plugins[row];
    QMessageBox::information(this, "Plugin Info",
        QString("Name: %1\nVersion: %2\nAuthor: %3\n\n%4")
            .arg(QString::fromStdString(p.info.name))
            .arg(QString::fromStdString(p.info.version))
            .arg(QString::fromStdString(p.info.author))
            .arg(QString::fromStdString(p.info.description)));
}
} // namespace RAMFlux::UI
