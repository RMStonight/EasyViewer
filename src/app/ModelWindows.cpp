#include "app/ModelWindows.h"
#include "core/LocalPath.h"
#include "app/MainWindow.h"
#include "app/MeasurePanel.h"
#include "cad/Import.h"
#include "cad/OtherImport.h"
#include "cad/XtImport.h"
#include "view/Viewport.h"

#include <QApplication>
#include <QFileInfo>
#include <QInputDialog>
#include <QMenu>
#include <QScopedValueRollback>
#include <QScreen>
#include <QSet>
#include <QStatusBar>
#include <QTimer>
#include <array>
#include <utility>

namespace rcv {
namespace {
OpenQueue::Loader checked(OpenQueue::Loader load, MemoryReader memory) {
    return [load = std::move(load), memory = std::move(memory)](
               const QString& path, quint64 id, const auto& stop, const auto& report) -> ImportResult {
        const QFileInfo file(path);
        if (!isLocalPath(path) || !file.isFile() || !file.isReadable())
            return {{}, "无法读取文件，请检查本地路径与权限。", false, ImportError::InvalidInput};
        const auto error = checkImportBudget(memory(), file.suffix(), file.size());
        if (!error.isEmpty()) return {{}, error, false, ImportError::ResourceLimit};
        if (stop()) return {{}, {}, true, ImportError::Cancelled};
        auto result = load(path, id, stop, report);
        if (result.document && !stop()) {
            const auto& doc = *result.document;
            const auto reason = checkDisplayBudget(memory(), doc.displayTriangleCount,
                                                   doc.displayFaceCount, doc.nodes.size());
            if (!reason.isEmpty()) return {{}, reason, false, ImportError::ResourceLimit};
        }
        return result;
    };
}
}

ModelWindows::ModelWindows(OpenQueue::Loader loader, MemoryReader memory)
    : queue_(checked(loader ? std::move(loader) : OpenQueue::Loader(SessionImporter{}), memory)),
      memory_(std::move(memory)) {
    connect(&queue_, &OpenQueue::progress, this, &ModelWindows::notify);
    connect(&queue_, &OpenQueue::ready, this, &ModelWindows::publish);
    connect(&queue_, &OpenQueue::failed, this, &ModelWindows::fail);
    connect(&queue_, &OpenQueue::settled, this, &ModelWindows::finish);
}

MainWindow* ModelWindows::front() const {
    auto* active = qobject_cast<MainWindow*>(QApplication::activeWindow());
    if (windows_.contains(active)) return active;
    return windows_.isEmpty() ? nullptr : windows_.last();
}

void ModelWindows::attach(MainWindow* window) {
    // Cocoa omits empty top-level menus, so populate before the first show.
    // Each window owns one action shared across all native menu bars.
    for (auto* other : std::as_const(windows_)) {
        other->windowMenu_->addAction(window->showWindow_);
        window->windowMenu_->addAction(other->showWindow_);
    }
    window->windowMenu_->addAction(window->showWindow_);
    windows_.append(window);
    connect(window->windowMenu_, &QMenu::aboutToShow, this, [this, window] {
        for (auto* model : std::as_const(windows_))
            model->showWindow_->setChecked(model == window);
    });
}

void ModelWindows::detach(MainWindow* window) {
    if (!windows_.removeOne(window)) return;
    for (auto* other : std::as_const(windows_))
        other->windowMenu_->removeAction(window->showWindow_);
    pending_.removeIf([window](const auto& request) { return request.replace == window; });
    if (current_ && current_->replace == window) {
        current_->replace = nullptr;
        cancelling_ = true;
        queue_.cancel();
    }
    if (windows_.isEmpty()) {
        pending_.clear();
        current_.reset();
        queue_.shutdown();
    }
}

bool ModelWindows::isSource(const QFileInfo& target) const {
    for (const auto* window : windows_)
        if (!window->sourcePath_.isEmpty() && QFileInfo(window->sourcePath_) == target) return true;
    if (current_ && QFileInfo(current_->path) == target) return true;
    for (const auto& request : pending_)
        if (QFileInfo(request.path) == target) return true;
    return false;
}

void ModelWindows::enqueue(const QStringList& paths) {
    if (windows_.isEmpty()) return;
    QSet<QString> requested;
    if (current_ && !cancelling_) requested.insert(current_->path);
    for (const auto& request : std::as_const(pending_)) requested.insert(request.path);
    for (const auto& path : paths) {
        if (path.isEmpty() || requested.contains(path)) continue;
        requested.insert(path);
        pending_.append({path});
    }
    advance();
}

void ModelWindows::replace(MainWindow* window, const QString& path, std::optional<double> xtMmPerUnit) {
    if (path.isEmpty() || !windows_.contains(window)) return;
    // Only supersede a reload targeted at the very same window. Ordinary
    // opens (including separate Finder events) always remain in FIFO order.
    pending_.removeIf([window](const auto& request) { return request.replace == window; });
    pending_.append({path, window, xtMmPerUnit});
    if (current_ && current_->replace == window) {
        cancelling_ = true;
        queue_.cancel();
    }
    advance();
}

void ModelWindows::advance() {
    if (current_ || pending_.isEmpty() || windows_.isEmpty()) return;
    current_ = pending_.takeFirst();
    const auto file = QFileInfo(current_->path);
    OpenQueue::Loader reader;
    if (current_->xtMmPerUnit && file.suffix().compare("x_t", Qt::CaseInsensitive) == 0) {
        // Reload the original bytes. A scale choice belongs to this request alone.
        reader = checked([factor = *current_->xtMmPerUnit](const QString& path, quint64 id,
                                                        const auto& stop, const auto& step) {
            return importXt(path,id,factor,stop,step);
        }, memory_);
    } else if (file.suffix().compare("stl", Qt::CaseInsensitive) == 0) {
        auto* owner = current_->replace ? current_->replace : front();
        const QScopedValueRollback guard(owner->prompting_, true);
        QInputDialog units(owner);
        units.setObjectName("stlUnits");
        units.setWindowTitle(tr("确认 STL 单位"));
        units.setLabelText(tr("<p>“%1” 不记录单位。请选择原文件使用的单位。</p>")
                               .arg(file.fileName().toHtmlEscaped()));
        units.setComboBoxItems({tr("毫米 (mm)"),tr("英寸 (in)"),tr("米 (m)")});
        units.setComboBoxEditable(false);
        const bool accepted = units.exec() == QDialog::Accepted;
        const int index = units.comboBoxItems().indexOf(units.textValue());
        if (!accepted || index < 0 || cancelling_) {
            errors_.append(tr("%1 已取消打开。").arg(file.fileName()));
            finish();
            return;
        }
        const double factor = std::array{1.,25.4,1000.}.at(index);
        reader = checked([factor](const QString& path, quint64 id, const auto& stop, const auto& step) {
            return importStl(path,id,factor,stop,step);
        }, memory_);
    }
    notify(tr("正在检查内存…"));
    queue_.open(current_->path, std::move(reader));
}

void ModelWindows::notify(const QString& stage) {
    QString message;
    if (current_) {
        message = QFileInfo(current_->path).fileName() + "    " + stage;
        if (!pending_.isEmpty()) message.prepend(tr("另有 %1 份等待    ").arg(pending_.size()));
    }
    for (auto* window : std::as_const(windows_))
        window->showLoadState(message, cancelling_);
}

void ModelWindows::cancel() {
    if (!busy()) return;
    cancelling_ = true;
    pending_.clear();
    if (!current_) return finish(); // The next file may still be waiting for its timer.
    queue_.cancel();
}

void ModelWindows::fail(const QString& message) {
    if (!current_) return;
    const auto reason = QFileInfo(current_->path).fileName() + "    " + message;
    errors_.append(reason);
    if (auto* owner = current_->replace ? current_->replace : front()) emit owner->openFailed(reason);
}

void ModelWindows::publish(DocumentPtr document) {
    if (!current_ || cancelling_ || windows_.isEmpty()) return;
    auto* owner = current_->replace ? current_->replace : front();
    if (current_->replace && !owner->measure_->pins().isEmpty() && !owner->confirmEndSession(false)) {
        cancelling_ = true;
        return;
    }
    // Keep the initial window if it still displays the untouched demo.
    const bool create = !current_->replace &&
        (owner->viewport()->document()->generation || !owner->measure_->pins().isEmpty());
    auto* target = owner;
    if (create) {
        target = new MainWindow(owner->windows_);
        target->setAttribute(Qt::WA_DeleteOnClose);
        const auto area = owner->screen()->availableGeometry();
        const auto size = owner->size().boundedTo(area.size() * .94);
        auto pos = owner->frameGeometry().topLeft() + QPoint(24,24);
        if (!area.contains(QRect(pos, size + QSize(0,32)))) pos = area.topLeft() + QPoint(12,12);
        target->resize(size);
        target->move(pos);
    }
    const QFileInfo file(current_->path);
    auto source = file.canonicalFilePath();
    if (source.isEmpty()) source = file.absoluteFilePath();
    if (!target->installDocument(std::move(document), source)) {
        if (create) delete target;
        fail(tr("模型无法显示，请检查原始几何。"));
        return;
    }
    if (create) target->show();
    if (target->isMinimized()) target->showNormal();
    target->raise();
    target->activateWindow();
    emit target->opened();
}

void ModelWindows::finish() {
    current_.reset();
    const bool cancelled = std::exchange(cancelling_, false);
    if (!pending_.isEmpty()) {
        // Return to the event loop between files so each new view can lay out
        // and submit its first frame before estimating the next file.
        QTimer::singleShot(0, this, &ModelWindows::advance);
        return;
    }
    notify();
    for (auto* window : std::as_const(windows_)) {
        window->showOpenErrors(errors_);
        if (cancelled) window->statusBar()->showMessage(tr("已取消打开，已打开的模型保留。"),5000);
    }
    errors_.clear();
}
}
