#pragma once
#include "cad/StepImport.h"

namespace rcv {
// Exchange convention, not a length unit inferred from model dimensions.
inline constexpr double XtDefaultMmPerUnit = 1000.;
ImportResult importXt(const QString& path, quint64 generation, double mmPerUnit,
                      const std::function<bool()>& cancelled = {},
                      const std::function<void(QString)>& progress = {});
}
