#pragma once

#include <QImage>
#include <QString>

namespace rcv {

// frame already contains the physical viewport pixels. Set overwrite only
// after the user confirms replacing an existing file. Empty result on success.
[[nodiscard]] QString savePng(const QString& path, const QImage& frame, bool overwrite);

} // namespace rcv
