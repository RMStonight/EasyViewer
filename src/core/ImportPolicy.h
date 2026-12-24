#pragma once
#include "core/ImportBudget.h"
#include <atomic>
#include <mutex>
#include <thread>

namespace rcv {
struct StepProfile {
    quint64 records = 0, faces = 0, splines = 0;
    quint64 forecast(qint64 bytes) const;
};
class ImportPolicy {
public:
    using Stop = std::function<bool()>;
    using Report = std::function<void(QString)>;
    ImportPolicy(MemoryReader, std::function<Pressure()>, Stop, Report);
    ~ImportPolicy();
    bool admit(const QString& path, bool needsProfile);
    bool checkpoint(QString stage, quint64 extra);
    // Only the already admitted, serial STEP -> XDE call can finish under
    // a mild warning. Never start a new reader, mesh batch or display this way.
    void setTransferring(bool active);
    bool limitedTransfer() const { return wasLimited_; }
    // Called only by the serial worker, including safe OCCT progress points.
    bool pauseIfNeeded();
    bool stopped() const { return failed_.load(); }
    bool stopRequested() const { return stopped() || cancel_(); }
    QString error() const;
    quint64 room() const { return room_.load(); }
    void beginDefinition() { bytesPerFace_ = defaultMeshBytesPerFace; }
    int batchTarget() const;
    quint64 meshEstimate(int faces) const;
    void observeBatch(int faces, quint64 triangles, quint64 extra);
    int threadLimit(StepOperation, int faces, int cpus, int ceiling);
    qint64 preflightNs = 0, waitedMs = 0;
private:
    MemoryReader memory_;
    std::function<Pressure()> pressure_;
    Stop cancel_;
    Report report_;
    QString stage_;
    std::atomic<bool> failed_{false}, warning_{false}, paused_{false};
    std::atomic<quint64> room_{0};
    quint64 bytesPerFace_ = defaultMeshBytesPerFace;
    quint64 bound_ = 0; // Fixed before the sampler starts.
    std::mutex sampling_;
    struct Reading { quint64 cap, room; Pressure level; bool canFinish; };
    Reading sample();
    bool transferring_ = false, wasLimited_ = false;
    quint64 warningCap_ = 0;
    std::atomic<bool> finishing_{false};
    std::atomic<bool> throttle_{false};
    int recoveryBatches_ = 0;
    std::jthread watch_;
};
}
