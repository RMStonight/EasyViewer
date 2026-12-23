#pragma once

#include <QString>

namespace rcv {

struct Document;

// Export the imported snapshot, including hidden parts, independently of the
// current view. A partial import stays marked as such in asset.extras.
// Set overwrite only after user confirmation. Empty result on success.
[[nodiscard]] QString exportGlb(const Document& doc, const QString& path, bool overwrite);

} // namespace rcv
