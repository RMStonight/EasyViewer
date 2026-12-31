#pragma once

#include "cad/StepImport.h"

namespace rcv {

ImportResult importSldprt(const QString& path, quint64 generation,
                          const std::function<bool()>& cancelled = {},
                          const std::function<void(QString)>& progress = {},
                          ImportPolicy* policy = nullptr);

ImportResult indexSldprt(const QString& path, const Document& base, ImportPolicy& policy);

} // namespace rcv
