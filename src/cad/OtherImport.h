#pragma once

#include "cad/StepImport.h"

namespace rcv {

ImportResult importIges(const QString& path, quint64 generation,
                        const std::function<bool()>& cancelled = {},
                        const std::function<void(QString)>& progress = {});

// STL carries no units. The caller must supply the user's explicit choice.
ImportResult importStl(const QString& path, quint64 generation, double mmPerUnit,
                       const std::function<bool()>& cancelled = {},
                       const std::function<void(QString)>& progress = {});

} // namespace rcv
