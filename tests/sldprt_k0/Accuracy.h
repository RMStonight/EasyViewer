#pragma once

#include "Neutral.h"
#include "Placement.h"
#include "cad/Measure.h"
#include "cad/SldprtIndex.h"
#include "cad/XtGeometry.h"
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRep_Tool.hxx>
#include <ElCLib.hxx>
#include <TopoDS.hxx>
#include <gp_Circ.hxx>
#include <gp_Cone.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>
#include <gp_Sphere.hxx>
#include <gp_Torus.hxx>
#include <QJsonObject>
#include <QMap>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace k0 {

// Re-read native records, without invoking the index builder's geometry
// helpers. Count each selectable face occurrence, including shared edges.
struct Accuracy {
    using Graph = rcv::xt::Geometry;
    using Node = rcv::xt::Node;
    using Doc = rcv::Document;
    using Entity = rcv::Entity;
    using Mode = rcv::MeasureMode;
    using Kind = rcv::sldprt::Kind;
    using Feature = rcv::sldprt::Feature;
    static constexpr double mm = 1000., turn = 2.*std::numbers::pi, deg = 360./turn;
    static constexpr double linearMm = 1.e-7, angleDeg = 1.e-7, directionRad = 1.e-8;
    // A tolerant topological vertex may be slightly off its supporting
    // curve. Report this separately from the numerical measurement error.
    static constexpr double topologyMm = 1.e-5;

    struct Errors {
        int uses = 0, measurements = 0;
        double position = 0., length = 0., direction = 0., angle = 0., gap = 0.;

        static void record(double& maximum, double error, double limit, const char* message) {
            check(std::isfinite(error) && std::abs(error) <= limit, message);
            maximum = std::max(maximum, std::abs(error));
        }
        void location(const gp_Pnt& a, const gp_Pnt& b) {
            record(position, a.Distance(b), linearMm, "position error (mm)");
        }
        void distance(double a, double b) {
            record(length, a-b, linearMm, "length error (mm)");
        }
        void axis(const gp_Dir& a, const gp_Dir& b) {
            record(direction, a.Angle(b), directionRad, "direction error (rad)");
        }
        void degrees(double a, double b) {
            record(angle, a-b, angleDeg, "angle error (degrees)");
        }
        void endpoint(const gp_Pnt& a, const gp_Pnt& b) {
            record(gap, a.Distance(b), topologyMm, "source endpoint gap (mm)");
        }
        rcv::Measurement measure(const Doc& doc, Mode mode, const Entity& a, const Entity& b = {}) {
            const auto m = rcv::measure(doc, mode, a, b);
            check(m.ok() && m.mode == mode && m.generation == doc.generation &&
                  m.category == "analytic", "indexed measurement unavailable");
            ++measurements;
            return m;
        }
        void diameter(const Doc& doc, const Entity& e, double radius) {
            const auto m = measure(doc, Mode::Diameter, e);
            distance(m.radius, radius);
            distance(m.value, 2.*radius);
        }
        QJsonObject report() const {
            return {{"uses",uses},{"measurements",measurements},{"maxPositionMm",position},
                    {"maxLengthMm",length},{"maxDirectionRad",direction},{"maxAngleDeg",angle},
                    {"maxTopologyGapMm",gap}};
        }
    };

    QMap<QString, Errors> types{{"vertex",{}},{"line",{}},{"circle",{}},{"arc",{}},{"plane",{}},
                               {"cylinder",{}},{"cone",{}},{"sphere",{}},{"torus",{}}};
    int faces = 0;
    double maxVertexSupportGapMm = 0.;
    static void checkTolerance(const Node& node, int column) {
        const double tolerance = node.values.at(column);
        check(std::isnan(tolerance) || (tolerance >= 0. && tolerance <= topologyMm/mm),
              "tolerant topology exposed for measurement");
    }
    QSet<int> owners, visited;
    struct Reference { Entity entity; gp_Pnt point; };
    Reference anchor, alternate;

    void beginBody(const Doc& doc, const Graph& graph) {
        const auto& root = graph.get(1, 12);
        check(doc.sourceUnit == "m" && doc.internalUnit == "mm" &&
              std::abs(root.number(9)-mm) <= 1.e-9 && root.number(10) > 0. &&
              root.number(10)*mm <= topologyMm, "unexpected native units or resolution");
        owners.clear();
        visited.clear();
    }

    static gp_Dir direction(const Node& n, int i) {
        const double a = n.number(i), b = n.number(i+1), c = n.number(i+2);
        check(std::abs(std::hypot(a,b,c)-1.) <= 1.e-9, "non-unit native direction");
        return {a,b,c};
    }

    static bool positive(const Node& n, int i) {
        const int sense = n.ref(i);
        check(sense == '+' || sense == '-', "invalid source orientation");
        return sense == '+';
    }

    static gp_Pnt point(const Graph& graph, int id) {
        const auto& v = graph.get(id, 18);
        const auto& p = graph.get(v.ref(5), 29);
        check(v.ref(7) == 1 && p.ref(2) == id, "unowned native vertex");
        return graph.point(p, 5);
    }

    // Verify the reciprocal ownership cycle once for each shared carrier.
    // Walk loops backwards and retain the actual fin for each boundary.
    void topology(const Graph& graph, int face, QSet<int>& vertices, QHash<int,int>& edges) {
        const auto& source = graph.get(face, 14);
        const auto& support = graph.get(source.ref(7));
        if (!owners.contains(face)) {
            const int first = support.ref(2);
            int id = first;
            do {
                const auto& owner = graph.get(id, 14);
                check(owner.ref(7) == source.ref(7) && !owners.contains(id), "broken carrier owner");
                owners.insert(id);
                if (!owner.ref(9) && !owner.ref(10)) break;
                const int previous = owner.ref(10);
                check(graph.get(previous, 14).ref(9) == id, "broken carrier owner cycle");
                id = previous;
            } while (id != first);
            check(owners.contains(face), "unowned source face");
        }
        for (int l = source.ref(5); l; l = graph.get(l, 15).ref(4)) {
            const auto& loop = graph.get(l, 15);
            check(!visited.contains(l) && loop.ref(3) == face, "broken source loop");
            visited.insert(l);
            int id = loop.ref(2);
            do {
                const auto& fin = graph.get(id, 17);
                check(!visited.contains(id) && fin.ref(1) == l &&
                      graph.get(fin.ref(3), 17).ref(2) == id, "broken source fin");
                visited.insert(id);
                if (fin.ref(4)) vertices.insert(fin.ref(4));
                if (fin.ref(6)) edges.insert(fin.ref(6), id);
                id = fin.ref(3);
            } while (id != loop.ref(2));
        }
    }

    void boundary(const Doc& doc, const Graph& graph, int id, const Feature& f, const Entity& e,
                  const QSet<int>& indexedVertices) {
        const auto& fin = graph.get(id, 17);
        const auto& mate = graph.get(fin.ref(5), 17);
        const auto& edge = graph.get(f.source, 16);
        checkTolerance(edge,2);
        const auto& curve = graph.get(edge.ref(6));
        const bool trimmed = curve.type == 133;
        const auto& basis = trimmed ? graph.get(curve.ref(7)) : curve;
        check(edge.ref(9) == 1 && (edge.ref(3) == id || edge.ref(3) == fin.ref(5)) &&
              mate.ref(5) == id && mate.ref(6) == f.source && fin.ref(6) == f.source &&
              !fin.ref(7) && !mate.ref(7) && positive(mate,9) != positive(fin,9) &&
              curve.ref(2) == f.source && (!trimmed || basis.ref(2) == 1), "broken edge ownership");
        const int from = mate.ref(4), to = fin.ref(4);
        check(!from || (indexedVertices.contains(from) && indexedVertices.contains(to)),
              "edge references an unverified endpoint");
        check(from == graph.get(fin.ref(3),17).ref(4) &&
              (!mate.ref(1) || to == graph.get(mate.ref(3),17).ref(4)) &&
              ((from && to) || (!from && !to && fin.ref(2) == id && fin.ref(3) == id)),
              "broken edge endpoints");
        const bool full = from == to;
        check((f.kind == Kind::Line && basis.type == 30 && !full) ||
              (f.kind == Kind::Circle && basis.type == 31), "source edge type mismatch");
        auto& s = types[basis.type == 30 ? "line" : full ? "circle" : "arc"];
        ++s.uses;
        const auto origin = graph.point(basis, 7);
        const auto axis = direction(basis, 10);
        s.axis(f.axis, axis);
        const BRepAdaptor_Curve actual(TopoDS::Edge(e.shape));
        const auto first = actual.FirstParameter(), last = actual.LastParameter();
        const bool forward = positive(fin,9) == positive(curve,6);
        gp_Pnt a, b;
        if (from) {
            a = point(graph, forward ? from : to);
            b = point(graph, forward ? to : from);
        }
        double u = 0., v = 0.;
        if (trimmed) {
            u = curve.number(14);
            v = curve.number(15);
            check(positive(basis,6) == (u < v), "reversed source trim");
            const auto start = graph.point(curve,8), end = graph.point(curve,11);
            if (from) {
                s.endpoint(a, start);
                s.endpoint(b, end);
            }
            a = start;
            b = end;
        }
        if (basis.type == 30) {
            check(actual.GetType() == GeomAbs_Line, "expected finite straight edge");
            const gp_Lin line(origin, axis);
            u = trimmed ? u*mm : ElCLib::Parameter(line, a);
            v = trimmed ? v*mm : ElCLib::Parameter(line, b);
            const auto start = ElCLib::Value(u, line), end = ElCLib::Value(v, line);
            s.endpoint(a, start);
            s.endpoint(b, end);
            s.location(actual.Value(first), start);
            s.location(actual.Value(last), end);
            s.axis(actual.Line().Direction(), u < v ? axis : axis.Reversed());
            const auto m = s.measure(doc, Mode::EdgeLength, e);
            s.location(m.a, start);
            s.location(m.b, end);
            s.distance(m.value, std::abs(v-u));
            return;
        }

        check(actual.GetType() == GeomAbs_Circle, "expected circular edge");
        const double radius = basis.number(16)*mm;
        const gp_Circ circle(gp_Ax2(origin, axis, direction(basis,13)), radius);
        s.location(actual.Circle().Location(), origin);
        s.axis(actual.Circle().Axis().Direction(), axis);
        s.axis(actual.Circle().XAxis().Direction(), circle.XAxis().Direction());
        s.diameter(doc, e, radius);
        // For untrimmed arcs derive the directed sweep from two radial
        // vectors. A chord alone cannot distinguish the complementary arc.
        double span = turn;
        if (trimmed) {
            span = std::abs(v-u);
            if (full) s.degrees(span*deg, 360.);
        } else if (from) {
            u = ElCLib::Parameter(circle, a);
            if (!full) {
                const auto x = gp_Vec(origin,a).Crossed(axis), y = gp_Vec(origin,b).Crossed(axis);
                span = x.AngleWithRef(y, axis);
                if (span <= 0.) span += turn;
            }
            v = u+span;
        }
        if (from || trimmed) {
            s.endpoint(a, ElCLib::Value(u, circle));
            s.endpoint(b, ElCLib::Value(v, circle));
        }
        if (!full) {
            s.location(actual.Value(first), ElCLib::Value(std::min(u,v), circle));
            s.location(actual.Value(last), ElCLib::Value(std::max(u,v), circle));
            s.location(actual.Value((first+last)*.5), ElCLib::Value((u+v)*.5, circle));
        }
        const auto m = s.measure(doc, Mode::ArcLength, e);
        s.distance(m.radius, radius);
        s.distance(m.value, span*radius);
        s.degrees(m.sweep, span*deg);
    }

    void vertex(const Doc& doc, const Entity& e, const gp_Pnt& source) {
        auto& s = types["vertex"];
        ++s.uses;
        s.location(BRep_Tool::Pnt(TopoDS::Vertex(e.shape)), source);
        check(rcv::validateInput(doc, Mode::VertexDistance, e, false).isEmpty(),
              "vertex rejected by measurement");
        // Keep stable, independent reference points across faces and
        // bodies. Adjacent loops often share the very same source vertex.
        if (!anchor.entity.valid()) anchor = {e,source};
        const bool same = rcv::sldprt::sameSource(anchor.entity, e);
        if (!same && !alternate.entity.valid()) alternate = {e,source};
        const auto& ref = same ? alternate : anchor;
        if (ref.entity.valid()) {
            const auto m = s.measure(doc, Mode::VertexDistance, ref.entity, e);
            s.location(m.a, ref.point);
            s.location(m.b, source);
            const gp_Vec d(ref.point, source);
            s.distance(m.value, std::hypot(d.X(), d.Y(), d.Z()));
        }
    }

    void surface(const Doc& doc, const Graph& graph, const Node& n, const Feature& f, const Entity& e) {
        struct Support { Kind kind; GeomAbs_SurfaceType type; const char* name; int x; };
        static constexpr Support supports[] = {
            {Kind::Plane,GeomAbs_Plane,"plane",13}, {Kind::Cylinder,GeomAbs_Cylinder,"cylinder",14},
            {Kind::Cone,GeomAbs_Cone,"cone",16}, {Kind::Sphere,GeomAbs_Sphere,"sphere",14},
            {Kind::Torus,GeomAbs_Torus,"torus",15}
        };
        check(n.type >= 50 && n.type <= 54, "unexpected indexed support");
        const auto& expected = supports[n.type-50];
        const BRepAdaptor_Surface actual(TopoDS::Face(e.shape));
        check(f.kind == expected.kind && actual.GetType() == expected.type, "support type mismatch");
        auto& s = types[expected.name];
        ++s.uses;
        const auto origin = graph.point(n, 7);
        const auto axis = direction(n, n.type == 53 ? 11 : 10);
        s.axis(f.x, direction(n, expected.x));
        const auto frame = [&](const gp_Ax3& a) {
            s.location(a.Location(), origin);
            s.axis(a.Direction(), axis);
            if (n.type == 52 || n.type == 54) s.axis(a.XDirection(), f.x);
        };
        if (n.type == 50) {
            frame(actual.Plane().Position());
            check(rcv::validateInput(doc, Mode::PointPlane, e, true).isEmpty(),
                  "plane rejected by measurement");
            // A standalone plane has no intrinsic distance. Only use an
            // actual vertex in this document, if one has been encountered.
            if (anchor.entity.valid()) {
                const auto m = s.measure(doc, Mode::PointPlane, anchor.entity, e);
                s.distance(m.value, gp_Pln(origin, axis).Distance(anchor.point));
            }
            return;
        }
        const auto info = s.measure(doc, Mode::SurfaceInfo, e);
        const double radius = n.number(n.type == 53 ? 10 : 13)*mm;
        if (n.type == 52) {
            const auto cone = actual.Cone();
            frame(cone.Position());
            s.distance(cone.RefRadius(), radius);
            check(n.number(14) > 0. && n.number(15) > 0. &&
                  std::abs(std::hypot(n.number(14),n.number(15))-1.) <= 1.e-9, "invalid native half angle");
            const double angle = std::atan(n.number(14)/n.number(15))*deg;
            s.degrees(cone.SemiAngle()*deg, angle);
            s.degrees(info.semiAngle, angle);
            s.degrees(info.value, angle);
        } else if (n.type == 54) {
            frame(actual.Torus().Position());
            s.distance(info.majorRadius, radius);
            s.distance(info.radius, n.number(14)*mm);
            s.distance(info.value, n.number(14)*mm);
        } else {
            if (n.type == 51) frame(actual.Cylinder().Position());
            else frame(actual.Sphere().Position());
            s.diameter(doc, e, radius);
            s.distance(info.radius, radius);
            s.distance(info.value, radius);
        }
    }

    void inspect(const Doc& doc, const Graph& graph, int face, int node, int row,
                 const rcv::sldprt::Body::SavedFace& saved) {
        const auto& indexed = doc.sldprt->index->nodes.at(node).at(row);
        check(indexed.begin == saved.firstTriangle && indexed.end == saved.pastTriangle,
              "face selection range mismatch");
        const auto& features = indexed.features;
        if (features.empty()) return;
        check(!saved.empty && features.first().source == face, "unbound indexed face");
        ++faces;
        QHash<int,int> edges;
        QSet<int> vertices;
        topology(graph, face, vertices, edges);
        const auto& owner = graph.get(face,14);
        checkTolerance(owner,2);
        const auto& carrier = graph.get(owner.ref(7));
        QSet<int> indexedVertices;
        for (const auto& f : features)
            if (f.kind == Kind::Vertex) indexedVertices.insert(f.source);
        // The support precedes any boundary in the index. Check vertices
        // first where available to exercise point-to-plane measurement.
        for (int i = int(features.size())-1; i >= 0; --i) {
            const auto& f = features.at(i);
            const auto e = rcv::sldprt::entity(doc, node, row, i, rcv::SnapKind::Original);
            check(rcv::sldprt::owns(doc, e) && e.node == node && e.sldFace == row && e.sldFeature == i,
                  "unbound indexed feature");
            if (!i) {
                surface(doc, graph, carrier, f, e);
            } else if (f.kind == Kind::Vertex) {
                check(vertices.remove(f.source), "vertex outside source loop or duplicate");
                const auto& v = graph.get(f.source,18);
                checkTolerance(v,6);
                const double gap = mm*Placement::residual(graph.get(v.ref(5),29),carrier);
                Errors::record(maxVertexSupportGapMm,gap,topologyMm,"indexed vertex off carrier");
                vertex(doc, e, point(graph, f.source));
            } else {
                check(edges.contains(f.source), "edge outside source loop or duplicate");
                boundary(doc, graph, edges.take(f.source), f, e, indexedVertices);
            }
        }
    }

    QJsonObject report(const Doc& doc) const {
        check(faces > 0 && faces == doc.sldprt->measurableFaces, "indexed face count mismatch");
        int uses = 0, measurements = 0;
        QJsonObject results;
        for (auto i = types.cbegin(); i != types.cend(); ++i) {
            uses += i->uses;
            measurements += i->measurements;
            results.insert(i.key(), i->report());
        }
        const QJsonObject limits{{"linearMm",linearMm},{"angleDeg",angleDeg},
                                 {"directionRad",directionRad},{"topologyMm",topologyMm}};
        return {{"faces",faces},{"uses",uses},{"measurements",measurements},
                {"maxVertexSupportGapMm",maxVertexSupportGapMm},
                {"limits",limits},{"types",results}};
    }
};

} // namespace k0
