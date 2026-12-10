#include "modules/dashboard/water_loop_monitor_thread.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include <QMetaObject>
#include <QMutexLocker>

namespace panthera::modules {

WaterLoopPumpMode waterLoopPumpModeForLevel(double centimeters, WaterLoopPumpMode previousMode)
{
    if (!std::isfinite(centimeters) || centimeters < 0.0) {
        return WaterLoopPumpMode::Stopped;
    }
    // Keep correcting to the midpoint after crossing a trigger threshold.
    if (previousMode == WaterLoopPumpMode::SupplyOnly && centimeters < kWaterLoopTargetLevelCentimeters) {
        return WaterLoopPumpMode::SupplyOnly;
    }
    if (previousMode == WaterLoopPumpMode::ReturnOnly && centimeters > kWaterLoopTargetLevelCentimeters) {
        return WaterLoopPumpMode::ReturnOnly;
    }
    if (centimeters < kWaterLoopLowerLevelCentimeters) {
        return WaterLoopPumpMode::SupplyOnly;
    }
    if (centimeters > kWaterLoopUpperLevelCentimeters) {
        return WaterLoopPumpMode::ReturnOnly;
    }
    return WaterLoopPumpMode::Both;
}

double waterLoopFlowMlPerMinForMode(WaterLoopPumpMode mode)
{
    switch (mode) {
    case WaterLoopPumpMode::SupplyOnly:
    case WaterLoopPumpMode::ReturnOnly:
        return kWaterLoopAdjustmentFlowMlPerMin;
    case WaterLoopPumpMode::Both:
        return kWaterLoopCirculationFlowMlPerMin;
    case WaterLoopPumpMode::Stopped:
        break;
    }
    return 0.0;
}

QString waterLoopPumpModeText(WaterLoopPumpMode mode)
{
    switch (mode) {
    case WaterLoopPumpMode::SupplyOnly:
        return QStringLiteral("仅启动抽入水泵（03）");
    case WaterLoopPumpMode::Both:
        return QStringLiteral("同时启动抽入水泵（03）和抽回水泵（02）");
    case WaterLoopPumpMode::ReturnOnly:
        return QStringLiteral("仅启动抽回水泵（02）");
    case WaterLoopPumpMode::Stopped:
        break;
    }
    return QStringLiteral("两台水泵已停止");
}

bool issueWaterLoopPumpCommands(
    WaterLoopPumpMode mode,
    const std::function<bool(int, bool)>& issueCommand,
    const std::function<bool(double)>& setFlow)
{
    const bool supply = mode == WaterLoopPumpMode::SupplyOnly || mode == WaterLoopPumpMode::Both;
    const bool drain = mode == WaterLoopPumpMode::ReturnOnly || mode == WaterLoopPumpMode::Both;
    // Attempt both stop commands even when one fails, but do not start a pump
    // unless all required stops have succeeded.
    bool stopped = true;
    if (!supply) {
        stopped = issueCommand(0, false);
    }
    if (!drain) {
        stopped = issueCommand(1, false) && stopped;
    }
    if (!stopped) {
        return false;
    }
    if ((supply || drain) && !setFlow(waterLoopFlowMlPerMinForMode(mode))) {
        return false;
    }
    if (drain && !issueCommand(1, true)) {
        return false;
    }
    return !supply || issueCommand(0, true);
}

WaterLoopMonitorThread::WaterLoopMonitorThread(
    QObject* dispatchTarget,
    std::function<void()> pollCallback,
    int intervalMs)
    : m_dispatchTarget(dispatchTarget)
    , m_pollCallback(std::move(pollCallback))
    , m_intervalMs(std::max(1, intervalMs))
{
}

WaterLoopMonitorThread::~WaterLoopMonitorThread()
{
    stopMonitoring();
}

void WaterLoopMonitorThread::startMonitoring()
{
    QMutexLocker locker(&m_mutex);
    if (isRunning()) {
        return;
    }
    m_stopRequested = false;
    m_dispatchState = std::make_shared<DispatchState>();
    start();
}

void WaterLoopMonitorThread::stopMonitoring()
{
    {
        QMutexLocker locker(&m_mutex);
        m_stopRequested = true;
        if (m_dispatchState) {
            m_dispatchState->active = false;
        }
        m_waitCondition.wakeAll();
    }
    if (isRunning() && QThread::currentThread() != this) {
        wait();
    }
}

bool WaterLoopMonitorThread::isMonitoring() const
{
    QMutexLocker locker(&m_mutex);
    return isRunning() && !m_stopRequested;
}

void WaterLoopMonitorThread::run()
{
    QMutexLocker locker(&m_mutex);
    while (!m_stopRequested) {
        m_waitCondition.wait(&m_mutex, static_cast<unsigned long>(m_intervalMs));
        if (m_stopRequested) {
            break;
        }

        const QPointer<QObject> dispatchTarget = m_dispatchTarget;
        const std::function<void()> pollCallback = m_pollCallback;
        const auto dispatchState = m_dispatchState;
        locker.unlock();
        if (!dispatchTarget.isNull() && pollCallback && !dispatchState->pending.exchange(true)) {
            const bool queued = QMetaObject::invokeMethod(dispatchTarget.data(), [dispatchState, pollCallback]() {
                if (dispatchState->active) {
                    pollCallback();
                }
                dispatchState->pending = false;
            }, Qt::QueuedConnection);
            if (!queued) {
                dispatchState->pending = false;
            }
        }
        locker.relock();
    }
}

}  // namespace panthera::modules
