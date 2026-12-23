#pragma once

#include "cad/StepImport.h"

namespace rcv {

ImportResult importGlb(const QString& path, quint64 generation,
                       const std::function<bool()>& cancelled = {},
                       const std::function<void(QString)>& progress = {});

} // namespace rcv
