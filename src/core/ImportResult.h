#pragma once

#include <QString>

#include <memory>

namespace rcv {

struct Document;
using DocumentPtr = std::shared_ptr<const Document>;

enum class ImportError {
    None,
    UnsupportedFormat,
    InvalidInput,
    MissingReference,
    UnitUnknown,
    EmptyModel,
    UnsupportedGeometry,
    ResourceLimit,
    Cancelled,
    ConversionFailed,
    DisplayFailed,
    UnsafeBoundary
};

struct ImportResult {
    DocumentPtr document;
    QString error;
    bool cancelled = false;
    ImportError code = ImportError::None;
};

} // namespace rcv
