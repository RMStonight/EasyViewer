#pragma once
#include "cad/XtReader.h"
#include "cad/StepImport.h"
#include <Geom_Curve.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <Geom_Surface.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <QSet>

namespace rcv::xt {
struct BuildLimit {};
namespace rolling { class Envelope; }
// Per build call, summed over face attempts. The two rounds and the three
// stages are independent breakdowns of the same elapsed time.
struct BuildStats {
    qint64 firstNs = 0, retryNs = 0;
    qint64 boundaryNs = 0, validationNs = 0, meshNs = 0;
    int retries = 0, recovered = 0; // whole-face retries and those yielding a meshed face
};
struct Part {
    TopoDS_Shape shape;
    TopTools_MapOfShape original;
    TopTools_MapOfShape analyticSupports;
    QVector<ShapeColor> colors;
    int surfaces = 0, omitted = 0, approximate = 0;
    qint64 triangles = 0;
    BuildStats stats;
};

class Geometry {
public:
    Geometry(const Nodes& nodes, double scale, const std::function<bool()>& cancel)
        : nodes_(nodes), scale_(scale), cancel_(cancel) {}
    Part build(const QVector<int>& faces, const QHash<int, Quantity_Color>& colors) const;
    const Node& get(int index, int type = 0) const;
    gp_Pnt point(const Node& n, int offset) const;

private:
    const Nodes& nodes_;
    double scale_;
    const std::function<bool()>& cancel_;
    gp_Pnt vertex(int index) const;
    Handle(Geom_Curve) curve(const Node& base) const;
    Handle(Geom_Surface) support(const Node& surface, int depth = 0) const;
    rolling::Envelope envelope(const Node& surface, int depth = 0) const;
    TopoDS_Face blend(const Node& face, const QVector<TopoDS_Edge>& edges, bool sweep) const;
    TopoDS_Edge boundary(const Node& fin, const Handle(Geom_Surface)& surface,
                         int surfaceId, bool keepParametric, bool& approximate,
                         Handle(Geom2d_BSplineCurve)& sourceUV, bool& tolerantVertex,
                         Handle(Geom_Surface)& otherSupport) const;
};
}
