#include "cad/StepImport.h"
#include "cad/StepPreviewMesh.h"

#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRep_Tool.hxx>
#include <BRep_Builder.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace rcv;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Run {
    DocumentPtr document;
    QVector<StepPreviewPtr> frames;
};

Run read(const QString& path, int request = -1) {
    Run run;
    StepPreviewSink sink;
    sink.publish = [&](StepPreviewPtr frame) {
        if (frame->stage != StepPreview::Stage::Mesh) return;
        if (run.frames.empty()) sink.priority.store(request);
        run.frames.append(std::move(frame));
    };
    run.document = importStep(path,41,{}, {},nullptr,&sink).document;
    require(run.document && run.frames.size() >= 2,"missing STEP preview or final document");
    require(run.frames.back()->finalized && !run.frames.front()->finalized,
            "preview completion marker must follow final filtering");
    const auto& first = *run.frames.front();
    require(first.generation == 41 && first.ready == 0 && first.tree && first.tree->bounds
        && !first.meshes.empty() && std::none_of(first.meshes.begin(),first.meshes.end(),
            [](const auto& mesh) { return bool(mesh); }),"first snapshot mutated or no tree");
    int ready = 0;
    for (const auto& frame : run.frames) {
        require(frame->generation == first.generation && frame->tree == first.tree
            && frame->meshes.size() == first.meshes.size() && frame->ready >= ready
            && frame->ready == std::count_if(frame->meshes.begin(),frame->meshes.end(),
                [](const auto& mesh) { return bool(mesh); }),"non-cumulative snapshot");
        ready = frame->ready;
    }
    return run;
}

void compare(const Document& a, const Document& b) {
    require(a.complete == b.complete && a.canMeasure() == b.canMeasure()
        && a.partialMeasurement == b.partialMeasurement && a.warnings == b.warnings
        && a.solids == b.solids && a.displayFaceCount == b.displayFaceCount
        && a.displayTriangleCount == b.displayTriangleCount && a.nodes.size() == b.nodes.size()
        && a.stepTimings.definitions == b.stepTimings.definitions
        && a.stepTimings.omitted == b.stepTimings.omitted
        && a.stepTimings.retryFaces == b.stepTimings.retryFaces,
        "progressive preparation changed the final document");
    for (int i = 0; i < a.nodes.size(); ++i) {
        const auto& x = a.nodes.at(i);
        const auto& y = b.nodes.at(i);
        const auto allowed = [](const Occurrence& n) {
            return n.measurementGeometry ? n.measurementGeometry->Extent() : -1;
        };
        require(x.id == y.id && x.name == y.name && x.definitionId == y.definitionId
            && x.parent == y.parent && x.geometryOmitted == y.geometryOmitted
            && x.bounds.min == y.bounds.min && x.bounds.max == y.bounds.max
            && x.displayTriangleCount == y.displayTriangleCount
            && x.subshapeColors.size() == y.subshapeColors.size()
            && a.stepAccess(x) == b.stepAccess(y) && allowed(x) == allowed(y),
            "final path, extents, geometry or measurement access changed");
    }
}

void checkPlacement(const Run& run) {
    const auto& frame = *run.frames.back();
    const auto& doc = *run.document;
    require(int(frame.meshes.size()) == frame.ready && frame.tree->nodes.size() == doc.nodes.size(),
            "unexpected missing preview geometry");
    for (int i = 0; i < doc.nodes.size(); ++i) {
        const auto& row = frame.tree->nodes.at(i);
        const auto& node = doc.nodes.at(i);
        require(row.id == node.id && row.name == node.name && row.parent == node.parent
            && bool(row.color) == bool(node.color) && (row.definition < 0) == node.shape.IsNull(),
            "unstable instance path or style");
        if (row.definition < 0) continue;
        const auto& mesh = *frame.meshes.at(row.definition);
        require(mesh.triangles.size() == node.displayTriangleCount && mesh.lines.empty()
            && (!node.geometryOmitted || mesh.partial),"incorrect mesh or partial state");
        int vertex = 0;
        for (TopExp_Explorer it(node.shape,TopAbs_FACE);it.More();it.Next()) {
            TopLoc_Location loc;
            const auto& tri = BRep_Tool::Triangulation(TopoDS::Face(it.Current()),loc);
            for (int j = 1; j <= tri->NbNodes(); ++j) {
                const auto p = tri->Node(j).Transformed(loc.Transformation());
                const auto& v = mesh.positions.at(vertex++);
                for (int k = 0; k < 3; ++k) {
                    const auto* t = row.world.data() + k*4;
                    const double world = v[0]*t[0] + v[1]*t[1] + v[2]*t[2] + t[3];
                    require(std::abs(world - p.Coord(k+1)) < 1.e-7,"wrong world coordinates");
                }
            }
        }
        require(vertex == mesh.positions.size(),"unexpected duplicated vertices");
    }
}

void checkAssembly(const QDir& fixtures) {
    const auto path = fixtures.filePath("F02_platform.stp");
    const auto normal = read(path);
    const auto baseline = importStep(path,40).document;
    require(baseline && normal.frames.size() >= 3 && normal.frames.at(1)->ready == 1,
            "missing early geometry");
    compare(*baseline,*normal.document);
    checkPlacement(normal);
    const auto& first = *normal.frames.at(1);
    const auto& last = *normal.frames.back();
    const auto& rows = first.tree->nodes;
    int target = -1;
    for (int i = 0; i < rows.size(); ++i) {
        const auto def = rows.at(i).definition;
        if (def < 0) continue;
        if (!first.meshes.at(def)) target = i;
        else require(first.meshes.at(def) == last.meshes.at(def),"unchanged mesh recopied");
    }
    require(target > 0,"no pending part");
    const auto requested = rows.at(target).definition;
    const auto priority = read(path,rows.at(target).parent);
    require(priority.frames.at(1)->meshes.at(requested) != nullptr,"subassembly priority ignored");
    compare(*baseline,*priority.document);
    const auto array = read(fixtures.filePath("F09_array.step"),999999);
    require(array.frames.back()->ready == 1 && array.frames.back()->tree->nodes.size() >= 400,
            "repeated instances must share one mesh");
    checkPlacement(array);
    checkPlacement(read(fixtures.filePath("F03_inch.step")));
}

void checkDamage(const QDir& fixtures) {
    // Damage one edge of the repeated part. Keep the other definition intact.
    QFile source(fixtures.filePath("F02_platform.stp"));
    require(source.open(QIODevice::ReadOnly),"read control assembly");
    auto bytes = source.readAll();
    const auto shell = bytes.indexOf(" = CLOSED_SHELL");
    const auto id = bytes.lastIndexOf('#',shell);
    const auto second = bytes.indexOf(" = CLOSED_SHELL",shell+1);
    const auto ref = bytes.indexOf('#',bytes.indexOf("ORIENTED_EDGE(",second));
    require(id >= 0 && second > shell && ref > second,"locate shared damaged edge");
    bytes.replace(ref,bytes.indexOf(',',ref)-ref,bytes.mid(id,shell-id));
    QTemporaryDir temp;
    QFile file(temp.filePath("damaged.step"));
    require(temp.isValid() && file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(),
            "write damaged copy");
    file.close();
    const auto baseline = importStep(file.fileName(),42).document;
    const auto staged = read(file.fileName());
    require(baseline && baseline->recovery && !baseline->complete && baseline->canMeasure(),
            "damaged control case changed");
    compare(*baseline,*staged.document);
    checkPlacement(staged);
}

void checkCancellation(const QDir& fixtures) {
    StepPreviewSink sink;
    int frames = 0;
    sink.publish = [&](StepPreviewPtr frame) {
        if (frame->stage == StepPreview::Stage::Mesh) ++frames;
    };
    const auto path = fixtures.filePath("F02_platform.stp");
    for (int limit : {0,1,2}) {
        frames = 0;
        const auto test = importStep(path,43,[&]{ return frames >= limit; },{},nullptr,&sink);
        require(test.cancelled && !test.document && test.code == ImportError::Cancelled && frames == limit,
                "cancelled preview committed or sent late frame");
    }
    frames = 0;
    const auto invalid = importStep(fixtures.filePath("F08_invalid.stp"),44,{}, {},nullptr,&sink);
    require(!invalid.document && !frames,"invalid source reached preview");
    StepPreviewSink empty;
    require(importStep(path,45,{}, {},nullptr,&empty).document != nullptr,"empty optional sink");
}

void checkReplacement() {
    const auto shape = BRepPrimAPI_MakeBox(1.,2.,3.).Shape();
    BRepMesh_IncrementalMesh mesher(shape,.01);
    StepPreviewSink sink;
    QVector<StepPreviewPtr> frames;
    sink.publish = [&](StepPreviewPtr frame) { frames.append(std::move(frame)); };
    StepPreviewPlan plan(sink,46,[]{});
    Occurrence node;
    node.id = node.definitionId = QStringLiteral("part");
    require(plan.append(node,{},shape,false) == 0,"append one part");
    plan.start();
    require(plan.next() != nullptr,"missing job");
    TopExp_Explorer face(shape,TopAbs_FACE);
    plan.update(shape,true,[&](const auto& s){ return s.IsSame(face.Current()); });
    plan.flush();
    plan.update(shape,false);
    plan.flush();
    require(frames.size() == 3 && frames.at(1)->ready == 1 && frames.back()->ready == 1,
            "partial replacement changed definition count");
    require(!frames.at(1)->finalized && frames.back()->finalized,
            "intermediate retry must never supply persistent preview");
    const auto& before = frames.at(1)->meshes.front();
    const auto& after = frames.back()->meshes.front();
    require(before->partial && !after->partial && before->triangles.size() < after->triangles.size(),
            "retry replacement mutated an earlier snapshot");
    plan.update({},true);
    plan.flush();
    require(frames.back()->ready == 0 && !frames.back()->meshes.front(),
            "discarded geometry left in the latest snapshot");
    StepPreviewPlan limited(sink,47,[]{});
    node.name.fill('x',(4<<20)+1);
    require(limited.append(node,{},shape,false) < 0,"preview string budget ignored");
}

void checkScheduleAndLimits() {
    const auto box = BRepPrimAPI_MakeBox(1.,2.,3.).Shape();
    BRepMesh_IncrementalMesh mesher(box,.01);
    BRep_Builder builder;
    TopoDS_Compound many;
    builder.MakeCompound(many);
    for (int i = 0; i < 100; ++i) builder.Add(many,box);
    StepPreviewPtr latest;
    StepPreviewSink sink;
    sink.publish = [&](StepPreviewPtr frame){ latest = std::move(frame); };
    StepPreviewPlan plan(sink,48,[]{});
    Occurrence node;
    node.definitionId = QStringLiteral("many");
    constexpr int instances = 4000;
    for (int i = 0; i < instances; ++i) {
        node.id = QString::number(i);
        require(plan.append(node,{},many,false) == i,"instance admission failed");
    }
    const auto other = BRepPrimAPI_MakeBox(4.,5.,6.).Shape();
    node.id = node.definitionId = QStringLiteral("other");
    plan.append(node,{},other,false);
    plan.start();
    require(plan.next() && plan.ordinal() == 2,"heavy definition not deferred");
    require(plan.next() && plan.ordinal() == 1,"source ordinal changed");
    plan.update(many,false);
    plan.flush();
    const auto& limited = latest->meshes.at(0);
    require(limited && limited->partial && !limited->triangles.empty()
        && limited->triangles.size() * instances <= 4000000,"expanded triangle budget ignored");

    StepPreviewPlan shared(sink,49,[]{});
    shared.append(node,{},many,false);
    node.id = node.definitionId = QStringLiteral("shared");
    shared.append(node,{},box,false);
    shared.start();
    sink.priority.store(1);
    require(shared.next() && shared.ordinal() == 1,"shared topology reordered");
}
}

int main(int argc, char** argv) {
    QCoreApplication app(argc,argv);
    try {
        require(app.arguments().size() == 2,"expected fixtures directory");
        const QDir fixtures(app.arguments().at(1));
        checkAssembly(fixtures);
        checkDamage(fixtures);
        checkCancellation(fixtures);
        checkReplacement();
        checkScheduleAndLimits();
        std::cout << "STEP preview scheduling, placement, recovery and cancellation passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
