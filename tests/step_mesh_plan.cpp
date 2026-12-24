#include "cad/StepMeshPlan.h"
#include <BRep_Builder.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Iterator.hxx>
#include <stdexcept>
using namespace rcv;
void require(bool ok) { if (!ok) throw std::runtime_error("mesh coverage"); }
int main() {
    BRep_Builder builder;
    TopoDS_Compound parts;
    builder.MakeCompound(parts);
    const auto box = BRepPrimAPI_MakeBox(10.,20.,30.).Shape();
    gp_Trsf move;
    move.SetTranslation(gp_Vec(70,0,0));
    builder.Add(parts, box);
    builder.Add(parts, box.Moved(TopLoc_Location(move)).Reversed());
    for (int i = 0; i < 150; ++i)
        builder.Add(parts, BRepPrimAPI_MakeBox(gp_Pnt(i*20,50,0),10.,20.,30.).Shape());
    auto groups = meshGroups(parts, []{});
    require(groups.size() == 151 && groups.front().faces == 12);
    require(groups.front().parts.back().Location().Transformation().TranslationPart().X() == 70);
    int calls = 0;
    meshBatches(groups, 912, []{return 10;}, [&](const auto& shape,int count){
        require(count == (calls++ ? 6 : 12));
        BRepMesh_IncrementalMesh mesh(shape, .08, false, .4, false);
        require(mesh.IsDone());
    });
    require(calls == 151);
    int visits = 0;
    for (TopExp_Explorer it(parts, TopAbs_FACE); it.More(); it.Next()) {
        TopLoc_Location loc;
        require(!BRep_Tool::Triangulation(TopoDS::Face(it.Current()), loc).IsNull());
        ++visits;
    }
    require(visits == 912);
    TopoDS_Compound adjacent;
    builder.MakeCompound(adjacent);
    for (TopExp_Explorer it(box, TopAbs_FACE); it.More(); it.Next()) builder.Add(adjacent,it.Current());
    require(meshGroups(adjacent, []{}).size() == 1);
    bool mismatch = false;
    try {
        meshBatches(groups,911,[]{return 850;},[](const auto&,int){});
    } catch (const std::logic_error&) { mismatch = true; }
    require(mismatch);
    int started = 0;
    try {
        meshBatches(groups,912,[]{return 50;},[&](const auto&,int){
            if (++started == 2) throw std::runtime_error("cancel");
        });
    } catch (const std::runtime_error&) {}
    require(started == 2);
}
