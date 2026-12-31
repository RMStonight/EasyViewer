#pragma once

#include "cad/SldprtTypes.h"

#include <QByteArrayView>

namespace rcv::sldprt {

// A sink owns each body once received, including empty groups. Keep the
// resulting document private until the trailing body directory also passes.
void readDisplay(QByteArrayView bytes, int version, const Context& ctx,
                 DisplayStats& stats, const BodySink& sink, bool collectFaces = false);

} // namespace rcv::sldprt
