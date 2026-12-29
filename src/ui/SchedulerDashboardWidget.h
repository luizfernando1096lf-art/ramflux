#pragma once
#include <QWidget>
#include <QLabel>
#include <QCheckBox>
#include <QTimer>

namespace RAMFlux::UI {

class SchedulerDashboardWidget : public QWidget {
    Q_OBJECT
public:
    explicit SchedulerDashboardWidget(QWidget* parent = nullptr);
private slots:
    void refresh();
private:
    void setupUI();
    QLabel* m_mlScore;
    QLabel* m_mlConf;
    QLabel* m_mlSamples;
    QCheckBox* m_cpuEnable;
    QLabel* m_cpuPct;
    QLabel* m_cpuThresh;
    QLabel* m_cpuCount;
    QCheckBox* m_suspendEnable;
    QLabel* m_suspendThresh;
    QLabel* m_suspendCount;
    QLabel* m_suspendTotal;
    QCheckBox* m_netEnable;
    QLabel* m_netCount;
    QTimer* m_timer;
};

} // namespace RAMFlux::UI
