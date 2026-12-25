#include "cad/StepPreviewMesh.h"
#include "cad/StepImport.h"

#include <BRepBndLib.hxx>
#include <BRep_Tool.hxx>
#include <Precision.hxx>
#include <Standard_OutOfMemory.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace rcv {
namespace {

constexpr int maxNodes = 30000;
constexpr qint64 maxCharacters = 4ll << 20; // UTF-16
constexpr qint64 maxBytes = 64ll << 20;
constexpr qint64 maxTriangles = 4000000; // after instancing

bool finite(double v) {
    return std::isfinite(v) && !Precision::IsInfinite(v);
}

qint64 bytes(qint64 vertices, qint64 triangles) {
    return vertices * 3 * qint64(sizeof(double)) + triangles * 3 * qint64(sizeof(int));
}

// Preflight before allocating. If over budget, keep only whole faces that fit
// and explicitly mark the display loss. Never simplify the source meshing.
std::shared_ptr<const PreviewMesh> copyMesh(const TopoDS_Shape& shape, bool partial,
        qint64 room, qint64 triangleLimit, const std::function<void()>& check,
        const StepPreviewPlan::IncludeFace& include) {
    if (shape.IsNull() || room <= 0 || triangleLimit <= 0) return {};
    qint64 vertices = 0, triangles = 0;
    const auto take = [&](const Handle(Poly_Triangulation)& tri) {
        if (!tri || tri->NbNodes() < 3 || tri->NbTriangles() < 1) return false;
        if (triangles + tri->NbTriangles() > triangleLimit ||
            bytes(vertices + tri->NbNodes(),triangles + tri->NbTriangles()) > room) {
            partial = true;
            return false;
        }
        vertices += tri->NbNodes();
        triangles += tri->NbTriangles();
        return true;
    };
    int count = 0;
    TopExp_Explorer faces(shape,TopAbs_FACE);
    for (;faces.More();faces.Next()) {
        if ((++count & 1023) == 0) check();
        if (include && !include(faces.Current())) continue;
        TopLoc_Location loc;
        take(BRep_Tool::Triangulation(TopoDS::Face(faces.Current()),loc));
    }
    if (!triangles) return {};
    auto out = std::make_shared<PreviewMesh>();
    out->partial = partial;
    out->positions.reserve(vertices);
    out->triangles.reserve(triangles);
    vertices = triangles = 0;
    for (faces.ReInit();faces.More();faces.Next()) {
        if ((++count & 1023) == 0) check();
        if (include && !include(faces.Current())) continue;
        const auto& face = TopoDS::Face(faces.Current());
        TopLoc_Location loc;
        const auto& tri = BRep_Tool::Triangulation(face,loc);
        if (!take(tri)) continue;
        const auto& transform = loc.Transformation();
        const int base = int(out->positions.size()) - 1;
        for (int i = 1; i <= tri->NbNodes(); ++i) {
            if ((i & 16383) == 0) check();
            const auto p = tri->Node(i).Transformed(transform);
            if (!finite(p.X()) || !finite(p.Y()) || !finite(p.Z())) return {};
            out->positions.append({p.X(),p.Y(),p.Z()});
        }
        const bool reverse = (face.Orientation() == TopAbs_REVERSED) != transform.IsNegative();
        for (int i = 1; i <= tri->NbTriangles(); ++i) {
            if ((i & 16383) == 0) check();
            int a,b,c;
            tri->Triangle(i).Get(a,b,c);
            if (std::min({a,b,c}) < 1 || std::max({a,b,c}) > tri->NbNodes()) return {};
            if (reverse) std::swap(b,c);
            out->triangles.append({base+a,base+b,base+c});
        }
    }
    return out;
}

} // namespace

StepPreviewPlan::StepPreviewPlan(const StepPreviewSink& sink, quint64 generation, std::function<void()> check)
    : sink_(sink), check_(std::move(check)) {
    snapshot_.generation = generation;
    scan_.start();
}

void StepPreviewPlan::inspect(Job& job, int index) {
    if (job.shape.IsNull()) return;
    // OCCT meshing can also mutate polygons on edges. If separate XDE
    // definitions share that storage, preserve the original meshing order.
    int count = 0;
    for (auto kind : {TopAbs_FACE,TopAbs_EDGE}) {
        if (kind == TopAbs_EDGE && !reorder_) break;
        for (TopExp_Explorer it(job.shape,kind);it.More();it.Next()) {
            if ((++count & 1023) == 0) check_();
            if (kind == TopAbs_FACE) ++job.faces;
            if (!reorder_) continue;
            const auto* key = it.Current().TShape().get();
            if (owners_.size() >= 400000 || owners_.value(key,index) != index) {
                reorder_ = false;
                owners_.clear();
            } else owners_.insert(key,index);
        }
    }
    // A coarse camera hint only. Once the scan takes too long, fit the
    // remaining parts from their visible vertices as batches arrive.
    if (scan_.elapsed() >= 250) return;
    try {
        BRepBndLib::Add(job.shape,job.bounds,false);
    } catch (const Standard_OutOfMemory&) { throw; }
      catch (const Standard_Failure&) { job.bounds.SetVoid(); }
}

int StepPreviewPlan::append(const Occurrence& node, const TDF_Label& def,
                            const TopoDS_Shape& shape, bool assembly) {
    characters_ += node.name.size() + node.id.size();
    if (tree_->nodes.size() >= maxNodes || characters_ > maxCharacters) return -1;
    PreviewNode row;
    row.id = node.id;
    row.name = node.name;
    row.parent = node.parent;
    const auto& transform = node.localToWorld.Transformation();
    for (int i = 0; i < 12; ++i) {
        row.world[i] = transform.Value(i/4 + 1,i%4 + 1);
        if (!finite(row.world[i])) return -1;
    }
    if (node.color)
        row.color = {float(node.color->Red()),float(node.color->Green()),float(node.color->Blue())};
    if (!assembly) {
        row.definition = definitions_.value(node.definitionId,-1);
        if (row.definition < 0) {
            row.definition = int(jobs_.size());
            definitions_.insert(node.definitionId,row.definition);
            auto& job = jobs_.emplaceBack(Job{node.definitionId,def,shape,{}});
            inspect(job,row.definition);
        }
        auto& job = jobs_[row.definition];
        ++job.instances;
        ++pendingInstances_;
        if (!job.bounds.IsVoid() && !job.bounds.IsOpen())
            bounds_.Add(job.bounds.Transformed(transform));
    }
    tree_->nodes.append(std::move(row));
    return int(tree_->nodes.size()) - 1;
}

void StepPreviewPlan::start() {
    owners_.clear();
    definitions_.clear();
    if (jobs_.isEmpty()) return;
    if (!bounds_.IsVoid() && !bounds_.IsOpen()) {
        std::array<double,6> b;
        bounds_.Get(b[0],b[1],b[2],b[3],b[4],b[5]);
        if (std::all_of(b.begin(),b.end(),finite)) tree_->bounds = b;
    }
    snapshot_.tree = std::move(tree_);
    snapshot_.meshes.resize(jobs_.size());
    order_.resize(jobs_.size());
    std::iota(order_.begin(),order_.end(),0);
    if (reorder_)
        std::stable_sort(order_.begin(),order_.end(),[this](int a, int b) {
            return jobs_.at(a).faces < jobs_.at(b).faces;
        });
    changed_ = true;
    flush();
}

void StepPreviewPlan::prioritize(int row) {
    const auto& nodes = snapshot_.tree->nodes;
    if (row < 0 || row >= nodes.size() || !reorder_) return;
    // In preorder the requested subtree ends at the first sibling or ancestor's sibling.
    QVector<bool> requested(jobs_.size(),false);
    for (int i = row; i < nodes.size() && (i == row || nodes.at(i).parent >= row); ++i) {
        const auto def = nodes.at(i).definition;
        if (def >= 0) requested[def] = true;
    }
    std::stable_partition(order_.begin()+cursor_,order_.end(),[&](int i) { return requested.at(i); });
}

const StepPreviewPlan::Job* StepPreviewPlan::next() {
    if (cursor_ >= order_.size()) return nullptr;
    prioritize(sink_.takePriority());
    current_ = order_.at(cursor_++);
    const auto& job = jobs_.at(current_);
    pendingInstances_ -= job.instances;
    if (job.faces >= 850) flush();
    return &job;
}

void StepPreviewPlan::update(const TopoDS_Shape& shape, bool partial, const IncludeFace& include) {
    check_();
    const int instances = jobs_.at(current_).instances;
    const auto& prior = snapshot_.meshes.at(current_);
    const qint64 oldBytes = prior ? bytes(prior->positions.size(),prior->triangles.size()) : 0;
    const qint64 oldTriangles = prior ? prior->triangles.size() * instances : 0;
    std::shared_ptr<const PreviewMesh> mesh;
    // Leave room for at least a simple box per outstanding definition and
    // occurrence. A requested, expensive first part should not crowd out all others.
    const auto room = maxBytes - meshBytes_ + oldBytes - (order_.size() - cursor_) * 1024;
    const auto triangles = maxTriangles - triangles_ + oldTriangles - pendingInstances_ * 12;
    try {
        mesh = copyMesh(shape,partial,room,triangles / instances,check_,include);
    } catch (const Standard_OutOfMemory&) { throw; }
      catch (const Standard_Failure&) { /* optional preview only */ }
    // Final filtering can reject a provisional mesh. Never cache the rejected
    // geometry as the last snapshot. An empty intermediate batch can wait.
    if (!mesh && (!prior || include)) return;
    // A full budget can leave a retry snapshot unchanged. Reuse its arrays
    // in the viewport instead of uploading them on every timer tick.
    if (include && mesh && prior && mesh->partial == prior->partial &&
        mesh->positions == prior->positions && mesh->triangles == prior->triangles) return;
    snapshot_.ready += int(bool(mesh)) - int(bool(prior));
    meshBytes_ += (mesh ? bytes(mesh->positions.size(),mesh->triangles.size()) : 0) - oldBytes;
    triangles_ += (mesh ? mesh->triangles.size() * instances : 0) - oldTriangles;
    snapshot_.meshes[current_] = std::move(mesh);
    snapshot_.finalized = !include && cursor_ == order_.size();
    changed_ = true;
    if (snapshot_.ready == 1 || sincePublish_.elapsed() >= 200) flush();
}

void StepPreviewPlan::flush() {
    if (!changed_) return;
    check_();
    sink_.publish(std::make_shared<const StepPreview>(snapshot_));
    check_();
    changed_ = false;
    sincePublish_.start();
}

} // namespace rcv
