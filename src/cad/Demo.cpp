#include "cad/Demo.h"
#include "cad/Measure.h"
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRep_Tool.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Pln.hxx>
#include <stdexcept>

namespace rcv {
DocumentPtr makeDemo() {
    auto doc = std::make_shared<Document>();
    doc->fileName = QStringLiteral("方向测试块");
    doc->sourceFormat = QStringLiteral("B-Rep");
    doc->sourceUnit = QStringLiteral("mm");
    Occurrence node;
    node.id = node.definitionId = "demo";
    node.name = doc->fileName;
    // In front view the missing corner is at upper left. Keep the +XYZ
    // corner and the entire lower edge available for vertex/midpoint picks.
    BRepBuilderAPI_MakePolygon outline;
    for (const gp_Pnt& p : {gp_Pnt(0,0,0), gp_Pnt(40,0,0), gp_Pnt(40,30,0),
                            gp_Pnt(7,30,0), gp_Pnt(0,26,0)})
        outline.Add(p);
    outline.Close();
    const auto base = BRepBuilderAPI_MakeFace(outline.Wire()).Face();
    node.shape = BRepPrimAPI_MakePrism(base, gp_Vec(0,0,20)).Shape();
    BRepMesh_IncrementalMesh mesh(node.shape, 0.1);
    for (TopExp_Explorer it(node.shape, TopAbs_SOLID); it.More(); it.Next()) ++doc->solids;
    for (TopExp_Explorer it(node.shape, TopAbs_FACE); it.More(); it.Next()) {
        const auto& face = TopoDS::Face(it.Current());
        TopLoc_Location location;
        const auto& tri = BRep_Tool::Triangulation(face, location);
        if (!tri || !tri->NbTriangles()) throw std::runtime_error("Demo triangulation failed");
        node.displayTriangleCount += tri->NbTriangles();
        auto n = BRepAdaptor_Surface(face).Plane().Axis().Direction();
        if (face.Orientation() == TopAbs_REVERSED) n.Reverse();
        // Opposite sides use different tones of the corresponding axis colour.
        auto c = std::abs(n.X() * n.Y()) > .01 ? Quantity_Color(1., .72, .10, Quantity_TOC_sRGB)
               : std::abs(n.X()) > .5 ? Quantity_Color(.89, .38, .26, Quantity_TOC_sRGB)
               : std::abs(n.Y()) > .5 ? Quantity_Color(.18, .71, .34, Quantity_TOC_sRGB)
                                       : Quantity_Color(.20, .50, .91, Quantity_TOC_sRGB);
        if (n.X() + n.Y() + n.Z() < 0) c.ChangeIntensity(-.30);
        node.subshapeColors.push_back({face, c});
    }
    doc->displayFaceCount = node.subshapeColors.size();
    doc->displayTriangleCount = node.displayTriangleCount;
    doc->nodes.push_back(std::move(node));
    const auto extents = measureBounds(*doc, {});
    if (!extents.ok()) throw std::runtime_error("Demo bounds unavailable");
    doc->bounds = doc->nodes.front().bounds = extents.bounds;
    return doc;
}
}
