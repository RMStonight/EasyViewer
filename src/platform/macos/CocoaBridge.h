#pragma once
#include <Aspect_Window.hxx>
#include <QSize>
#include <QtGui/qwindowdefs.h>

namespace rcv {
Handle(Aspect_Window) wrapView(WId id);
QSize backingSize(WId id);
}
