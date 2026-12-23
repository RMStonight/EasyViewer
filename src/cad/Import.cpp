#include "cad/Import.h"
#include "cad/GlbImport.h"
#include "cad/OtherImport.h"
#include "cad/XtImport.h"
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>

namespace rcv {
ImportResult importModel(const QString& path, quint64 generation,
                         const std::function<bool()>& cancelled,
                         const std::function<void(QString)>& progress) {
    const auto suffix = QFileInfo(path).suffix().toLower();
    if (suffix == "step" || suffix == "stp") return importStep(path,generation,cancelled,progress);
    if (suffix == "iges" || suffix == "igs") return importIges(path,generation,cancelled,progress);
    if (suffix == "glb") return importGlb(path,generation,cancelled,progress);
    if (suffix == "stl") return {{}, "请先选择 STL 的长度单位。", false, ImportError::UnitUnknown};
    if (suffix == "x_t") return importXt(path,generation,XtDefaultMmPerUnit,cancelled,progress);
    return {{}, "暂不支持此格式。请提供 STEP、X_T、IGES、STL 或自包含 GLB。", false,
            ImportError::UnsupportedFormat};
}

namespace {
QByteArray fingerprint(const QString& path, const std::function<bool()>& stop) {
    QFile input(path);
    if (!input.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray chunk(1024 * 1024, Qt::Uninitialized);
    while (!input.atEnd()) {
        if (stop && stop()) return {};
        const auto n = input.read(chunk.data(), chunk.size());
        if (n <= 0) return {};
        hash.addData(QByteArrayView(chunk.constData(), n));
    }
    return input.error() == QFile::NoError ? hash.result() : QByteArray{};
}
}

ImportResult SessionImporter::operator()(const QString& path, quint64 generation,
                                         const std::function<bool()>& cancelled,
                                         const std::function<void(QString)>& progress) {
    const QFileInfo info(path);
    const auto suffix = info.suffix().toLower();
    if ((suffix != "step" && suffix != "stp") || path.startsWith("//") || path.contains(QChar::Null)
        || !info.isFile() || info.size() < minimumBytes_)
        return importModel(path, generation, cancelled, progress);

    // Another large assembly supersedes the old cache. Avoid retaining a
    // very large model after switching documents on memory-constrained Macs.
    if (info.size() > 256 * 1024 * 1024) {
        cached_.reset();
        return importStep(path, generation, cancelled, progress);
    }
    QElapsedTimer timer;
    timer.start();
    if (progress) progress("正在核对 STEP 文件内容…");
    const auto digest = fingerprint(path, cancelled);
    if (cancelled && cancelled()) return {{}, {}, true, ImportError::Cancelled};
    if (auto previous = cached_.lock(); previous && !digest.isEmpty() && digest == digest_) {
        // Do not access or modify OCCT topology here. Only copy the immutable
        // snapshot handles and give the replacement a fresh selection identity.
        auto next = std::make_shared<Document>(*previous);
        cached_ = next;
        next->generation = generation;
        next->fileName = info.fileName();
        next->stepTimings = {};
        next->stepTimings.readNs = timer.nsecsElapsed();
        if (progress) progress("内容未改变，正在复用本次会话的几何…");
        return {std::move(next), {}};
    }
    cached_.reset();
    auto result = importStep(path, generation, cancelled, progress);
    // Confirm the parsed file was not replaced during a long conversion.
    if (result.document && !digest.isEmpty() && result.document->displayTriangleCount <= 8'000'000
        && fingerprint(path, cancelled) == digest) {
        digest_ = digest;
        cached_ = result.document;
    }
    if (cancelled && cancelled()) return {{}, {}, true, ImportError::Cancelled};
    return result;
}
}
