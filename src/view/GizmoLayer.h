#pragma once
#include "core/NavigationGizmo.h"
#include <Standard_Handle.hxx>
#include <QRectF>

class AIS_InteractiveContext;
namespace rcv {
class GizmoLayer {
public:
    void update(const Handle(AIS_InteractiveContext)&, const GizmoLayout&, PixelMap, double dpr,
                  int highlight, bool inside, bool capture);
    void clear(const Handle(AIS_InteractiveContext)&);
private:
    class Overlay;
    Handle(Overlay) overlay_;
};
}
