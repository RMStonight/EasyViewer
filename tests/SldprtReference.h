#pragma once

// Private, opt-in CAD comparison sheets for the verification tools. The
// benchmark never prints these selectors, coordinates or file fingerprints.
#include "cad/Measure.h"
#include "cad/SldprtIndex.h"
#include <BRep_Tool.hxx>
#include <TopoDS.hxx>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <cmath>
#include <stdexcept>
#include <string>

namespace sldtest::reference {
using namespace rcv;
using Mode = MeasureMode;
using sldprt::Kind;

struct Target {
    const char* name;
    Mode mode;
    Kind first, last;
};

inline constexpr Target basic[] = {
    {"cylinderDiameter",Mode::Diameter,Kind::Cylinder,Kind::Cylinder},
    {"circleDiameter",Mode::Diameter,Kind::Circle,Kind::Circle},
    {"centerDistance",Mode::CenterDistance,Kind::Circle,Kind::Circle},
    {"lineLength",Mode::EdgeLength,Kind::Line,Kind::Line},
    {"vertexDistance",Mode::VertexDistance,Kind::Vertex,Kind::Vertex},
    {"pointLine",Mode::PointLine,Kind::Vertex,Kind::Line},
    {"pointPlane",Mode::PointPlane,Kind::Vertex,Kind::Plane},
    {"planeDistance",Mode::PlaneDistance,Kind::Plane,Kind::Plane},
    {"planeAngle",Mode::PlaneAngle,Kind::Plane,Kind::Plane}
};
inline constexpr Target axis{"axisDistance",Mode::AxisDistance,Kind::Cylinder,Kind::Cylinder};
inline constexpr Target arc{"arcLength",Mode::ArcLength,Kind::Circle,Kind::Circle};
inline constexpr Target minimum{"minimumLineDistance",Mode::Minimum,Kind::Line,Kind::Line};

inline void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

inline QJsonObject selector(const Document& doc, const Entity& e, Kind kind) {
    require(sldprt::owns(doc,e) && e.snap == SnapKind::Original, "reference selection unavailable");
    const auto& face = doc.sldprt->index->nodes.at(e.node).at(e.sldFace);
    const auto& f = face.features.at(e.sldFeature);
    require(f.kind == kind, "reference type mismatch");
    // Rounded landmarks help an operator locate the same target. Never
    // pass a landmark to measure() or use it as a reference dimension.
    gp_Pnt p = f.a;
    if (kind == Kind::Line) p = gp_Pnt((f.a.XYZ()+f.b.XYZ())*.5);
    if (kind == Kind::Plane || kind == Kind::Cylinder) {
        TopLoc_Location loc;
        const auto mesh = BRep_Tool::Triangulation(TopoDS::Face(doc.nodes[e.node].shape),loc);
        const auto t = mesh->Triangle(face.begin+1);
        p = gp_Pnt((mesh->Node(t.Value(1)).XYZ()+mesh->Node(t.Value(2)).XYZ()+mesh->Node(t.Value(3)).XYZ())/3.);
    }
    return {{"node",e.node},{"face",e.sldFace},{"feature",e.sldFeature},{"source",f.source},
            {"hintMm",QJsonArray{std::round(p.X()*10)/10,std::round(p.Y()*10)/10,std::round(p.Z()*10)/10}}};
}

inline QJsonObject row(const Document& doc, const Target& test, const Entity& a, const Entity& b = {}) {
    QJsonArray inputs{selector(doc,a,test.first)};
    if (!singleInput(test.mode)) inputs.append(selector(doc,b,test.last));
    return {{"case",test.name},{"unit",test.mode == Mode::PlaneAngle ? "deg" : "mm"},
            {"inputs",inputs},{"expected",QJsonValue::Null},{"tolerance",QJsonValue::Null}};
}

inline QJsonObject sheet(const Document& doc, const QJsonArray& rows) {
    require(doc.hasSldprtIndex() && doc.sldprt->source.digest.size() == 32 && !rows.empty(),
            "missing reference source or rows");
    return {{"format",1},{"version",doc.sldprt->version},
            {"sha256",QString::fromLatin1(doc.sldprt->source.digest.toHex())},{"checks",rows}};
}

inline void write(const QString& path, const QJsonObject& data) {
    const auto bytes = QJsonDocument(data).toJson();
    QFile file(path);
    require(file.open(QIODevice::WriteOnly|QIODevice::NewOnly,QFileDevice::ReadOwner|QFileDevice::WriteOwner),
            "cannot create new reference template");
    require(file.write(bytes) == bytes.size() && file.flush(), "cannot write reference template");
}

inline QJsonObject read(const QString& path) {
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), "cannot open reference sheet");
    const auto bytes = file.read(1024*1024);
    require(file.atEnd() && file.error() == QFileDevice::NoError, "invalid reference file size");
    return QJsonDocument::fromJson(bytes).object();
}

inline int verify(const Document& doc, const QJsonObject& data) {
    const auto rows = data.value("checks").toArray();
    require(data == sheet(doc,rows), "reference source or layout mismatch");
    QSet<QString> seen;
    for (const auto& entry : rows) {
        auto item = entry.toObject();
        const auto name = item.value("case").toString();
        const Target* target = nullptr;
        for (const auto& t : basic) if (t.name == name) target = &t;
        for (const auto* t : {&axis,&arc,&minimum}) if (t->name == name) target = t;
        require(target && !seen.contains(name), "unknown or duplicate reference case");
        seen.insert(name);
        const auto inputs = item.value("inputs").toArray();
        require(inputs.size() == (singleInput(target->mode) ? 1 : 2), "reference input count");
        const auto pick = [&](int i) {
            const auto s = inputs.at(i).toObject();
            return sldprt::entity(doc,s.value("node").toInt(-1),s.value("face").toInt(-1),
                                  s.value("feature").toInt(-1),SnapKind::Original);
        };
        const auto a = pick(0), b = singleInput(target->mode) ? Entity{} : pick(1);
        const auto expected = item.value("expected").toDouble(-1.);
        const auto tolerance = item.value("tolerance").toDouble(-1.);
        require(std::isfinite(expected) && expected >= 0. && std::isfinite(tolerance) && tolerance > 0.,
                "missing or invalid external value/tolerance");
        item["expected"] = QJsonValue::Null;
        item["tolerance"] = QJsonValue::Null;
        require(item == row(doc,*target,a,b), "reference unit or object mismatch");
        const auto result = measure(doc,target->mode,a,b);
        require(result.ok() && result.generation == doc.generation && result.mode == target->mode &&
                result.category == (target->mode == Mode::Minimum ? "brep" : "analytic") &&
                result.angular() == (target->mode == Mode::PlaneAngle), "exact reference measurement unavailable");
        if (!(std::abs(result.value-expected) <= tolerance))
            throw std::runtime_error(std::string("external tolerance exceeded for ") + target->name);
    }
    return seen.size();
}
} // namespace sldtest::reference
