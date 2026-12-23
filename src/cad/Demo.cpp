#include "cad/Demo.h"
#include "cad/StepImport.h"
#include <BRepAdaptor_Surface.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Pln.hxx>

namespace rcv {
DocumentPtr makeDemo() {
    auto doc = std::make_shared<Document>();
    doc->fileName = QStringLiteral("方向测试块");
    doc->sourceFormat = QStringLiteral("B-Rep");
    doc->sourceUnit = QStringLiteral("mm");
    Occurrence node;
    node.id = node.definitionId = "demo";
    node.name = doc->fileName;
    const std::array size{40., 30., 20.};
    node.shape = BRepPrimAPI_MakeBox(size[0], size[1], size[2]).Shape();
    BRepMesh_IncrementalMesh mesh(node.shape, 0.1);
    doc->bounds.max = size;
    node.bounds = doc->bounds;
    doc->solids = 1;
    for (TopExp_Explorer it(node.shape, TopAbs_FACE); it.More(); it.Next()) {
        const auto& face = TopoDS::Face(it.Current());
        auto n = BRepAdaptor_Surface(face).Plane().Axis().Direction();
        if (face.Orientation() == TopAbs_REVERSED) n.Reverse();
        // Opposite sides use different tones of the corresponding axis colour.
        auto c = std::abs(n.X()) > .5 ? Quantity_Color(.89, .38, .26, Quantity_TOC_sRGB)
               : std::abs(n.Y()) > .5 ? Quantity_Color(.18, .71, .34, Quantity_TOC_sRGB)
                                       : Quantity_Color(.20, .50, .91, Quantity_TOC_sRGB);
        if (n.X() + n.Y() + n.Z() < 0) c.ChangeIntensity(-.30);
        node.subshapeColors.push_back({face, c});
    }
    doc->nodes.push_back(std::move(node));
    return doc;
}
}
