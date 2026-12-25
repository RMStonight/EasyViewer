#include "cad/StepOutline.h"

#include <QElapsedTimer>
#include <QHash>
#include <QSet>

#include <ElCLib.hxx>
#include <Geom_BSplineCurve.hxx>
#include <HeaderSection_FileSchema.hxx>
#include <Precision.hxx>
#include <STEPControl_Reader.hxx>
#include <StepBasic_Product.hxx>
#include <StepBasic_ProductDefinition.hxx>
#include <StepBasic_ProductDefinitionFormation.hxx>
#include <StepData_Factors.hxx>
#include <StepData_StepModel.hxx>
#include <StepGeom_Axis2Placement3d.hxx>
#include <StepGeom_BSplineCurveWithKnots.hxx>
#include <StepGeom_CartesianPoint.hxx>
#include <StepGeom_Circle.hxx>
#include <StepGeom_Direction.hxx>
#include <StepGeom_Line.hxx>
#include <StepGeom_SurfaceCurve.hxx>
#include <StepRepr_ItemDefinedTransformation.hxx>
#include <StepRepr_NextAssemblyUsageOccurrence.hxx>
#include <StepRepr_ProductDefinitionShape.hxx>
#include <StepRepr_RepresentationContext.hxx>
#include <StepRepr_ShapeRepresentationRelationshipWithTransformation.hxx>
#include <StepShape_AdvancedBrepShapeRepresentation.hxx>
#include <StepShape_AdvancedFace.hxx>
#include <StepShape_ClosedShell.hxx>
#include <StepShape_ContextDependentShapeRepresentation.hxx>
#include <StepShape_EdgeCurve.hxx>
#include <StepShape_EdgeLoop.hxx>
#include <StepShape_Face.hxx>
#include <StepShape_FaceBound.hxx>
#include <StepShape_ManifoldSolidBrep.hxx>
#include <StepShape_ManifoldSurfaceShapeRepresentation.hxx>
#include <StepShape_OpenShell.hxx>
#include <StepShape_OrientedEdge.hxx>
#include <StepShape_ShapeDefinitionRepresentation.hxx>
#include <StepShape_ShellBasedSurfaceModel.hxx>
#include <StepShape_VertexPoint.hxx>
#include <StepToTopoDS_MakeTransformed.hxx>
#include <StepToGeom.hxx>
#include <TCollection_HAsciiString.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace rcv {
namespace {

// The outline is optional. Bound both the worker's detached data and the
// amount of work a renderer would need to expand repeated instances.
constexpr int maxNodes = 30000, maxLines = 350000, maxVisibleLines = 800000;
struct Skip {};
void check(bool ok) {
    if (!ok) throw Skip{};
}

using Rep = Handle(StepRepr_Representation);
using Placement = Handle(StepGeom_Axis2Placement3d);
using Product = Handle(StepBasic_ProductDefinition);
using Link = Handle(StepShape_ContextDependentShapeRepresentation);

bool geometryRep(const Rep& rep) {
    return rep && (rep->IsKind(STANDARD_TYPE(StepShape_AdvancedBrepShapeRepresentation))
                || rep->IsKind(STANDARD_TYPE(StepShape_ManifoldSurfaceShapeRepresentation)));
}

bool valid(const gp_Pnt& p) {
    return std::isfinite(p.SquareDistance(gp_Pnt{}))
        && !Precision::IsInfinite(p.X()) && !Precision::IsInfinite(p.Y()) && !Precision::IsInfinite(p.Z());
}

gp_Pnt point(const Handle(StepGeom_CartesianPoint)& p, double mm) {
    check(p && p->NbCoordinates() == 3);
    gp_Pnt result(p->CoordinatesValue(1)*mm, p->CoordinatesValue(2)*mm, p->CoordinatesValue(3)*mm);
    check(valid(result));
    return result;
}

gp_Dir direction(const Handle(StepGeom_Direction)& d) {
    check(d && d->DirectionRatios() && d->NbDirectionRatios() == 3);
    return {d->DirectionRatiosValue(1), d->DirectionRatiosValue(2), d->DirectionRatiosValue(3)};
}

gp_Ax2 frame(const Placement& p, double mm) {
    check(p && p->HasAxis() && p->HasRefDirection());
    auto z = direction(p->Axis()), x = direction(p->RefDirection());
    check(std::abs(z.Dot(x)) < 1e-6);
    return {point(p->Location(), mm), z, x};
}

struct Child {
    int product;
    gp_Trsf local;
};

struct Part {
    QString name;
    Rep rep, geometry;
    QSet<const StepRepr_RepresentationItem*> axes;
    QVector<Child> children;
    int definition = -1;
    bool hasParent = false, active = false, visited = false;
};

class Outline {
    const Handle(StepData_StepModel) model;
    const QMap<int, double>& units;
    const std::function<bool()>& cancelled;
    const double mm;
    QElapsedTimer timer;
    int visits = 0, lines = 0, expanded = 0, items = 0;
    QHash<int, Part> parts;
    StepPreview preview;
    PreviewTree tree;

    void poll() {
        if ((visits++ & 1023) == 0)
            check(!(cancelled && cancelled()) && timer.elapsed() < 1200);
    }

    void registerPart(const Handle(StepShape_ShapeDefinitionRepresentation)& shape) {
        const auto property = shape->Definition().PropertyDefinition();
        check(property && shape->UsedRepresentation() && parts.size() < maxNodes);
        const Product product = property->Definition().ProductDefinition();
        check(product && product->Formation() && product->Formation()->OfProduct());
        const int id = model->Number(product);
        check(id && !parts.contains(id));
        auto& part = parts[id];
        part.rep = shape->UsedRepresentation();
        const auto name = product->Formation()->OfProduct()->Name();
        if (name && name->Length() <= 512) part.name = QString::fromUtf8(name->ToCString()).trimmed();
        if (part.name.isEmpty()) part.name = QStringLiteral("#%1").arg(model->IdentLabel(product));
        check(part.rep->Items() && part.rep->NbItems() <= maxNodes + 1);
        items += part.rep->NbItems();
        check(items <= 4 * maxNodes);
        for (int i = 1; i <= part.rep->NbItems(); ++i) {
            poll();
            const auto item = part.rep->ItemsValue(i);
            check(bool(item));
            if (item->IsKind(STANDARD_TYPE(StepGeom_Axis2Placement3d))) part.axes.insert(item.get());
            else check(geometryRep(part.rep));
        }
    }

    // STEP writers use both relationship directions. Both axes must belong
    // to their respective representations for this exact product usage.
    void connect(const Link& link, QSet<int>& usages, QSet<int>& transforms) {
        const auto product = link->RepresentedProductRelation();
        const auto relation = Handle(StepRepr_RepresentationRelationshipWithTransformation)::DownCast(
            link->RepresentationRelation());
        check(product && relation && transforms.remove(model->Number(relation)));
        const auto usage = Handle(StepRepr_NextAssemblyUsageOccurrence)::DownCast(
            product->Definition().ProductDefinitionRelationship());
        check(usage && usages.remove(model->Number(usage)) && usage->RelatingProductDefinition()
              && usage->RelatedProductDefinition());
        const int parentId = model->Number(usage->RelatingProductDefinition());
        const int childId = model->Number(usage->RelatedProductDefinition());
        check(parts.contains(parentId) && parts.contains(childId) && parentId != childId);
        auto& parent = parts[parentId];
        auto& child = parts[childId];
        const bool reversed = relation->Rep1() == parent.rep && relation->Rep2() == child.rep;
        check(reversed || (relation->Rep1() == child.rep && relation->Rep2() == parent.rep));
        const auto transform = relation->TransformationOperator().ItemDefinedTransformation();
        check(transform && (reversed ? parent : child).axes.contains(transform->TransformItem1().get())
                        && (reversed ? child : parent).axes.contains(transform->TransformItem2().get()));
        const auto origin = Placement::DownCast(transform->TransformItem1());
        const auto target = Placement::DownCast(transform->TransformItem2());
        const auto from = frame(origin, mm), to = frame(target, mm);
        // Use the STEP reader's public placement operation. Its composition
        // for offset local frames can differ from gp_Trsf::SetDisplacement.
        StepData_Factors factors;
        factors.InitializeFactors(mm, 1., 1.);
        StepToTopoDS_MakeTransformed placed;
        if (!placed.Compute(origin, target, factors)) {
            check(from.Location().IsEqual(to.Location(), 1e-9)
                  && from.Direction().IsEqual(to.Direction(), 1e-12)
                  && from.XDirection().IsEqual(to.XDirection(), 1e-12));
        }
        child.hasParent = true;
        const auto& placement = placed.Transformation();
        parent.children.push_back({childId, reversed ? placement.Inverted() : placement});
    }

    int index() {
        const auto schema = Handle(HeaderSection_FileSchema)::DownCast(
            model->HeaderEntity(STANDARD_TYPE(HeaderSection_FileSchema)));
        check(schema && schema->SchemaIdentifiers() && schema->NbSchemaIdentifiers() == 1);
        const auto name = schema->SchemaIdentifiersValue(1);
        check(name && name->Length() < 256);
        const auto protocol = QByteArray(name->ToCString()).split('{').first().trimmed().toUpper();
        check(protocol == "CONFIG_CONTROL_DESIGN" || protocol == "AUTOMOTIVE_DESIGN");

        QSet<int> usages, transforms;
        QVector<Link> links;
        QHash<int, Rep> bridges;
        for (int i = 1; i <= model->NbEntities(); ++i) {
            poll();
            const auto& entity = model->Value(i);
            check(bool(entity));
            const auto& type = entity->DynamicType();
            if (type == STANDARD_TYPE(StepShape_ShapeDefinitionRepresentation))
                registerPart(Handle(StepShape_ShapeDefinitionRepresentation)::DownCast(entity));
            else if (type == STANDARD_TYPE(StepRepr_NextAssemblyUsageOccurrence))
                usages.insert(i);
            else if (type == STANDARD_TYPE(StepRepr_RepresentationRelationshipWithTransformation)
                     || type == STANDARD_TYPE(StepRepr_ShapeRepresentationRelationshipWithTransformation))
                transforms.insert(i);
            else if (type == STANDARD_TYPE(StepShape_ContextDependentShapeRepresentation))
                links.append(Link::DownCast(entity));
            else if (type == STANDARD_TYPE(StepRepr_ShapeRepresentationRelationship)) {
                // Some writers give a leaf a separate axis-only representation
                // and relate its B-rep in the same coordinate system.
                auto rel = Handle(StepRepr_ShapeRepresentationRelationship)::DownCast(entity);
                auto a = rel->Rep1(), b = rel->Rep2();
                if (geometryRep(a)) std::swap(a, b);
                check(a && a->DynamicType() == STANDARD_TYPE(StepShape_ShapeRepresentation)
                      && geometryRep(b) && !bridges.contains(model->Number(a)));
                bridges.insert(model->Number(a), b);
            }
            check(usages.size() <= maxNodes && transforms.size() <= maxNodes
                  && links.size() <= maxNodes && bridges.size() <= maxNodes);
        }

        for (const auto& link : links) {
            poll();
            connect(link, usages, transforms);
        }
        check(usages.isEmpty() && transforms.isEmpty());
        int root = 0;
        QSet<int> reps;
        for (auto it = parts.begin(); it != parts.end(); ++it) {
            poll();
            auto& part = it.value();
            const int id = model->Number(part.rep);
            check(id && !reps.contains(id) && part.rep->ContextOfItems()
                  && units.contains(model->Number(part.rep->ContextOfItems())));
            reps.insert(id);
            part.geometry = geometryRep(part.rep) ? part.rep : bridges.take(id);
            check(part.children.isEmpty() == bool(part.geometry));
            if (part.geometry)
                check(part.geometry->ContextOfItems()
                      && units.contains(model->Number(part.geometry->ContextOfItems())));
            if (!part.hasParent) {
                check(!root);
                root = it.key();
            }
        }
        check(root && bridges.isEmpty());
        return root;
    }

    // A trimmed spline cannot be drawn from its control polygon. Only take
    // bounded clamped curves whose full OCCT domain matches the edge ends.
    Handle(Geom_BSplineCurve) spline(const Handle(StepGeom_BSplineCurveWithKnots)& source,
                                     const gp_Pnt& a, const gp_Pnt& b) {
        if (!source->ControlPointsList() || !source->Knots() || !source->KnotMultiplicities()) return {};
        const int poles = source->NbControlPointsList(), degree = source->Degree(), n = source->NbKnots();
        if (degree < 1 || degree > 12 || poles <= degree || poles > 64 || n < 2 || n > poles ||
            n != source->NbKnotMultiplicities()) return {};
        int total = 0;
        for (int i = 1; i <= n; ++i) {
            const int m = source->KnotMultiplicitiesValue(i);
            if ((i == 1 || i == n) ? m != degree+1 : (m < 1 || m > degree)) return {};
            total += m;
            if (!std::isfinite(source->KnotsValue(i)) ||
                (i > 1 && source->KnotsValue(i) <= source->KnotsValue(i-1))) return {};
        }
        if (total != poles + degree + 1) return {};
        for (int i = 1; i <= poles; ++i) {
            const auto p = source->ControlPointsListValue(i);
            if (!p || p->NbCoordinates() != 3) return {};
            point(p,mm); // Check finite coordinates before passing poles to OCCT.
        }
        StepData_Factors factors;
        factors.InitializeFactors(mm, 1., 1.);
        const auto curve = StepToGeom::MakeBSplineCurve(source, factors);
        if (!curve || !curve->StartPoint().IsEqual(a,1e-5) || !curve->EndPoint().IsEqual(b,1e-5)) return {};
        return curve;
    }

    void edge(PreviewMesh& mesh, const Handle(StepShape_EdgeCurve)& edge) {
        auto curve = edge->EdgeGeometry();
        if (auto surface = Handle(StepGeom_SurfaceCurve)::DownCast(curve)) curve = surface->Curve3d();
        if (!curve) return;
        const auto circle = Handle(StepGeom_Circle)::DownCast(curve);
        const auto knots = Handle(StepGeom_BSplineCurveWithKnots)::DownCast(curve);
        if (!circle && !knots && !curve->IsKind(STANDARD_TYPE(StepGeom_Line))) return;
        auto start = Handle(StepShape_VertexPoint)::DownCast(edge->EdgeStart());
        auto end = Handle(StepShape_VertexPoint)::DownCast(edge->EdgeEnd());
        if (!start || !end) return;
        if (!edge->SameSense()) std::swap(start, end);
        const auto a = point(Handle(StepGeom_CartesianPoint)::DownCast(start->VertexGeometry()), mm);
        const auto b = point(Handle(StepGeom_CartesianPoint)::DownCast(end->VertexGeometry()), mm);
        auto append = [&](const gp_Pnt& p) { mesh.positions.push_back({p.X(), p.Y(), p.Z()}); };
        const int first = int(mesh.positions.size());
        int count = 1;
        if (knots) {
            if (timer.elapsed() > 700 || lines > maxLines * 3 / 4) return;
            const auto bs = spline(knots,a,b);
            if (!bs) return;
            count = bs->NbPoles() == 2 ? 1 : 4;
            const auto u = bs->FirstParameter(), v = bs->LastParameter();
            append(a);
            for (int j = 1; j < count; ++j) append(bs->Value(std::lerp(u,v,double(j)/count)));
        } else if (circle) {
            constexpr double turn = 2. * std::numbers::pi;
            const auto axis = circle->Position().Axis2Placement3d();
            const double radius = circle->Radius() * mm;
            if (!axis || !axis->HasAxis() || !axis->HasRefDirection()
                    || !std::isfinite(radius) || radius <= 0.) return;
            const gp_Circ c(frame(axis, mm), radius);
            if (c.Distance(a) > 1e-5 || c.Distance(b) > 1e-5) return;
            const double u = ElCLib::Parameter(c, a);
            double span = start == end ? turn : ElCLib::Parameter(c, b) - u;
            if (span < 0.) span += turn;
            if (!std::isfinite(span) || span < 1e-9) return;
            count = std::clamp(int(std::ceil(16. * span / turn)), 2, 16);
            append(a);
            for (int j = 1; j < count; ++j) append(ElCLib::Value(u + span*j/count, c));
        } else {
            if (a.IsEqual(b, 1e-10)) return;
            append(a);
        }
        append(b);
        lines += count;
        check(lines <= maxLines);
        for (int j = first; j < first + count; ++j) mesh.lines.push_back({j, j+1});
    }

    int geometry(const Rep& rep) {
        auto mesh = std::make_shared<PreviewMesh>();
        mesh->partial = true; // Wire outline only, unsupported edge curves are omitted.
        QSet<const StepShape_EdgeCurve*> seen;
        auto shell = [&](const Handle(StepShape_ConnectedFaceSet)& shell) {
            check(shell && (shell->DynamicType() == STANDARD_TYPE(StepShape_ClosedShell)
                            || shell->DynamicType() == STANDARD_TYPE(StepShape_OpenShell))
                  && shell->CfsFaces());
            for (int i = 1; i <= shell->NbCfsFaces(); ++i) {
                poll();
                const auto face = shell->CfsFacesValue(i);
                check(face && face->IsKind(STANDARD_TYPE(StepShape_AdvancedFace)) && face->Bounds());
                for (int j = 1; j <= face->NbBounds(); ++j) {
                    poll();
                    auto bound = face->BoundsValue(j);
                    if (!bound) continue;
                    auto loop = Handle(StepShape_EdgeLoop)::DownCast(bound->Bound());
                    if (!loop || !loop->EdgeList()) continue;
                    for (int k = 1; k <= loop->NbEdgeList(); ++k) {
                        poll();
                        auto item = loop->EdgeListValue(k);
                        if (!item) continue;
                        auto e = Handle(StepShape_EdgeCurve)::DownCast(item->EdgeElement());
                        if (!e || seen.contains(e.get())) continue;
                        check(seen.size() < maxLines);
                        seen.insert(e.get());
                        edge(*mesh, e);
                    }
                }
            }
        };
        check(bool(rep->Items()));
        for (int i = 1; i <= rep->NbItems(); ++i) {
            poll();
            const auto item = rep->ItemsValue(i);
            if (const auto solid = Handle(StepShape_ManifoldSolidBrep)::DownCast(item))
                shell(solid->Outer());
            else if (const auto surfaces = Handle(StepShape_ShellBasedSurfaceModel)::DownCast(item)) {
                check(bool(surfaces->SbsmBoundary()));
                for (int j = 1; j <= surfaces->NbSbsmBoundary(); ++j) {
                    poll();
                    shell(Handle(StepShape_ConnectedFaceSet)::DownCast(surfaces->SbsmBoundaryValue(j).Value()));
                }
            } else check(item && item->IsKind(STANDARD_TYPE(StepGeom_Axis2Placement3d)));
        }
        if (mesh->lines.isEmpty()) mesh.reset();
        else ++preview.ready;
        preview.meshes.push_back(mesh);
        return int(preview.meshes.size()) - 1;
    }

    void visit(int id, int parent, const gp_Trsf& world, int depth) {
        poll();
        auto& part = parts[id];
        check(!part.active && depth < 64 && tree.nodes.size() < maxNodes);
        part.active = part.visited = true;
        PreviewNode node;
        const int index = int(tree.nodes.size());
        node.parent = parent;
        node.id = QStringLiteral("outline/%1").arg(index);
        node.name = part.name;
        for (int k = 0; k < 12; ++k) {
            const auto value = world.Value(k/4 + 1, k%4 + 1);
            check(std::isfinite(value) && !Precision::IsInfinite(value));
            node.world[k] = value;
        }
        if (part.geometry) {
            if (part.definition < 0) part.definition = geometry(part.geometry);
            node.definition = part.definition;
        }
        if (node.definition >= 0 && preview.meshes[node.definition]) {
            const auto& mesh = *preview.meshes[node.definition];
            expanded += int(mesh.lines.size());
            check(expanded <= maxVisibleLines);
            for (const auto& p : mesh.positions) {
                poll();
                const auto q = gp_Pnt(p[0],p[1],p[2]).Transformed(world);
                check(valid(q));
                if (!tree.bounds) tree.bounds = {q.X(), q.Y(), q.Z(), q.X(), q.Y(), q.Z()};
                auto& b = *tree.bounds;
                for (int k = 0; k < 3; ++k) {
                    b[k] = std::min(b[k], q.Coord(k+1));
                    b[k+3] = std::max(b[k+3], q.Coord(k+1));
                }
            }
        }
        tree.nodes.push_back(std::move(node));
        for (const auto& child : part.children)
            visit(child.product, index, world * child.local, depth + 1);
        part.active = false;
    }

public:
    Outline(const Handle(StepData_StepModel)& model, const QMap<int, double>& units,
            const std::function<bool()>& cancelled)
        : model(model), units(units), cancelled(cancelled), mm(units.first()) {}

    StepPreviewPtr run(quint64 generation) {
        timer.start();
        check(model && std::isfinite(mm) && mm > 0.);
        for (double factor : units) {
            poll();
            check(mm == factor);
        }
        visit(index(), -1, {}, 0);
        for (const auto& part : std::as_const(parts)) check(part.visited);
        check(tree.bounds && !(cancelled && cancelled()));
        preview.tree = std::make_shared<PreviewTree>(std::move(tree));
        preview.stage = StepPreview::Stage::Outline;
        preview.generation = generation;
        return std::make_shared<StepPreview>(std::move(preview));
    }
};
}

StepPreviewPtr stepOutline(const STEPControl_Reader& reader, const QMap<int, double>& contextToMm,
                           quint64 generation, const std::function<bool()>& cancelled) {
    if (contextToMm.isEmpty()) return {};
    try {
        return Outline(reader.StepModel(), contextToMm, cancelled).run(generation);
    } catch (const Skip&) {
    } catch (const Standard_Failure&) {
    } catch (const std::bad_alloc&) {
    }
    return {};
}
}
