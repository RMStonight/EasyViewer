#pragma once

#include "cad/Pinned.h"
#include "cad/Construction.h"
#include <Quantity_Color.hxx>
#include <Standard_Handle.hxx>
#include <array>
#include <QRectF>
#include <optional>

class AIS_InteractiveContext;

namespace rcv {

// Shared by the view trihedron and the projected dimension lines.
inline const std::array<Quantity_Color, 3> axisColors{{
    {.90, .19, .14, Quantity_TOC_sRGB},
    {.06, .62, .29, Quantity_TOC_sRGB},
    {.11, .38, .97, Quantity_TOC_sRGB}
}};
inline const std::array<Quantity_Color, 2> inputColors{{
    {.05, .34, .81, Quantity_TOC_sRGB},
    {.86, .26, .06, Quantity_TOC_sRGB}
}};
struct InputAnchor {
    gp_Pnt point;
    SnapKind kind = SnapKind::Original;
    QString detail{};
};
using InputAnchors = std::array<std::optional<InputAnchor>, 2>;

struct GuideMarker {
    GuideFrame frame;
    SnapKind kind;
    int id;
    int input = -1;
};

struct SnapMarkers {
    std::optional<InputAnchor> hover;
    QVector<InputAnchor> selected;
    QVector<GuideMarker> guides;
};

// One overlay per viewport. Reproject immediately before Redraw and ToPixMap.
class PinLayer {
public:
    PinLayer();
    // The fallback OCCT trihedron draws text too. Both consumers run on the GUI thread.
    static void waitForFonts();
    void update(const Handle(AIS_InteractiveContext)& ctx, const QVector<Pinned>& pins,
                const InputAnchors& inputs, const SnapMarkers& markers, bool staticAxis = true);
    void clear(const Handle(AIS_InteractiveContext)& ctx);

private:
    class Overlay;
    Handle(Overlay) overlay_;
};

} // namespace rcv
