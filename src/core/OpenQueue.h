#pragma once

#include "core/ImportResult.h"

#include <QObject>
#include <QThreadPool>

#include <atomic>
#include <functional>
#include <optional>

namespace rcv {

// Call from the owning (UI) thread. Loader and follow-up work run serially.
// Its cancellation/progress callbacks are valid for the duration of the call.
class OpenQueue final : public QObject {
    Q_OBJECT

public:
    using Loader = std::function<ImportResult(const QString&, quint64,
                                              const std::function<bool()>&,
                                              const std::function<void(QString)>&)>;

    explicit OpenQueue(Loader loader, QObject* parent = nullptr);
    ~OpenQueue() override;

    // A per-request reader captures options such as a confirmed STL unit.
    quint64 open(const QString& path, Loader reader = {}); // Returns 0 after shutdown.
    // Low priority enrichment of a published document. Its owner supplies
    // independent cancellation and must discard obsolete completions.
    void refine(std::function<ImportResult()> compute, std::function<void(ImportResult)> deliver);
    void cancel();
    void shutdown();
    ImportError lastError() const { return lastError_; }
    bool busy() const { return busy_; }

Q_SIGNALS:
    void progress(QString text);
    void ready(rcv::DocumentPtr document);
    void failed(QString error);
    void busyChanged(bool busy);
    void settled(); // Emitted after publication, failure or acknowledged cancellation.

private:
    struct Request {
        QString path;
        quint64 id;
        Loader reader;
    };

    void start(Request request);
    void finish(quint64 id, ImportResult result);

    ImportError lastError_ = ImportError::None;
    Loader loader_;
    QThreadPool worker_;
    std::atomic<quint64> generation_{0};
    std::optional<Request> pending_;
    bool busy_ = false;
    bool closed_ = false;
};

} // namespace rcv
