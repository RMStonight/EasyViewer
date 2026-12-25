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
    // Start monitoring before fingerprinting. Only charge source parsing
    // after session and disk lookup have both missed.
    bool begin();
    bool admitSource(const QString& path, bool forceProfile = false);
    bool admit(const QString& path, bool forceProfile) { return begin() && admitSource(path, forceProfile); }
    bool checkpoint(QString stage, quint64 extra);
    // On Windows only an already admitted serial transfer may finish under warning.
    void setTransferring(bool active);
    bool limitedTransfer() const { return wasLimited_; }
    bool reduced() const { return reduced_; }
    bool allowPreview() const { return !warning_ && !failed_; }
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
    quint64 sourceEstimate = 0;
private:
    MemoryReader memory_;
    std::function<Pressure()> pressure_;
    Stop cancel_;
    Report report_;
    QString stage_;
    QString detail_;
    quint64 requested_ = 0;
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
    std::atomic<bool> reduced_{false};
    std::atomic<bool> throttle_{false};
    int recoveryLimit_ = 0;
    std::jthread watch_;
};
}
