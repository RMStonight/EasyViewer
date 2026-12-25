#pragma once

#include "cad/XtImport.h"
#include <QByteArray>
#include <utility>

namespace rcv {
class StepCache;
struct StepPreviewSink;
// X_T uses the metre convention. Call importXt to override it. STL needs an explicit unit.
ImportResult importModel(const QString& path, quint64 generation,
                         const std::function<bool()>& cancelled = {},
                         const std::function<void(QString)>& progress = {});

// One per serial open queue. The process-local snapshot never holds a closed
// model in memory. Disk persistence requires a separate, explicit store.
class SessionImporter {
public:
    explicit SessionImporter(qint64 minimumBytes = 16 * 1024 * 1024, std::shared_ptr<StepCache> disk = {})
        : minimumBytes_(minimumBytes), disk_(std::move(disk)) {}
    ImportResult operator()(const QString& path, quint64 generation,
                            const std::function<bool()>& cancelled = {},
                            const std::function<void(QString)>& progress = {});
    ImportResult read(const QString&, quint64, const std::function<bool()>&,
                      const std::function<void(QString)>&, ImportPolicy*, double xtMmPerUnit = XtDefaultMmPerUnit,
                      const StepPreviewSink* preview = nullptr);
private:
    qint64 minimumBytes_;
    std::shared_ptr<StepCache> disk_;
    QByteArray key_;
    quint64 cacheSession_ = 0;
    std::weak_ptr<const Document> cached_;
};
}
