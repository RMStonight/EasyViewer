#pragma once

#include "Neutral.h"
#include "cad/Measure.h"
#include "cad/XtGeometry.h"
#include "cad/XtSplines.h"
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <QJsonObject>
#include <QMap>
#include <TopoDS.hxx>
#include <iterator>

namespace k0 {

struct Rebuild {
    int bodies = 0, completeTrims = 0, verified = 0, approximate = 0, omitted = 0, supports = 0;
    int emptyVerified = 0, emptyApprox = 0, emptyOmitted = 0;
    int acceptedOverMicron = 0, acceptedOverMm = 0;
    int cylinders = 0, cylinderMatch = 0, circles = 0, circleMatch = 0;
    int circleRejected = 0, noSourceCircle = 0, noRoundMatch = 0;
    QMap<int,int> unverifiedBySurface;
    int isoCircleMatches = 0;
    int pairs = 0, pairMatch = 0;
    using Graph = rcv::xt::Geometry;

    // Read only the edge definitions owned by this face's source loops.
    // A circle elsewhere on the same body is not evidence of provenance.
    static QVector<int> circleRefs(const Graph& graph, int face, QSet<int>& seen, QSet<int>* traces = nullptr) {
        QVector<int> result;
        for (int id = graph.get(face, 14).ref(5); id; ) {
            const auto& loop = graph.get(id, 15);
            check(loop.ref(3) == face && !seen.contains(id), "loop owner or cycle");
            seen.insert(id);
            const int first = loop.ref(2);
            int fin = first;
            do {
                const auto& f = graph.get(fin, 17);
                check(!seen.contains(fin) && f.ref(1) == id && graph.get(f.ref(2), 17).ref(3) == fin
                      && graph.get(f.ref(3), 17).ref(2) == fin, "broken fin ring");
                seen.insert(fin);
                if (f.ref(6)) {
                    int curve = graph.get(f.ref(6), 16).ref(6);
                    if (!curve) curve = f.ref(7);
                    if (curve && graph.get(curve).type == 133) curve = graph.get(curve).ref(7);
                    if (curve && graph.get(curve).type == 31) result.append(curve);
                    else if (traces && curve && graph.get(curve).type == 137) traces->insert(curve);
                }
                fin = f.ref(2);
            } while (fin != first);
            id = loop.ref(4);
        }
        return result;
    }

    static bool matches(const Graph& graph, const rcv::xt::Node& node, const gp_Ax1& axis, double diameter) {
        const gp_Dir direction(node.number(10), node.number(11), node.number(12));
        const double radius = node.number(node.type == 51 ? 13 : 16);
        return graph.point(node, 7).Distance(axis.Location()) < 1.e-7 &&
               direction.IsParallel(axis.Direction(), 1.e-8) && radius > 0 &&
               std::abs(diameter - 2000. * radius) < 2.e-8;
    }

    // A constant-V line in the cylinder/cone parameter plane describes
    // a circular section even if no 3D CIRCLE record exists. Verify the
    // supporting circle only. This does not certify the arc's trim.
    static bool matchesSection(const rcv::xt::Nodes& data, const Graph& graph, int carrierId,
                               const QSet<int>& traces, const gp_Ax1& axis, double diameter) {
        const auto& surface = graph.get(carrierId);
        if (surface.type != 51 && surface.type != 52) return false;
        const gp_Dir normal(surface.number(10),surface.number(11),surface.number(12));
        if (!normal.IsParallel(axis.Direction(),1.e-8)) return false;
        for (int id : traces) {
            const auto& trace = graph.get(id,137);
            if (trace.ref(7) != carrierId) continue;
            const auto& spline = graph.get(trace.ref(8),134);
            const auto uv = rcv::xt::parameterCurve(data,graph.get(spline.ref(7),136));
            if (uv->Degree() != 1 || uv->NbPoles() != 2 || uv->Pole(1).Y() != uv->Pole(2).Y() ||
                uv->Pole(1).X() == uv->Pole(2).X()) continue;
            const double v = uv->Pole(1).Y(); // native axial height in metres
            const auto centre = graph.point(surface,7).Translated(gp_Vec(normal)*(1000.*v));
            const double slope = surface.type == 52 ? surface.number(14)/surface.number(15) : 0.;
            const double radius = surface.number(13) + slope*v;
            if (centre.Distance(axis.Location()) < 1.e-7 && radius > 0. &&
                std::abs(2000.*radius-diameter) < 2.e-8) return true;
        }
        return false;
    }

    // The object below is a disposable native face, never the SLDPRT
    // document. No display triangles or preview edges enter the allow-list.
    void inspect(const rcv::xt::Nodes& data, const Graph& graph, int face, bool empty, QSet<int>& visited,
                 double vertexGapMetres = 0.) {
        using namespace rcv;
        QSet<int> traces;
        const auto refs = circleRefs(graph, face, visited, &traces);
        const int carrierId = graph.get(face).ref(7);
        const auto& carrier = graph.get(carrierId);
        const auto part = graph.build({face}, {});
        check(part.surfaces + part.omitted == 1, "unaccounted native face");
        const int exact = part.surfaces - part.approximate;
        verified += exact;
        if (exact && vertexGapMetres > 1.e-6) ++acceptedOverMicron;
        if (exact && vertexGapMetres > .001) ++acceptedOverMm;
        approximate += part.approximate;
        omitted += part.omitted;
        supports += part.analyticSupports.Extent();
        if (empty) {
            emptyVerified += exact;
            emptyApprox += part.approximate;
            emptyOmitted += part.omitted;
        }
        if (!exact || part.original.IsEmpty()) return;
        Document doc;
        doc.generation = face;
        doc.sourceUnit = "m";
        doc.sourceFormat = "K0 isolated face";
        doc.complete = false;
        doc.partialMeasurement = true;
        Occurrence leaf;
        leaf.shape = part.shape;
        leaf.geometryOmitted = true;
        leaf.measurementGeometry = std::make_shared<TopTools_MapOfShape>(part.original);
        doc.nodes.append(std::move(leaf));
        QMap<int, Entity> matched;
        for (TopTools_MapOfShape::Iterator it(part.original); it.More(); it.Next()) {
            const auto& shape = it.Key();
            const Entity pick{doc.generation, 0, shape};
            if (shape.ShapeType() == TopAbs_FACE && carrier.type == 51) {
                ++cylinders;
                const auto m = measure(doc, MeasureMode::Diameter, pick);
                const BRepAdaptor_Surface s(TopoDS::Face(shape));
                if (m.ok() && m.category == "analytic" && s.GetType() == GeomAbs_Cylinder &&
                    matches(graph, carrier, s.Cylinder().Axis(), m.value)) ++cylinderMatch;
            }
            if (shape.ShapeType() != TopAbs_EDGE) continue;
            const BRepAdaptor_Curve curve(TopoDS::Edge(shape));
            if (curve.GetType() != GeomAbs_Circle) continue;
            ++circles;
            const auto m = measure(doc, MeasureMode::Diameter, pick);
            if (!m.ok() || m.category != "analytic") {
                ++circleRejected;
                ++unverifiedBySurface[carrier.type];
                continue;
            }
            const int previous = circleMatch;
            for (int ref : refs) {
                const auto& source = graph.get(ref, 31);
                if (!matches(graph, source, curve.Circle().Axis(), m.value)) continue;
                ++circleMatch;
                matched.insert(ref, pick);
                break;
            }
            if (circleMatch == previous) {
                ++unverifiedBySurface[carrier.type];
                if (matchesSection(data,graph,carrierId,traces,curve.Circle().Axis(),m.value))
                    ++isoCircleMatches;
                if (refs.empty()) ++noSourceCircle;
                else ++noRoundMatch;
            }
        }
        // Choose one distinct pair in transmit-index order, independently of
        // the OCCT shape hash iteration order. This is not an all-pairs test.
        if (matched.size() < 2) return;
        const auto first = matched.cbegin();
        const gp_Pnt center = graph.point(graph.get(first.key(), 31), 7);
        for (auto it = std::next(first); it != matched.cend(); ++it) {
            const auto expected = center.Distance(graph.point(graph.get(it.key(), 31), 7));
            if (expected <= 1.e-6) continue;
            const auto distance = measure(doc, MeasureMode::CenterDistance, first.value(), it.value());
            ++pairs;
            if (distance.ok() && std::abs(distance.value - expected) < 1.e-7) ++pairMatch;
            break;
        }
    }

    QJsonObject report() const {
        check(circleMatch + circleRejected + noSourceCircle + noRoundMatch == circles,
              "unclassified rebuilt circle");
        QJsonObject failures;
        for (auto it = unverifiedBySurface.cbegin(); it != unverifiedBySurface.cend(); ++it)
            failures.insert(QString::number(it.key()),it.value());
        return {{"bodies",bodies},{"allTrimsPassed",completeTrims},{"acceptedFaces",verified},
                {"acceptedWithGapOverOneMicron",acceptedOverMicron},{"acceptedWithGapOverOneMm",acceptedOverMm},
                {"approximateFaces",approximate},{"omittedFaces",omitted},{"analyticSupportsOnly",supports},
                {"previouslyEmptyAccepted",emptyVerified},{"previouslyEmptyApproximate",emptyApprox},
                {"previouslyEmptyOmitted",emptyOmitted},{"cylinderTrials",cylinders},
                {"cylinderDefinitionMatches",cylinderMatch},{"circleTrials",circles},
                {"circleMeasureRejected",circleRejected},{"noSourceCircle",noSourceCircle},
                {"unmatchedExplainedByVSection",isoCircleMatches},
                {"circleParametersUnmatched",noRoundMatch},{"unverifiedBySurfaceType",failures},
                {"circleBoundaryMatches",circleMatch},{"centerDistanceTrials",pairs},{"centerDistanceMatches",pairMatch}};
    }
};
} // namespace k0
