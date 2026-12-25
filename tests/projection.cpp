#include "cad/Demo.h"
#include "view/Presentation.h"

#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <SelectMgr_SelectingVolumeManager.hxx>
#include <SelectMgr_SensitiveEntity.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace rcv;

void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

// Only the drawable size and mouse input are synthetic. Use OCCT's point
// frustum and the vertex owners produced by the application's AIS object.
TopoDS_Shape pick(const Handle(SelectMgr_Selection)& selection,
                  const Handle(Graphic3d_Camera)& camera,
                  const PixelMap& map, int x, int y) {
    const auto [px, py] = map.toPixel(x, y);
    SelectMgr_SelectingVolumeManager volume;
    volume.InitPointSelectingVolume(gp_Pnt2d(px, py));
    volume.SetPixelTolerance(pickTolerance(map));
    volume.SetCamera(camera);
    volume.SetWindowSize(map.pixelWidth, map.pixelHeight);
    volume.BuildSelectingVolume();
    TopoDS_Shape nearest;
    double depth = RealLast();
    for (const auto& item : selection->Entities()) {
        const auto& sensitive = item->BaseSensitive();
        SelectBasics_PickResult hit;
        if (!sensitive->Matches(volume, hit) || hit.Depth() >= depth) continue;
        const auto owner = Handle(StdSelect_BRepOwner)::DownCast(sensitive->OwnerId());
        require(owner && owner->HasShape(), "missing shape owner");
        nearest = owner->Shape();
        depth = hit.Depth();
    }
    return nearest;
}
}

int main() try {
    const auto doc = makeDemo();
    const auto& part = doc->nodes.front();
    require(doc->solids == 1 && BRepCheck_Analyzer(part.shape).IsValid(), "invalid demo solid");
    require(doc->displayFaceCount == 7 && part.subshapeColors.size() == 7
            && doc->displayTriangleCount > 0, "missing oriented faces or mesh");
    GProp_GProps props;
    BRepGProp::VolumeProperties(part.shape, props);
    require(std::abs(props.Mass() - (40.*30. - 7.*4./2.)*20.) < 1.e-7, "incorrect chamfer");
    const auto& hi = doc->bounds.max;
    const gp_Pnt corner(hi[0], hi[1], hi[2]);
    TopoDS_Shape vertex;
    for (TopExp_Explorer it(part.shape, TopAbs_VERTEX); it.More(); it.Next()) {
        const auto p = BRep_Tool::Pnt(TopoDS::Vertex(it.Current()));
        if (p.Distance(corner) < 1.e-7) vertex = it.Current();
    }
    require(!vertex.IsNull(), "no +XYZ corner");

    BoundaryLines lines;
    const Handle(SelectMgr_SelectableObject) object = makePresentation(part, lines, false);
    const int mode = pickMode(TopAbs_VERTEX);
    Handle(SelectMgr_Selection) selection = new SelectMgr_Selection(mode);
    object->ComputeSelection(selection, mode);
    Handle(Graphic3d_Camera) camera = new Graphic3d_Camera;
    camera->SetProjectionType(Graphic3d_Camera::Projection_Orthographic);
    camera->SetEyeAndCenter({20,15,110}, {20,15,10});
    camera->SetZRange(1., 200.);
    orientCamera(*camera, Orientation::Iso);
    int checks = 0;
    double worst = 0.;
    const PixelMap maps[] = {{801,603,801,603}, {801,603,1001,754}, {801,603,1202,905},
                             {801,603,1402,1055}, {801,603,1602,1206}, {937,621,1874,1243}};
    for (const auto& map : maps) {
        camera->SetAspect(double(map.pixelWidth) / map.pixelHeight);
        for (double zoom : {1., .65, 1.6}) {
            camera->SetScale(60. / zoom);
            for (const auto& [u,v] : {std::pair{.5,.5}, {.25,.25}, {.75,.25}, {.25,.75}, {.75,.75}}) {
                const auto at = camera->UnProject({2*u-1, 1-2*v, camera->Project(corner).Z()});
                camera->MoveEyeTo(camera->Eye().Translated(gp_Vec(at, corner)));
                const auto ndc = camera->Project(corner);
                const int px = qRound((ndc.X()+1) * map.pixelWidth / 2.);
                const int py = qRound((1-ndc.Y()) * map.pixelHeight / 2.);
                const auto [lx,ly] = map.toLogical(px,py);
                const int x = qRound(u*map.logicalWidth), y = qRound(v*map.logicalHeight);
                const auto error = std::hypot(lx-x, ly-y);
                require(error <= 2., "projection exceeded 2 logical pixels");
                worst = std::max(error, worst);
                require(pick(selection,camera,map,x,y).IsSame(vertex), "wrong or missing +XYZ vertex");
                require(!pick(selection,camera,map,x+12,y).IsSame(vertex), "pick tolerance too wide");
                ++checks;
            }
        }
    }
    std::cout << "Demo volume " << props.Mass() << " mm^3, " << checks
              << " OCCT project/pick checks, worst error " << worst << " logical px\n";
    return 0;
} catch (const Standard_Failure& failure) {
    std::cerr << failure.GetMessageString() << '\n';
    return 1;
} catch (const std::exception& failure) {
    std::cerr << failure.what() << '\n';
    return 1;
}
