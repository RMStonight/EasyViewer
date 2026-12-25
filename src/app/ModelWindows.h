#pragma once

#include "core/ImportBudget.h"
#include "core/OpenQueue.h"

#include <QStringList>
#include <QPointer>
#include <QElapsedTimer>
#include <QTimer>
#include <optional>

class QFileInfo;

namespace rcv {
class MainWindow;
class StepCache;
class SessionImporter;
class StepCacheDialog;
class ImportActivity;
struct PreviewMailbox;

// All model windows in the application share this one serial import queue.
// Each top-level widget owns its own view, measurement session and UI state.
class ModelWindows final : public QObject {
public:
    ModelWindows(OpenQueue::Loader loader, MemoryReader memory, std::shared_ptr<StepCache> cache);
    bool hasCache() const { return bool(cache_); }
    void manageCache(MainWindow* owner);
    void attach(MainWindow* window);
    void detach(MainWindow* window);
    void enqueue(const QStringList& paths);
    void replace(MainWindow* window, const QString& path,
                 std::optional<double> xtMmPerUnit = std::nullopt);
    bool busy() const { return current_.has_value() || !pending_.isEmpty(); }
    void cancel();
    void prioritize(MainWindow* target, int node);
    bool isSource(const QFileInfo& target) const;

private:
    struct Request {
        QString path;
        MainWindow* replace = nullptr; // Removed by detach before destruction.
        std::optional<double> xtMmPerUnit = std::nullopt;
#ifdef Q_OS_MACOS
        std::shared_ptr<ImportActivity> activity = {};
#endif
    };
    std::shared_ptr<StepCache> cache_;
    QPointer<StepCacheDialog> cachePanel_;
    std::shared_ptr<SessionImporter> session_;
    OpenQueue queue_;
    MemoryReader memory_;
    QList<MainWindow*> windows_;
    QList<Request> pending_;
    std::optional<Request> current_;
    QElapsedTimer requestTime_;
    std::shared_ptr<PreviewMailbox> previews_;
    QPointer<MainWindow> previewTarget_;
    QTimer previewTimer_;
    quint64 generation_ = 0;
    bool temporary_ = false;
    MainWindow* createWindow(MainWindow* owner);
    void deliverPreview();
    void discardPreview();
    QStringList errors_;
    bool pendingDisplay_ = false;
    void awaitView(MainWindow*, DocumentPtr, bool create, int attempts);
    void install(MainWindow*, DocumentPtr, bool create);
    bool cancelling_ = false;

    MainWindow* front() const;
    void advance();
    void publish(DocumentPtr document);
    void fail(const QString& message, ImportError code = ImportError::DisplayFailed);
    void finish();
    void notify(const QString& stage = {});
};
}
