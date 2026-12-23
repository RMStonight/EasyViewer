#pragma once

#include "core/ImportBudget.h"
#include "core/OpenQueue.h"

#include <QStringList>
#include <optional>

class QFileInfo;

namespace rcv {
class MainWindow;

// All model windows in the application share this one serial import queue.
// Each top-level widget owns its own view, measurement session and UI state.
class ModelWindows final : public QObject {
public:
    ModelWindows(OpenQueue::Loader loader, MemoryReader memory);
    void attach(MainWindow* window);
    void detach(MainWindow* window);
    void enqueue(const QStringList& paths);
    void replace(MainWindow* window, const QString& path,
                 std::optional<double> xtMmPerUnit = std::nullopt);
    bool busy() const { return current_.has_value() || !pending_.isEmpty(); }
    void cancel();
    bool isSource(const QFileInfo& target) const;

private:
    struct Request {
        QString path;
        MainWindow* replace = nullptr; // Removed by detach before destruction.
        std::optional<double> xtMmPerUnit = std::nullopt;
    };
    OpenQueue queue_;
    MemoryReader memory_;
    QList<MainWindow*> windows_;
    QList<Request> pending_;
    std::optional<Request> current_;
    QStringList errors_;
    bool cancelling_ = false;

    MainWindow* front() const;
    void advance();
    void publish(DocumentPtr document);
    void fail(const QString& message);
    void finish();
    void notify(const QString& stage = {});
};
}
