#pragma once

#include <functional>
#include <atomic>
#include <memory>

#include <QMutex>
#include <QPointer>
#include <QString>
#include <QThread>
#include <QWaitCondition>

namespace panthera::modules {

inline constexpr double kWaterLoopLowerLevelCentimeters = 12.0;
inline constexpr double kWaterLoopUpperLevelCentimeters = 14.0;
inline constexpr double kWaterLoopTargetLevelCentimeters = 13.0;
inline constexpr double kWaterLoopAdjustmentFlowMlPerMin = 400.0;
inline constexpr double kWaterLoopCirculationFlowMlPerMin = 100.0;
inline constexpr int kWaterLoopMonitorIntervalMs = 1000;

enum class WaterLoopPumpMode {
    Stopped,
    SupplyOnly,
    Both,
    ReturnOnly
};

[[nodiscard]] WaterLoopPumpMode waterLoopPumpModeForLevel(
    double centimeters,
    WaterLoopPumpMode previousMode = WaterLoopPumpMode::Stopped);
[[nodiscard]] double waterLoopFlowMlPerMinForMode(WaterLoopPumpMode mode);
[[nodiscard]] QString waterLoopPumpModeText(WaterLoopPumpMode mode);
// Pump index 0 is supply (03), index 1 is return (02). Stop unwanted pumps,
// set the level-dependent flow, then start required pumps. Abort on failure.
[[nodiscard]] bool issueWaterLoopPumpCommands(
    WaterLoopPumpMode mode,
    const std::function<bool(int pumpIndex, bool run)>& issueCommand,
    const std::function<bool(double flowMlPerMin)>& setFlow);

// The worker owns only the periodic wait. The callback is queued to the
// receiver's thread so all COM3 access remains serialized with the existing
// Modbus clients.
class WaterLoopMonitorThread final : public QThread {
public:
    WaterLoopMonitorThread(
        QObject* dispatchTarget,
        std::function<void()> pollCallback,
        int intervalMs = kWaterLoopMonitorIntervalMs);
    ~WaterLoopMonitorThread() override;

    void startMonitoring();
    void stopMonitoring();
    [[nodiscard]] bool isMonitoring() const;

protected:
    void run() override;

private:
    struct DispatchState {
        std::atomic_bool active {true};
        std::atomic_bool pending {false};
    };

    QPointer<QObject> m_dispatchTarget;
    std::function<void()> m_pollCallback;
    int m_intervalMs {kWaterLoopMonitorIntervalMs};
    mutable QMutex m_mutex;
    QWaitCondition m_waitCondition;
    bool m_stopRequested {true};
    std::shared_ptr<DispatchState> m_dispatchState;
};

}  // namespace panthera::modules
