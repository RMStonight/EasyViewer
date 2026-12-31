#include "core/OpenQueue.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QSemaphore>
#include <QStringList>
#include <QThread>
#include <QTimer>

#include <atomic>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

// Standalone rcv_core test. No CAD or GUI library is linked.
namespace rcv {
struct Document {
    quint64 generation;
};
} // namespace rcv

namespace {

using namespace rcv;

void check(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}

void waitForIdle(OpenQueue& queue) {
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&queue, &OpenQueue::busyChanged, &loop, [&](bool busy) {
        if (!busy)
            loop.quit();
    });
    timeout.start(5000);
    while (queue.busy() && timeout.isActive())
        loop.exec();
    check(!queue.busy(), "worker did not become idle");
}

void testTransactions() {
    QSemaphore entered, resume;
    const auto* owner = QThread::currentThread();
    std::atomic<int> obsoleteCalls{0}, cancelledCalls{0};
    std::atomic<bool> loadedOnOwner{false}, gateTimedOut{false};

    OpenQueue queue([&](const QString& path, quint64 id, const auto& cancelled,
                        const auto& report) -> ImportResult {
        if (QThread::currentThread() == owner)
            loadedOnOwner = true;
        report(path);
        if (path == "slow") {
            entered.release();
            if (!resume.tryAcquire(1, 5000))
                gateTimedOut = true;
            if (cancelled())
                ++cancelledCalls;
            report("late progress");
            // Simulate a reader which cannot stop and still returns success.
        } else if (path == "obsolete") {
            ++obsoleteCalls;
        } else if (path == "fail") {
            return {{}, "invalid input", false, ImportError::InvalidInput};
        } else if (path == "throw") {
            throw std::runtime_error("private details");
        }
        return {std::make_shared<Document>(id), {}};
    });

    QList<bool> transitions;
    QStringList stages, errors;
    QList<quint64> accepted;
    bool wrongThread = false;
    const auto checkThread = [&] {
        if (QThread::currentThread() != owner)
            wrongThread = true;
    };
    QObject::connect(&queue, &OpenQueue::busyChanged, [&](bool busy) {
        checkThread();
        transitions.append(busy);
    });
    QObject::connect(&queue, &OpenQueue::progress, [&](const QString& text) {
        checkThread();
        stages.append(text);
    });
    QObject::connect(&queue, &OpenQueue::ready, [&](const DocumentPtr& doc) {
        checkThread();
        accepted.append(doc->generation);
    });
    QObject::connect(&queue, &OpenQueue::failed, [&](const QString& error) {
        checkThread();
        errors.append(error);
    });

    const auto first = queue.open("slow");
    check(entered.tryAcquire(1, 5000), "slow task never started");
    const auto skipped = queue.open("obsolete");
    const auto last = queue.open("last");
    check(first > 0 && first < skipped && skipped < last, "request ID order");
    resume.release();
    waitForIdle(queue);
    check(accepted == QList<quint64>{last} && stages == QStringList{"last"},
          "stale result or progress escaped");
    check(transitions == QList<bool>{true, false}, "busy flicker during supersession");

    queue.open("slow");
    check(entered.tryAcquire(1, 5000), "second slow task never started");
    queue.open("obsolete");
    queue.cancel();
    check(queue.busy(), "worker is still reading");
    resume.release();
    waitForIdle(queue);
    check(!gateTimedOut && cancelledCalls == 2 && obsoleteCalls == 0,
          "cancellation token or pending request coalescing");
    check(stages.size() == 2 && !stages.back().isEmpty() && !stages.contains("late progress"),
          "expected cancellation indicator while awaiting worker");
    check(errors.isEmpty() && accepted == QList<quint64>{last}, "cancel modified document");

    queue.open("fail");
    waitForIdle(queue);
    queue.open("throw");
    waitForIdle(queue);
    check(errors.size() == 2 && errors.front() == "invalid input"
          && !errors.back().isEmpty() && !errors.back().contains("private details"),
          "failure or exception diagnostic");
    check(accepted == QList<quint64>{last}, "failure replaced current document");

    // A slot may synchronously open another file just before publication.
    quint64 replacement = 0;
    QObject::connect(&queue, &OpenQueue::busyChanged, [&](bool busy) {
        if (!busy && !replacement)
            replacement = queue.open("replacement");
    });
    queue.open("superseded");
    waitForIdle(queue);
    check(replacement > last && accepted == QList<quint64>{last, replacement},
          "reentrant request was overwritten");
    check(!wrongThread && !loadedOnOwner, "incorrect callback or loader thread");
}

void testRefinement() {
    const auto* owner = QThread::currentThread();
    QSemaphore entered, resume;
    std::atomic_bool inWorker{false}, overlap{false};
    OpenQueue queue([&](const QString&, quint64 id, const auto&, const auto&) -> ImportResult {
        overlap = inWorker.load();
        return {std::make_shared<Document>(id),{}};
    });
    int delivered = 0;
    bool valid = false;
    queue.refine([&] {
        inWorker = QThread::currentThread() != owner;
        entered.release();
        const bool ok = resume.tryAcquire(1,5000) && inWorker;
        inWorker = false;
        return ImportResult{ok ? std::make_shared<Document>(17) : nullptr,{}};
    },[&](ImportResult result) {
        valid = QThread::currentThread() == owner && result.document && result.document->generation == 17;
        ++delivered;
    });
    check(entered.tryAcquire(1,5000) && !queue.busy(),"refinement blocked published model");
    queue.open("next");
    resume.release();
    waitForIdle(queue);
    check(!overlap && valid && delivered==1,"refinement thread or publication");
    queue.refine([]() -> ImportResult { throw std::runtime_error("private details"); },
                 [&](ImportResult){ ++delivered; });
    queue.shutdown();
    queue.refine([] { return ImportResult{}; },[&](ImportResult){ ++delivered; });
    QCoreApplication::processEvents();
    check(delivered==1,"late refinement survived shutdown");
}

void testShutdown(bool explicitShutdown) {
    QSemaphore entered;
    std::atomic<bool> stopped{false};
    int deliveries = 0;
    {
        OpenQueue queue([&](const QString&, quint64 id, const auto& cancelled,
                            const auto& report) -> ImportResult {
            report("queued");
            entered.release();
            const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (!cancelled() && std::chrono::steady_clock::now() < limit)
                std::this_thread::yield();
            stopped = cancelled();
            return {std::make_shared<Document>(id), {}};
        });
        QObject::connect(&queue, &OpenQueue::ready, [&] { ++deliveries; });
        QObject::connect(&queue, &OpenQueue::progress, [&] { ++deliveries; });
        QObject::connect(&queue, &OpenQueue::failed, [&] { ++deliveries; });
        queue.open("in flight");
        check(entered.tryAcquire(1, 5000), "shutdown task never started");
        if (explicitShutdown) {
            queue.shutdown();
            check(stopped && !queue.busy() && !queue.open("rejected"), "shutdown not final");
            QCoreApplication::processEvents();
        }
    }
    QCoreApplication::processEvents();
    check(stopped && deliveries == 0, "worker or callbacks survived shutdown");
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        testTransactions();
        testRefinement();
        testShutdown(true);
        testShutdown(false);
        std::cout << "Passed serial loads, cancellation, late results, failure, shutdown\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
