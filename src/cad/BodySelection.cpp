#include "cad/BodySelection.h"
#include <BRepBndLib.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_MapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Iterator.hxx>
#include <utility>

namespace rcv {
namespace {
void collect(const TopoDS_Shape& shape, QVector<TopoDS_Shape>& solids, QVector<TopoDS_Shape>& open) {
    if (shape.ShapeType() == TopAbs_COMPOUND || shape.ShapeType() == TopAbs_COMPSOLID) {
        for (TopoDS_Iterator it(shape); it.More(); it.Next())
            collect(it.Value(), solids, open);
    } else {
        (shape.ShapeType() == TopAbs_SOLID ? solids : open).append(shape);
    }
}
}

void appendSelectableBodies(Document& doc, Occurrence part) {
    QVector<TopoDS_Shape> solids, open;
    collect(part.shape, solids, open);
    if (solids.isEmpty() || (solids.size() == 1 && open.isEmpty())) {
        doc.nodes.append(std::move(part));
        return;
    }
    // Do not discard unsewn sheets, wires or points in mixed compounds.
    if (!open.isEmpty()) {
        BRep_Builder builder;
        TopoDS_Compound other;
        builder.MakeCompound(other);
        for (const auto& s : std::as_const(open)) builder.Add(other, s);
        solids.append(other);
    }
    int parent = doc.nodes.size();
    auto styles = std::move(part.subshapeColors);
    const auto allowed = std::move(part.measurementGeometry);
    const auto supports = std::move(part.analyticSupports);
    part.shape.Nullify();
    part.displayTriangleCount = 0;
    doc.nodes.append(part);
    for (int i = 0; i < solids.size(); ++i) {
        const auto suffix = QStringLiteral("/body%1").arg(i + 1);
        Occurrence node;
        node.id = part.id + suffix;
        node.definitionId = part.definitionId + suffix;
        node.parent = parent;
        node.shape = solids.at(i);
        node.name = node.shape.ShapeType() == TopAbs_SOLID
            ? QStringLiteral("实体 %1").arg(i + 1) : QStringLiteral("其他几何");
        node.localToWorld = part.localToWorld; // Parent already carries the transform.
        node.color = part.color;
        node.geometryOmitted = part.geometryOmitted;
        if (!styles.isEmpty() || allowed || supports) {
            TopTools_MapOfShape members;
            TopExp::MapShapes(node.shape, members);
            for (const auto& style : std::as_const(styles))
                if (members.Contains(style.shape)) node.subshapeColors.append(style);
            // If a caller supplied permissions before the split, intersect
            // with this world-space child. An empty set still denies access.
            auto assignSubset = [&](const auto& source, auto& target) {
                if (!source) return;
                auto subset = std::make_shared<TopTools_MapOfShape>();
                for (TopTools_MapOfShape::Iterator it(members); it.More(); it.Next())
                    if (source->Contains(it.Key())) subset->Add(it.Key());
                target = std::move(subset);
            };
            assignSubset(allowed, node.measurementGeometry);
            assignSubset(supports, node.analyticSupports);
        }
        for (TopExp_Explorer it(node.shape, TopAbs_FACE); it.More(); it.Next()) {
            TopLoc_Location loc;
            const auto& tri = BRep_Tool::Triangulation(TopoDS::Face(it.Current()), loc);
            if (tri) node.displayTriangleCount += tri->NbTriangles();
        }
        Bnd_Box bounds;
        BRepBndLib::Add(node.shape, bounds);
        auto& [lo, hi] = node.bounds;
        bounds.Get(lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
        doc.nodes.append(std::move(node));
    }
}
}
