#pragma once
#include <Aspect_Window.hxx>
#include <QSize>
#include <QtGui/qwindowdefs.h>

namespace rcv {
// GUI thread only. Qt retains the native window. OCCT renders and picks in
// backing pixels, and PixelMap converts between these and Qt coordinates.
Handle(Aspect_Window) wrapView(WId id);
QSize backingSize(WId id);
}
