#pragma once
#include <Aspect_Window.hxx>
#include <QSize>
#include <QtGui/qwindowdefs.h>
#include <memory>

namespace rcv {
// GUI thread only. Qt retains the native window. OCCT renders and picks in
// backing pixels, and PixelMap converts between these and Qt coordinates.
Handle(Aspect_Window) wrapView(WId id);
QSize backingSize(WId id);
#ifdef Q_OS_MACOS
class ImportActivity;
std::shared_ptr<ImportActivity> beginStepActivity();
#endif
}
