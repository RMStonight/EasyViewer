#include "view/PinLayer.h"

#include <AIS_InteractiveContext.hxx>
#include <Aspect_Window.hxx>
#include <Font_FontMgr.hxx>
#include <Font_NameOfFont.hxx>
#include <Graphic3d_ArrayOfSegments.hxx>
#include <Graphic3d_AspectLine3d.hxx>
#include <Graphic3d_SequenceOfHClipPlane.hxx>
#include <Graphic3d_TransformPers.hxx>
#include <Prs3d_Text.hxx>
#include <V3d_View.hxx>
#include <V3d_Viewer.hxx>
#include <gp_Ax2.hxx>
#include <QApplicationStatic>
#include <QLineF>
#include <QRectF>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <system_error>
#include <thread>

namespace rcv {
namespace {
// OCCT 7.9 scans the system font directories on first text use. Only
// initialise the process-wide catalogue here, never glyphs or graphics
// objects. The GUI joins before any OCCT text path can look it up.
struct FontCatalog {
    std::jthread worker;

    FontCatalog() {
        try {
            worker = std::jthread([] {
                try {
                    Font_FontMgr::GetInstance();
                } catch (...) {
                    // The first text draw can retry using OCCT's usual path.
                }
            });
        } catch (const std::system_error&) {
            // Thread creation is optional. Synchronous loading still works.
        }
    }
};
// If no label is drawn, the thread joins on application shutdown, before
// the process-wide OCCT singleton is released. It holds no window pointer.
Q_APPLICATION_STATIC(FontCatalog, fontCatalog)

constexpr int dimension = 3; // The other three colors are indexed by world axis.
constexpr int firstInput = dimension + 1;
constexpr int guideColor = firstInput + 2;
constexpr int selectedPoint = guideColor + 1;
constexpr int hoverPoint = selectedPoint + 1;

struct Mark {
    QString text;
    QLineF span;
    int color = dimension;
    bool leadersOnly = false;
    QPointF offset{}; // Parallel displacement of a coincident dimension line.
    bool input() const { return color >= firstInput; }
    bool operator==(const Mark&) const = default;
};

QPointF normal(const QLineF& line) {
    if (line.length() < 1.) return {0., 1.};
    return QPointF(-line.dy(), line.dx()) / line.length();
}

bool crosses(const QLineF& line, const QRectF& box) {
    if (box.contains(line.p1()) || box.contains(line.p2())) return true;
    for (const auto& edge : {QLineF(box.topLeft(), box.topRight()), QLineF(box.bottomLeft(), box.bottomRight()),
                             QLineF(box.topLeft(), box.bottomLeft()), QLineF(box.topRight(), box.bottomRight())})
        if (line.intersects(edge) == QLineF::BoundedIntersection) return true;
    return false;
}

// Coordinates are physical pixels from the lower left, as in Graphic3d_TMF_2d.
struct Frame {
    QSize size;
    double scale = 1.;
    QVector<Mark> marks;
    struct Symbol {
        QPointF point;
        int color;
        SnapKind kind;
        bool operator==(const Symbol&) const = default;
    };
    QVector<Symbol> symbols;
    std::array<QVector<QLineF>,hoverPoint+1> guides;
    QVector<QRectF> reserved;
    bool operator==(const Frame&) const = default;

    QRectF place(const Mark& mark, const QVector<QRectF>& occupied) const {
        // OCCT's monospace face at 12 pt and 96 dpi is about 10 px per glyph.
        const auto halfWidth = (mark.text.size() * 5. + 5.) * scale;
        const auto halfHeight = 13. * scale;
        auto fit = [](double value, double half, double total) {
            return total <= 2. * half ? total / 2. : std::clamp(value, half, total - half);
        };
        const auto mid = mark.span.center() + mark.offset;
        const QPointF anchor(fit(mid.x(), 0., size.width()), fit(mid.y(), 0., size.height()));
        QRectF box(0., 0., halfWidth * 2., halfHeight * 2.);
        QRectF fallback, clearSpan;
        const auto tryPlace = [&](QPointF center) {
            box.moveCenter({fit(center.x(), halfWidth, size.width()), fit(center.y(), halfHeight, size.height())});
            for (const auto& used : occupied)
                if (box.intersects(used)) return false;
            if (mark.input() && box.contains(anchor)) return false;
            if (fallback.isEmpty()) fallback = box;
            for (const auto& other : marks)
                if (!other.leadersOnly && crosses(other.span.translated(other.offset), box)) return false;
            if (clearSpan.isEmpty()) clearSpan = box;
            for (const auto& used : occupied)
                if (!used.contains(anchor) && crosses({anchor, box.center()}, used)) return false;
            return true;
        };
        if (mark.input()) {
            // Keep A and B distinct even when viewing along the measured direction.
            QPointF outward(mark.color == firstInput ? -1. : 1., 0.);
            if (marks.size() > 1 && marks[1].input()) {
                const auto span = QLineF(marks[0].span.p1(), marks[1].span.p1());
                if (span.length() > scale) outward = (anchor - span.center()) * (2. / span.length());
            }
            if (tryPlace(anchor + outward * (halfWidth + 22. * scale))) return box;
        }
        // Prefer a short leader normal to its segment. Keep labels readable
        // when a world axis collapses to a point in the current projection.
        auto n = normal(mark.span);
        if (QPointF::dotProduct(n, mark.offset) < 0.) n = -n;
        const auto gap = mark.span.length() < scale ? 28. : 14.;
        const auto step = n * (std::abs(n.x()) * halfWidth + std::abs(n.y()) * halfHeight + gap * scale);
        if (tryPlace(anchor + step) || tryPlace(anchor - step)) return box;
        for (int row = 1; row * box.height() <= size.height(); ++row) {
            const auto dy = row * box.height(), dx = halfWidth + dy;
            for (int side : {1, -1}) {
                if (tryPlace(anchor + QPointF(0., side * dy)) || tryPlace(anchor + QPointF(side * dx, 0.))
                    || tryPlace(anchor + QPointF(dx, side * dy)) || tryPlace(anchor + QPointF(-dx, side * dy)))
                    return box;
            }
        }
        if (!clearSpan.isEmpty()) return clearSpan;
        return fallback.isEmpty() ? box : fallback;
    }
};
}

// Keeping both lines and text in OCCT includes them in native offscreen captures.
class PinLayer::Overlay final : public AIS_InteractiveObject {
public:
    Frame frame;
    Overlay() {
        SetInfiniteState(true);
        SetZLayer(Graphic3d_ZLayerId_TopOSD);
        SetTransformPersistence(new Graphic3d_TransformPers(Graphic3d_TMF_2d));
        Handle(Graphic3d_SequenceOfHClipPlane) noClip = new Graphic3d_SequenceOfHClipPlane;
        noClip->SetOverrideGlobal(true);
        SetClipPlanes(noClip);
    }

private:
    void ComputeSelection(const Handle(SelectMgr_Selection)&, int) override {}

    void Compute(const Handle(PrsMgr_PresentationManager)&,
                 const Handle(Prs3d_Presentation)& prs, int) override {
        const std::array palette{axisColors[0], axisColors[1], axisColors[2],
                                 Quantity_Color(.025, .25, .39, Quantity_TOC_sRGB),
                                 inputColors[0], inputColors[1],
                                 Quantity_Color(.42, .24, .76, Quantity_TOC_sRGB),
                                 Quantity_Color(.95, .39, .02, Quantity_TOC_sRGB),
                                 Quantity_Color(.0, .64, .81, Quantity_TOC_sRGB)};
        std::array<QVector<QLineF>, selectedPoint> strokes;
        auto occupied = frame.reserved;
        for (const auto& mark : frame.marks) {
            const auto label = frame.place(mark, occupied);
            occupied.append(label);
            auto& lines = strokes[mark.color];
            const auto span = mark.span.translated(mark.offset);
            if (!mark.offset.isNull()) {
                lines.append({mark.span.p1(), span.p1()});
                lines.append({mark.span.p2(), span.p2()});
            }
            if (mark.leadersOnly) {
                // Angles and arcs have reference points. A straight chord
                // with dimension ticks would suggest a linear distance.
                lines.append({span.p1(), label.center()});
                lines.append({span.p2(), label.center()});
            } else {
                if (!span.isNull()) lines.append(span);
                lines.append({span.center(), label.center()});
            }
            if (mark.color == dimension && !mark.leadersOnly && !span.isNull()) {
                const auto tick = normal(span) * (5. * frame.scale);
                lines.append({span.p1() - tick, span.p1() + tick});
                lines.append({span.p2() - tick, span.p2() + tick});
            }
        }
        auto drawLines = [&](const QVector<QLineF>& segments, const Quantity_Color& ink,
                             double halo, double weight) {
            Handle(Graphic3d_ArrayOfSegments) lines = new Graphic3d_ArrayOfSegments(2 * segments.size());
            for (const auto& line : segments) {
                lines->AddVertex(line.x1(), line.y1(), 0.);
                lines->AddVertex(line.x2(), line.y2(), 0.);
            }
            auto stroke = [&](const Quantity_Color& color, double width) {
                const auto group = prs->NewGroup();
                group->SetGroupPrimitivesAspect(new Graphic3d_AspectLine3d(color, Aspect_TOL_SOLID, width));
                group->AddPrimitiveArray(lines);
            };
            stroke(Quantity_NOC_WHITE, halo);
            stroke(ink, weight);
        };
        for (int i = hoverPoint; i >= dimension; --i)
            if (!frame.guides[i].isEmpty()) drawLines(frame.guides[i],palette[i],3.,1.8);
        std::array<Handle(Prs3d_TextAspect), selectedPoint> styles;
        for (auto i = std::ssize(strokes) - 1; i >= 0; --i) {
            if (strokes[i].isEmpty()) continue;
            const auto& ink = palette[i];
            drawLines(strokes[i], ink, 3., 1.6);

            auto& text = styles[i];
            text = new Prs3d_TextAspect();
            text->SetFont(Font_NOF_MONOSPACE);
            text->SetHeight(12.);
            text->SetColor(Quantity_NOC_WHITE);
            text->SetHorizontalJustification(Graphic3d_HTA_CENTER);
            text->SetVerticalJustification(Graphic3d_VTA_CENTER);
            text->Aspect()->SetTextFontAspect(Font_FontAspect_Bold);
            text->Aspect()->SetTextZoomable(false);
            text->Aspect()->SetTextDisplayType(Aspect_TODT_SUBTITLE);
            // Keep the axis hue but increase contrast behind white glyphs.
            text->Aspect()->SetColorSubTitle(i >= dimension ? ink : Quantity_Color(
                ink.Red() * .60, ink.Green() * .60, ink.Blue() * .60, Quantity_TOC_RGB));
        }
        // All hover marks use logical pixels. A vertex has its cross inside
        // the ring, a center has a smaller ring and extended crosshairs.
        std::array<QVector<QLineF>, palette.size()> symbols;
        for (const auto& [point, color, kind] : frame.symbols) {
            const bool preview = color == hoverPoint;
            auto line = [&](QPointF a, QPointF b) {
                symbols[color].append({point + a * frame.scale, point + b * frame.scale});
            };
            if (kind == SnapKind::CircleCenter || kind == SnapKind::Original) {
                const bool vertex = kind == SnapKind::Original;
                const double radius = vertex ? 7. : preview ? 5. : 7.;
                const double arm = vertex ? 3.5 : preview ? 8. : 11.;
                auto ring = [radius](int i) {
                    const double a = i * std::numbers::pi / 12.;
                    return QPointF(std::cos(a),std::sin(a)) * radius;
                };
                for (int i = 0; i < 24; ++i) line(ring(i), ring(i+1));
                line({-arm,0.}, {arm,0.});
                line({0.,-arm}, {0.,arm});
            } else if (kind == SnapKind::Extremum) {
                const double r = preview ? 8. : 9.;
                line({0.,r}, {r,0.});
                line({r,0.}, {0.,-r});
                line({0.,-r}, {-r,0.});
                line({-r,0.}, {0.,r});
                line({-1.,0.}, {1.,0.});
            } else if (isGuide(kind)) {
                line({-5.,-5.},{5.,-5.});
                line({5.,-5.},{5.,5.});
                line({5.,5.},{-5.,5.});
                line({-5.,5.},{-5.,-5.});
                line({-2.,0.},{2.,0.});
            } else {
                const double r = preview ? 8. : 10.;
                const double w = std::sqrt(3.) * r / 2.;
                line({0.,r}, {-w,-r/2.});
                line({-w,-r/2.}, {w,-r/2.});
                line({w,-r/2.}, {0.,r});
            }
        }
        for (int i = hoverPoint; i >= firstInput; --i)
            if (!symbols[i].isEmpty()) drawLines(symbols[i], palette[i], 4., 2.);

        for (int i = 0; i < frame.marks.size(); ++i) {
            const auto& mark = frame.marks[i];
            const auto p = occupied[frame.reserved.size() + i].center();
            const TCollection_ExtendedString label(mark.text.toUtf8().constData(), true);
            Prs3d_Text::Draw(prs->NewGroup(), styles[mark.color], label, gp_Pnt(p.x(), p.y(), 0.));
        }
    }
};

PinLayer::PinLayer() { fontCatalog(); }

void PinLayer::waitForFonts() {
    auto& worker = fontCatalog->worker;
    if (worker.joinable()) worker.join();
}

void PinLayer::update(const Handle(AIS_InteractiveContext)& ctx, const QVector<Pinned>& pins,
                      const InputAnchors& inputs, const SnapMarkers& markers, bool staticAxis) {
    if (!ctx || (pins.isEmpty() && !inputs[0] && !inputs[1]
                 && !markers.hover && markers.selected.isEmpty() && markers.guides.isEmpty())) return clear(ctx);
    const auto& views = ctx->CurrentViewer()->ActiveViews();
    if (views.IsEmpty()) return;
    const auto& view = views.First();
    if (view->Window().IsNull()) return;
    Frame frame;
    view->Window()->Size(frame.size.rwidth(), frame.size.rheight());
    if (frame.size.isEmpty()) return;
    frame.scale = view->RenderingParams().Resolution / 96.;
    const QRectF viewport(QPointF(), frame.size);
    const auto corner = .14 * std::min(frame.size.width(), frame.size.height());
    if (staticAxis) frame.reserved.append(QRectF(frame.size.width()-corner,0.,corner,corner));
    auto project = [&](const gp_Pnt& point) {
        const auto p = view->Camera()->Project(point);
        return QPointF((p.X() + 1.) * frame.size.width() * .5,
                       (p.Y() + 1.) * frame.size.height() * .5);
    };
    auto symbol = [&](const InputAnchor& anchor, int color) {
        const auto p = project(anchor.point);
        if (viewport.contains(p)) frame.symbols.append({p, color, anchor.kind});
    };
    if (markers.hover) symbol(*markers.hover, hoverPoint);
    for (const auto& anchor : markers.selected) symbol(anchor, selectedPoint);
    for (int i = 0; i < 2; ++i) {
        if (!inputs[i]) continue;
        const auto point = project(inputs[i]->point);
        if (inputs[i]->kind != SnapKind::Original) symbol(*inputs[i], firstInput + i);
        if (viewport.contains(point))
            frame.marks.append({(i == 0 ? " A" : " B") + inputs[i]->detail + " ", {point, point}, firstInput + i});
    }
    // A guide is a screen-sized representation of an infinite line or
    // plane, reprojected from its world directions on every camera change.
    for (const auto& guide : markers.guides) {
        const auto& g = guide.frame;
        const auto p = project(g.origin);
        if (!viewport.contains(p)) continue;
        const int color = guide.id == 0 ? hoverPoint : guide.input < 0 ? guideColor : firstInput+guide.input;
        auto& lines = frame.guides[color];
        const auto delta = [&](const gp_Dir& axis,double size) {
            const double length = std::abs(view->Convert(qRound(size*frame.scale)));
            return project(g.origin.Translated(gp_Vec(axis)*length))-p;
        };
        if (guide.kind == SnapKind::TangentPlane) {
            const gp_Ax2 plane(g.origin,g.direction);
            const auto x = delta(plane.XDirection(),36.), y = delta(plane.YDirection(),36.);
            for (double t : {-1.,0.,1.}) {
                lines.append({p+t*x-y,p+t*x+y});
                lines.append({p+t*y-x,p+t*y+x});
            }
            lines.append({p,p+delta(g.direction,24.)});
        } else if (isGuideLine(guide.kind)) {
            const auto d = delta(g.direction,66.);
            lines.append({p-d,p+d});
            // End-on views collapse the direction to a dot.
            if (QLineF({},d).length() < 4.*frame.scale)
                lines.append({p-QPointF(9.,0.)*frame.scale,p+QPointF(9.,0.)*frame.scale});
        }
        frame.symbols.append({p,color,guide.kind});
        if (!guide.id) continue;
        const QString prefix = guide.input<0 ? " " : guide.input==0 ? " A  " : " B  ";
        const auto letter = guide.kind==SnapKind::SurfacePoint ? "P" : isGuideLine(guide.kind) ? "L" : "F";
        frame.marks.append({prefix+letter+QString::number(guide.id)+" ",{p,p},color});
    }
    for (const auto& pin : pins) {
        if (!pin.visible || pin.label.isEmpty()) continue;
        const auto& a = pin.result.a;
        const auto& b = pin.result.b;
        if (pin.result.mode == MeasureMode::Bounds) {
            // Project all eight corners. A world diagonal may collapse in a side view.
            std::array<QPointF,8> corners;
            QRectF extent;
            for (int i = 0; i < 8; ++i) {
                corners[i] = project({i & 1 ? b.X() : a.X(), i & 2 ? b.Y() : a.Y(), i & 4 ? b.Z() : a.Z()});
                extent |= QRectF(corners[i] - QPointF(1.,1.), QSizeF(2.,2.));
            }
            if (!extent.intersects(viewport)) continue;
            const QPointF target(viewport.center().x(), viewport.bottom());
            QPointF anchor = corners.front();
            double nearest = QLineF(target,anchor).length();
            for (int i = 0; i < 8; ++i) {
                for (int bit : {1,2,4}) if (i & bit) {
                    const QLineF edge(corners[i ^ bit], corners[i]);
                    if (edge.isNull()) continue;
                    frame.guides[dimension].append(edge);
                    const auto v = edge.p2() - edge.p1();
                    const auto t = QPointF::dotProduct(v,target-edge.p1()) / QPointF::dotProduct(v,v);
                    const auto p = edge.pointAt(std::clamp(t,0.,1.));
                    const auto distance = QLineF(target,p).length();
                    if (distance < nearest) {
                        anchor = p;
                        nearest = distance;
                    }
                }
            }
            frame.marks.append({" " + pin.label + " ", {anchor,anchor}, dimension});
            continue;
        }
        const QLineF span(project(a), project(b));
        const auto extent = QRectF(span.p1(), span.p2()).normalized().adjusted(-1., -1., 1., 1.);
        if (!extent.intersects(viewport)) continue;
        frame.marks.append({" " + pin.label + " ", span, dimension,
                            pin.result.angular() || pin.result.mode == MeasureMode::ArcLength});
        if (pin.axisLabels[0].isEmpty()) continue;

        // Resolve in world space before projection, including the signed Z step.
        const std::array<QPointF, 4> chain{span.p1(), project({b.X(), a.Y(), a.Z()}),
                                          project({b.X(), b.Y(), a.Z()}), span.p2()};
        auto n = normal(span);
        const auto deviation = [&](QPointF p) { return std::abs(QPointF::dotProduct(p - span.p1(), n)); };
        if (span.length() > frame.scale && std::max(deviation(chain[1]), deviation(chain[2])) < 8. * frame.scale) {
            // A single axis or an edge-on view can hide the entire distance.
            // Extend the witness points to a parallel dimension towards the viewport center.
            if (QPointF::dotProduct(viewport.center() - span.center(), n) < 0.) n = -n;
            frame.marks.last().offset = n * (14. * frame.scale);
        }
        for (int i = 0; i < 3; ++i)
            frame.marks.append({" " + pin.axisLabels[i] + " ", {chain[i], chain[i+1]}, i});
    }
    if (frame.marks.isEmpty() && frame.symbols.isEmpty()) return clear(ctx);
    if (!frame.marks.isEmpty()) waitForFonts();
    const bool fresh = overlay_.IsNull();
    if (fresh) overlay_ = new Overlay;
    else if (overlay_->frame == frame) return;
    overlay_->frame = std::move(frame);
    if (fresh) ctx->Display(overlay_, 0, -1, false);
    else ctx->Redisplay(overlay_, false);
}

void PinLayer::clear(const Handle(AIS_InteractiveContext)& ctx) {
    if (ctx && overlay_) ctx->Remove(overlay_, false);
    overlay_.Nullify();
}

} // namespace rcv
