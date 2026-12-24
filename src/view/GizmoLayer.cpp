#include "view/GizmoLayer.h"
#include "view/PinLayer.h"
#include <AIS_InteractiveContext.hxx>
#include <Graphic3d_ArrayOfTriangles.hxx>
#include <Graphic3d_AspectFillArea3d.hxx>
#include <Graphic3d_SequenceOfHClipPlane.hxx>
#include <Graphic3d_TransformPers.hxx>

namespace rcv {
namespace {
struct Drawing {
    GizmoLayout layout;
    double sx, sy, offsetX;
    int height, highlight;
    bool inside, capture;
    bool operator==(const Drawing&) const = default;
    gp_Pnt point(QPointF p) const { return {offsetX+sx*p.x(), height-sy*p.y(), 0.}; }
};
}

class GizmoLayer::Overlay final : public AIS_InteractiveObject {
public:
    Drawing drawing{};
    Overlay() {
        SetInfiniteState(true);
        SetZLayer(Graphic3d_ZLayerId_TopOSD);
        SetTransformPersistence(new Graphic3d_TransformPers(Graphic3d_TMF_2d));
        Handle(Graphic3d_SequenceOfHClipPlane) planes = new Graphic3d_SequenceOfHClipPlane;
        planes->SetOverrideGlobal(true);
        SetClipPlanes(planes);
    }
private:
    void ComputeSelection(const Handle(SelectMgr_Selection)&, int) override {}
    void Compute(const Handle(PrsMgr_PresentationManager)&,
                 const Handle(Prs3d_Presentation)& prs, int) override {
        const auto& d = drawing;
        const auto& l = d.layout;
        const Quantity_Color ink(.07,.13,.22,Quantity_TOC_sRGB);
        const Quantity_Color paper(.97,.98,1.,Quantity_TOC_sRGB);
        auto disk = [&](QPointF p, double radius, Quantity_Color color, float alpha = 1.f) {
            const int n = radius > 20 ? 96 : 40;
            Handle(Graphic3d_ArrayOfTriangles) fill = new Graphic3d_ArrayOfTriangles(3*n);
            auto previous = d.point(p + QPointF(radius,0.));
            const auto center = d.point(p);
            for (int j=1; j<=n; ++j) {
                const double a = j*(2.*std::numbers::pi/n);
                const auto next = d.point(p+radius*QPointF(std::cos(a),-std::sin(a)));
                fill->AddVertex(center);
                fill->AddVertex(previous);
                fill->AddVertex(next);
                previous = next;
            }
            Handle(Graphic3d_AspectFillArea3d) style = new Graphic3d_AspectFillArea3d;
            style->SetInteriorStyle(Aspect_IS_SOLID);
            style->SetInteriorColor(Quantity_ColorRGBA(color,alpha));
            style->SetShadingModel(Graphic3d_TOSM_UNLIT);
            if (alpha < 1.f) style->SetAlphaMode(Graphic3d_AlphaMode_MaskBlend,0.f);
            const auto group = prs->NewGroup();
            group->SetGroupPrimitivesAspect(style);
            group->AddPrimitiveArray(fill);
        };
        if (!d.capture) disk(l.center,l.radius,paper,d.inside ? .75f : .36f);
        // Use opaque geometry for strokes too. OCCT may render text in a
        // separate pass, causing a rear label to bleed through a front disk.
        auto stroke = [&](QPointF a,QPointF b,double width,Quantity_Color color) {
            auto v=b-a;
            double length=std::hypot(v.x(),v.y());
            if (length<1.e-8) return;
            const auto half=.5*std::max(width,1./d.sx);
            auto normal=QPointF(-v.y(),v.x())*(half/length);
            Handle(Graphic3d_ArrayOfTriangles) triangles=new Graphic3d_ArrayOfTriangles(6);
            for (auto pt:{a+normal,a-normal,b+normal,b+normal,a-normal,b-normal})
                triangles->AddVertex(d.point(pt));
            Handle(Graphic3d_AspectFillArea3d) style=new Graphic3d_AspectFillArea3d;
            style->SetInteriorStyle(Aspect_IS_SOLID);
            style->SetInteriorColor(color);
            style->SetShadingModel(Graphic3d_TOSM_UNLIT);
            const auto group=prs->NewGroup();
            group->SetGroupPrimitivesAspect(style);
            group->AddPrimitiveArray(triangles);
        };
        for (int j=5;j>=0;--j) {
            int i=l.nearFirst[j];
            stroke(l.center,l.node[i],i%2?.55:.8,axisColors[i/2]);
        }
        for (int j=5;j>=0;--j) {
            int i=l.nearFirst[j];
            auto p=l.node[i];
            if (l.axialFront>=0 && i/2==l.axialFront/2 && i!=l.axialFront) continue;
            const auto color=axisColors[i/2];
            if (!d.capture && d.highlight==i) {
                disk(p,6.9,ink);
                disk(p,6.2,paper);
            }
            disk(p,l.nodeRadius,color);
            // At 1x a subpixel ring can lose whole arcs to rasterization.
            // Keep the outer radius and hit region identical at every DPR.
            if (i%2) {
                const double rim=std::max(.75,1.35/std::min(d.sx,d.sy));
                disk(p,std::max(1.,l.nodeRadius-rim),paper);
            }
            if (!l.labelVisible(i,d.highlight)) continue;
            if (i%2) {
                stroke(p+QPointF(-3.9,0),p+QPointF(-1.5,0),.85,ink);
                p+=QPointF(1.45,0);
            }
            auto line=[&](double x,double y,double u,double v) {
                const double w=i%2?1.55:2., h=i%2?2.5:3.;
                stroke(p+QPointF(x*w,y*h),p+QPointF(u*w,v*h),i%2?.9:1.15,
                       i%2?ink:Quantity_Color(Quantity_NOC_WHITE));
            };
            switch (i/2) {
            case 0: line(-1,-1,1,1); line(-1,1,1,-1); break;
            case 1: line(-1,-1,0,0); line(1,-1,0,0); line(0,-.1,0,1); break;
            case 2: line(-1,-1,1,-1); line(1,-1,-1,1); line(-1,1,1,1); break;
            }
        }
    }
};

void GizmoLayer::update(const Handle(AIS_InteractiveContext)& ctx, const GizmoLayout& layout,
                         PixelMap map, double dpr, int highlight, bool inside, bool capture) {
    // Qt can round an odd logical width while Cocoa keeps the same backing
    // size. Anchor to the top-right backing corner so text stays pixel-stable.
    const auto scale = [dpr](int pixels, int logical) {
        return std::abs(pixels - logical*dpr) <= 1. ? dpr : double(pixels)/logical;
    };
    const double sx = scale(map.pixelWidth,map.logicalWidth);
    const double sy = scale(map.pixelHeight,map.logicalHeight);
    const Drawing next{layout,sx,sy,map.pixelWidth-map.logicalWidth*sx,map.pixelHeight,
                       capture ? -1 : highlight, !capture && inside,capture};
    const bool fresh = overlay_.IsNull();
    if (fresh) overlay_ = new Overlay;
    if (fresh || !(overlay_->drawing == next)) {
        overlay_->drawing = next;
        if (fresh) ctx->Display(overlay_,0,-1,false);
        else ctx->Redisplay(overlay_,false);
    }
}
void GizmoLayer::clear(const Handle(AIS_InteractiveContext)& ctx) {
    if (overlay_) ctx->Remove(overlay_,false);
    overlay_.Nullify();
}
}
