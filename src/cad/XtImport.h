#pragma once
#include "cad/StepImport.h"

namespace rcv {
// Exchange convention, not a length unit inferred from model dimensions.
inline constexpr double XtDefaultMmPerUnit = 1000.;
inline constexpr qint64 guardedXtBytes = 16ll << 20;
inline QString xtSourceUnit(double mmPerUnit) {
    if (mmPerUnit == XtDefaultMmPerUnit) return QStringLiteral("m");
    if (mmPerUnit == 1.) return QStringLiteral("mm");
    if (mmPerUnit == 25.4) return QStringLiteral("inch");
    return {};
}
ImportResult importXt(const QString& path, quint64 generation, double mmPerUnit,
                      const std::function<bool()>& cancelled = {},
                      const std::function<void(QString)>& progress = {});
}
