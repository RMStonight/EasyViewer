#pragma once

#include "cad/StepImport.h"
#include <QByteArray>

namespace rcv {
// X_T uses the metre convention. Call importXt to override it. STL needs an explicit unit.
ImportResult importModel(const QString& path, quint64 generation,
                         const std::function<bool()>& cancelled = {},
                         const std::function<void(QString)>& progress = {});

// One per serial open queue. Keep at most one immutable large STEP snapshot
// while a window still owns it. Never hold a closed model in the cache.
class SessionImporter {
public:
    explicit SessionImporter(qint64 minimumBytes = 16 * 1024 * 1024) : minimumBytes_(minimumBytes) {}
    ImportResult operator()(const QString& path, quint64 generation,
                            const std::function<bool()>& cancelled = {},
                            const std::function<void(QString)>& progress = {});
private:
    qint64 minimumBytes_;
    QByteArray digest_;
    std::weak_ptr<const Document> cached_;
};
}
