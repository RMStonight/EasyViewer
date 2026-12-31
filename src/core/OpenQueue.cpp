#include "core/OpenQueue.h"

#include <QPointer>
#include <QThread>

#include <utility>

namespace rcv {

OpenQueue::OpenQueue(Loader loader, QObject* parent)
    : QObject(parent), loader_(std::move(loader)) {
    worker_.setMaxThreadCount(1);
#ifdef Q_OS_MACOS
    // These are explicit, foreground user requests. Keep CAD transfer off
    // the UI thread while allowing the scheduler to use a performance core.
    worker_.setServiceLevel(QThread::QualityOfService::High);
#endif
}

OpenQueue::~OpenQueue() {
    shutdown();
}

quint64 OpenQueue::open(const QString& path, Loader reader) {
    Q_ASSERT(thread() == QThread::currentThread());
    if (closed_)
        return 0;

    const auto id = ++generation_;
    if (busy_) {
        pending_ = Request{path, id, std::move(reader)};
    } else {
        busy_ = true;
        start({path, id, std::move(reader)});
        Q_EMIT busyChanged(true);
    }
    return id;
}

void OpenQueue::refine(std::function<ImportResult()> compute, std::function<void(ImportResult)> deliver) {
    Q_ASSERT(thread() == QThread::currentThread());
    if (closed_) return;
    worker_.start([this, compute=std::move(compute),deliver=std::move(deliver)]() mutable {
        ImportResult result;
        try { result = compute(); }
        catch (...) { result.code = ImportError::ConversionFailed; }
        QMetaObject::invokeMethod(this,[this,deliver=std::move(deliver),result=std::move(result)]() mutable {
            if (!closed_) deliver(std::move(result));
        }, Qt::QueuedConnection);
    }, -1);
}

void OpenQueue::cancel() {
    Q_ASSERT(thread() == QThread::currentThread());
    if (!busy_ || closed_)
        return;
    ++generation_;
    pending_.reset();
    Q_EMIT progress(tr("取消中…"));
}

void OpenQueue::shutdown() {
    Q_ASSERT(thread() == QThread::currentThread());
    if (closed_)
        return;
    closed_ = true;
    ++generation_;
    pending_.reset();
    worker_.waitForDone();
    loader_ = {}; // Release any per-window import snapshot, even if the window is only closed.
    busy_ = false;
}

void OpenQueue::start(Request request) {
    worker_.start([this, request = std::move(request)] {
        const auto id = request.id;
        const auto cancelled = [this, id] { return generation_.load() != id; };
        const auto report = [this, id](QString text) {
            QMetaObject::invokeMethod(this, [this, id, text = std::move(text)] {
                if (id == generation_ && busy_)
                    Q_EMIT progress(text);
            }, Qt::QueuedConnection);
        };

        ImportResult result;
        try {
            if (!cancelled())
                result = (request.reader ? request.reader : loader_)(request.path, id, cancelled, report);
        } catch (...) {
            // Keep parser exceptions, including possible source paths, off the UI.
            result.code = ImportError::ConversionFailed;
            result.error = tr("读取时发生异常，请检查文件后重试。");
        }
        if (cancelled())
            result = {};
        QMetaObject::invokeMethod(this, [this, id, result = std::move(result)]() mutable {
            finish(id, std::move(result));
        }, Qt::QueuedConnection);
    });
}

void OpenQueue::finish(quint64 id, ImportResult result) {
    if (closed_)
        return;
    if (pending_) {
        Request next = std::move(*pending_);
        pending_.reset();
        start(std::move(next));
        return;
    }

    busy_ = false;
    // A synchronous slot can close the window or request another file.
    const QPointer<OpenQueue> guard(this);
    Q_EMIT busyChanged(false);
    if (!guard || closed_ || busy_) return;
    if (id == generation_ && !result.cancelled && result.code != ImportError::Cancelled) {
        lastError_ = result.code;
        if (lastError_==ImportError::None && (!result.document || !result.error.isEmpty()))
            lastError_=ImportError::ConversionFailed;
        if (result.document && result.error.isEmpty() && result.code == ImportError::None)
            Q_EMIT ready(std::move(result.document));
        else
            Q_EMIT failed(result.error.isEmpty() ? tr("无法打开该文件，请检查格式和内容。") : result.error);
    }
    if (guard && !closed_ && !busy_) Q_EMIT settled();
}

} // namespace rcv
