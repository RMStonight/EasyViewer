#pragma once

#include "cad/SldprtTypes.h"

namespace rcv::sldprt {

Payload readContainer(const QString& path, const Context& ctx);
// Repeat the content check just before publishing, even if display has been released.
void verifySource(const QString& path, const Payload& src, const Context& ctx);

// The background index and the K0 diagnostic share this second read.
// The display importer does not decompress geometry or history.
struct GeometryStreams {
    QByteArray localBodies, partition, ghost, configManager, modelStamps;
    bool sameModelHeader = false;
    int layoutVersion = 11000;
    QByteArray displayStamp;
};
GeometryStreams readGeometryStreams(const QString& path, const Payload& src, const Context& ctx);

} // namespace rcv::sldprt
