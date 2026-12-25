#pragma once

#include "cad/StepPreview.h"
#include <QMap>

class STEPControl_Reader;

namespace rcv {
// Worker only, after unit and external-reference checks. No transfer or I/O.
// A null result means continue with the ordinary import.
StepPreviewPtr stepOutline(const STEPControl_Reader& reader, const QMap<int, double>& contextToMm,
                           quint64 generation, const std::function<bool()>& cancelled = {});
}
