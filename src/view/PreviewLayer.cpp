#include "view/PreviewLayer.h"
#include <AIS_InteractiveContext.hxx>
#include <Graphic3d_ArrayOfSegments.hxx>
#include <Graphic3d_ArrayOfTriangles.hxx>
#include <Graphic3d_AspectFillArea3d.hxx>
#include <Graphic3d_AspectLine3d.hxx>
#include <Graphic3d_MaterialAspect.hxx>
#include <QHash>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace rcv {
namespace {
bool finiteCoordinate(double x) { return std::abs(x) <= std::numeric_limits<float>::max(); }

struct Geometry {
    Handle(Graphic3d_ArrayOfTriangles) faces;
    Handle(Graphic3d_ArrayOfSegments) lines;
    Bnd_Box bounds;

    void build(const PreviewMesh& mesh) {
        constexpr auto limit = std::numeric_limits<int>::max();
        if (mesh.positions.empty() || mesh.positions.size() > limit ||
            mesh.triangles.size() > limit / 3 || mesh.lines.size() > limit / 2 ||
            (mesh.triangles.empty() && mesh.lines.empty()))
            throw std::invalid_argument("invalid preview size");
        const int count = static_cast<int>(mesh.positions.size());
        if (!mesh.triangles.empty()) faces = new Graphic3d_ArrayOfTriangles(count, int(mesh.triangles.size()) * 3);
        if (!mesh.lines.empty()) lines = new Graphic3d_ArrayOfSegments(count, int(mesh.lines.size()) * 2);
        for (const auto& point : mesh.positions) {
            if (!std::all_of(point.begin(), point.end(), finiteCoordinate))
                throw std::invalid_argument("invalid preview vertex");
            const gp_Pnt p(point[0],point[1],point[2]);
            bounds.Add(p);
            if (faces) faces->AddVertex(p);
            if (lines) lines->AddVertex(p);
        }
        const auto index = [count](int i) {
            if (i < 0 || i >= count) throw std::invalid_argument("invalid preview index");
            return i + 1;
        };
        for (const auto& [a,b,c] : mesh.triangles) faces->AddEdges(index(a),index(b),index(c));
        for (const auto& [a,b] : mesh.lines) lines->AddEdges(index(a),index(b));
    }
};
}

class PreviewLayer::Instance final : public AIS_InteractiveObject {
public:
    Instance(const Geometry& geometry, const PreviewNode& node) : geometry_(geometry) {
        const auto& m = node.world;
        if (!std::all_of(m.begin(),m.end(),finiteCoordinate))
            throw std::invalid_argument("invalid preview position");
        gp_Trsf placement;
        placement.SetValues(m[0],m[1],m[2],m[3], m[4],m[5],m[6],m[7], m[8],m[9],m[10],m[11]);
        // SetValues orthogonalizes its input. Never silently move a malformed
        // occurrence into a plausible but incorrect location.
        for (int i = 0; i < 12; ++i)
            if (std::abs(placement.Value(i/4+1,i%4+1) - m[i]) > 1.e-8 * std::max(1.,std::abs(m[i])))
                throw std::invalid_argument("unsupported preview transform");
        SetLocalTransformation(placement);
        geometry_.bounds = geometry.bounds.Transformed(placement);
        if (node.color) {
            const auto& c = *node.color;
            if (std::all_of(c.begin(),c.end(),[](float v) { return v >= 0.f && v <= 1.f; }))
                color_ = Quantity_Color(c[0],c[1],c[2],Quantity_TOC_RGB);
        }
    }
    const Bnd_Box& bounds() const { return geometry_.bounds; }

private:
    Geometry geometry_;
    Quantity_Color color_{.54,.68,.80,Quantity_TOC_sRGB};

    void ComputeSelection(const Handle(SelectMgr_Selection)&, int) override {}
    void Compute(const Handle(PrsMgr_PresentationManager)&,
                 const Handle(Prs3d_Presentation)& prs, int) override {
        if (geometry_.faces) {
            Handle(Graphic3d_AspectFillArea3d) style = new Graphic3d_AspectFillArea3d;
            Graphic3d_MaterialAspect material(Graphic3d_NameOfMaterial_Satin);
            material.SetColor(color_);
            style->SetFrontMaterial(material);
            style->SetBackMaterial(material);
            style->SetInteriorStyle(Aspect_IS_SOLID);
            style->SetInteriorColor(color_);
            style->SetShadingModel(Graphic3d_TypeOfShadingModel_PhongFacet);
            style->SetFaceCulling(Graphic3d_TypeOfBackfacingModel_DoubleSided);
            const auto group = prs->NewGroup();
            group->SetGroupPrimitivesAspect(style);
            group->AddPrimitiveArray(geometry_.faces);
        }
        if (geometry_.lines) {
            const auto group = prs->NewGroup();
            group->SetGroupPrimitivesAspect(new Graphic3d_AspectLine3d(
                Quantity_Color(.15,.25,.34,Quantity_TOC_sRGB), Aspect_TOL_SOLID, 1.));
            group->AddPrimitiveArray(geometry_.lines);
        }
    }
};

bool PreviewLayer::update(const Handle(AIS_InteractiveContext)& ctx, const StepPreview& next) {
    if (!next.tree || next.tree->nodes.empty()) return false;
    const bool filling = next.stage == StepPreview::Stage::Mesh && !next.finalized;
    if (tree_ != next.tree || stage_ != next.stage) {
        // The first shaded definition may be a tiny fastener. Keep the
        // wire presentation through the last definition's per-face retries.
        // Raw STEP and XDE row IDs are unrelated. Never remap them by index.
        constexpr int maxRetainedInstances = 4096;
        if (filling && stage_ == StepPreview::Stage::Outline && !hidden_.count(true) &&
            std::count_if(objects_.cbegin(),objects_.cend(),[](const auto& obj) { return bool(obj); })
                <= maxRetainedInstances) {
            objects_.swap(outline_);
            outlineBounds_ = visibleBounds_;
            sources_.clear();
            hidden_.clear();
        } else clear(ctx);
        tree_ = next.tree;
        stage_ = next.stage;
        objects_.resize(tree_->nodes.size());
        hidden_.resize(objects_.size());
    }
    if (!filling) releaseOutline(ctx);
    // A snapshot can skip batches or replace the mesh of one definition.
    // Build its arrays once and keep every unchanged instance in place.
    QHash<int, Geometry> prepared;
    sources_.resize(next.meshes.size());
    bool any = false;
    visibleBounds_ = outlineBounds_;
    for (int i = 0; i < objects_.size(); ++i) {
        const auto& node = tree_->nodes.at(i);
        if (node.parent < -1 || node.parent >= i) return false;
        if (node.definition < 0) continue;
        if (node.definition >= next.meshes.size()) return false;
        auto& object = objects_[i];
        const auto& mesh = next.meshes.at(node.definition);
        if (object && (!mesh || sources_.at(node.definition).lock() != mesh)) {
            ctx->Remove(object,false);
            object.Nullify();
        }
        if (!mesh) continue;
        if (!object) {
            auto& arrays = prepared[node.definition];
            if (arrays.bounds.IsVoid()) arrays.build(*mesh);
            object = new Instance(arrays,node);
            if (!hidden_.testBit(i)) ctx->Display(object,0,-1,false);
        }
        any = true;
        if (!hidden_.testBit(i)) visibleBounds_.Add(object->bounds());
    }
    for (auto it = prepared.cbegin(); it != prepared.cend(); ++it)
        sources_[it.key()] = next.meshes.at(it.key());
    return any;
}

void PreviewLayer::setHidden(const Handle(AIS_InteractiveContext)& ctx, const QSet<int>& rows) {
    if (!rows.isEmpty()) releaseOutline(ctx);
    visibleBounds_ = outlineBounds_;
    for (int i = 0; i < objects_.size(); ++i) {
        const int parent = tree_->nodes.at(i).parent;
        const bool hide = rows.contains(i) || (parent >= 0 && hidden_.testBit(parent));
        const auto& object = objects_.at(i);
        if (object && hidden_.testBit(i) != hide) {
            if (hide) ctx->Erase(object,false);
            else ctx->Display(object,0,-1,false);
        }
        hidden_.setBit(i,hide);
        if (object && !hide) visibleBounds_.Add(object->bounds());
    }
}

Bnd_Box PreviewLayer::bounds() const {
    // Fit the whole assembly even before its first and last pieces arrive.
    // Explicit isolation instead fits just the visible occurrences.
    if (tree_->bounds && !hidden_.count(true)) {
        const auto& b = *tree_->bounds;
        if (std::all_of(b.begin(),b.end(),finiteCoordinate) && b[0] <= b[3] && b[1] <= b[4] && b[2] <= b[5] &&
            (b[0] != b[3] || b[1] != b[4] || b[2] != b[5])) {
            Bnd_Box whole;
            whole.Update(b[0],b[1],b[2],b[3],b[4],b[5]);
            whole.Add(visibleBounds_);
            return whole;
        }
    }
    return visibleBounds_;
}

void PreviewLayer::releaseOutline(const Handle(AIS_InteractiveContext)& ctx) {
    for (const auto& object : outline_)
        if (object) ctx->Remove(object,false);
    outline_.clear();
    outlineBounds_.SetVoid();
}

void PreviewLayer::clear(const Handle(AIS_InteractiveContext)& ctx) {
    releaseOutline(ctx);
    for (const auto& object : objects_)
        if (object) ctx->Remove(object,false);
    objects_.clear();
    hidden_.clear();
    sources_.clear();
    tree_.reset();
    visibleBounds_.SetVoid();
}
}
