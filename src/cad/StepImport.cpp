#include "cad/StepTopologyPlan.h"
#include <StepShape_OrientedEdge.hxx>
#include <StepShape_EdgeLoop.hxx>
#include <TransferBRep.hxx>
#include <Transfer_TransientProcess.hxx>
#include <BRepTools.hxx>
#include <QDateTime>
#include <QCryptographicHash>
#include <streambuf>
#ifdef Q_OS_MACOS
#include <malloc/malloc.h>
#endif
#include "core/ImportPolicy.h"
#include "cad/StepMeshPlan.h"
#include "cad/StepPreviewMesh.h"
#include "cad/StepOutline.h"
#include "cad/StepParallel.h"
#include <Standard_OutOfMemory.hxx>
#include "cad/StepImport.h"
#include "cad/BodySelection.h"
#include "core/LocalPath.h"

#include <QByteArrayView>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QScopeGuard>

#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <Interface_Check.hxx>
#include <Interface_CheckIterator.hxx>
#include <Message_ProgressIndicator.hxx>
#include <OSD_Chronometer.hxx>
#include <Precision.hxx>
#include <STEPCAFControl_Reader.hxx>
#include <STEPConstruct_ExternRefs.hxx>
#include <STEPConstruct_UnitContext.hxx>
#include <StepBasic_ConversionBasedUnitAndLengthUnit.hxx>
#include <StepBasic_ConversionBasedUnitAndPlaneAngleUnit.hxx>
#include <StepBasic_MeasureValueMember.hxx>
#include <StepBasic_MeasureWithUnit.hxx>
#include <StepBasic_PlaneAngleMeasureWithUnit.hxx>
#include <StepBasic_SiUnitAndLengthUnit.hxx>
#include <StepBasic_SiUnitAndPlaneAngleUnit.hxx>
#include <StepData_StepModel.hxx>
#include <StepData_UndefinedEntity.hxx>
#include <StepGeom_CartesianPoint.hxx>
#include <StepGeom_GeomRepContextAndGlobUnitAssCtxAndGlobUncertaintyAssCtx.hxx>
#include <StepGeom_GeometricRepresentationContextAndGlobalUnitAssignedContext.hxx>
#include <StepRepr_GlobalUnitAssignedContext.hxx>
#include <StepRepr_SpecifiedHigherUsageOccurrence.hxx>
#include <StepVisual_StyledItem.hxx>
#include <StepRepr_ShapeAspect.hxx>
#include <StepShape_ClosedShell.hxx>
#include <StepShape_EdgeCurve.hxx>
#include <StepShape_Face.hxx>
#include <StepShape_FaceBound.hxx>
#include <StepShape_FaceSurface.hxx>
#include <StepShape_ManifoldSolidBrep.hxx>
#include <StepShape_ShapeRepresentation.hxx>
#include <StepShape_VertexPoint.hxx>
#include <TDF_Tool.hxx>
#include <TDataStd_Name.hxx>
#include <TDocStd_Document.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_MapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Iterator.hxx>
#include <UnitsMethods.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <XSControl_TransferReader.hxx>
#include <XSControl_WorkSession.hxx>

#include <algorithm>
#include <cmath>
#ifdef Q_OS_WIN
#include <filesystem>
#endif
#include <fstream>
#include <numbers>
#include <utility>

namespace rcv {

struct XdeStorage {
    // A document without application registration belongs to this import alone.
    Handle(TDocStd_Document) document = new TDocStd_Document("BinXCAF");
};

namespace {

// Includes OCCT's worker threads. Time spent waiting for memory or being
// descheduled shows up in elapsed time, but not in this process CPU counter.
qint64 processCpuNs() {
    double user = 0, system = 0;
    OSD_Chronometer::GetProcessCPU(user, system);
    return qint64((user + system) * 1e9);
}

// OCCT consumes this input sequentially. Keep one copy even on libc++
// versions whose stringstream copies an rvalue string.
class PreviewBuffer final : public std::streambuf {
public:
    explicit PreviewBuffer(std::string& data) {
        setg(data.data(),data.data(),data.data()+data.size());
    }
};

struct Failure {
    ImportError code;
    QString message;
};

class BreakIndicator final : public Message_ProgressIndicator {
public:
    BreakIndicator(const std::function<bool()>& stop, ImportPolicy* policy) : policy(policy), stop_(stop) {}
    ImportPolicy* policy;
    void gate(const QString& name, quint64 extra) {
        check();
        if (policy && !policy->checkpoint(name, extra)) check();
    }

    void reportTransfer(const std::function<void(QString)>& callback) {
        transfer_ = callback;
        sinceUpdate_.start();
    }

    void check() {
        if (policy && policy->stopped())
            throw Failure{ImportError::ResourceLimit, policy->error()};
        if (UserBreak())
            throw Failure{ImportError::Cancelled, {}};
    }

private:
    bool UserBreak() override { return (policy && policy->stopped()) || (stop_ && stop_()); }
    const std::thread::id owner_=std::this_thread::get_id();
    void Show(const Message_ProgressScope&, bool) override {
        if (policy && std::this_thread::get_id()==owner_ && !policy->pauseIfNeeded()) return;
        if (!transfer_) return;
        const auto percent = int(GetPosition() * 100);
        if (percent <= last_ || percent >= 100 || sinceUpdate_.elapsed() < 200) return;
        last_ = percent;
        sinceUpdate_.restart();
        transfer_(QStringLiteral("正在转换 STEP 几何… %1%").arg(percent));
    }
    std::function<bool()> stop_;
    std::function<void(QString)> transfer_;
    int last_ = 0;
    QElapsedTimer sinceUpdate_;
};

std::ifstream openStream(const QString& path) {
    const QFileInfo info(path);
    const auto suffix = info.suffix().toLower();
    if (suffix != "step" && suffix != "stp")
        throw Failure{ImportError::UnsupportedFormat, "仅支持 STEP / STP，请在原 CAD 中另存为 STEP。"};
    if (!isLocalPath(path) || !info.isFile())
        throw Failure{ImportError::InvalidInput, "请选择可读取的本地文件。"};

#ifdef Q_OS_WIN
    // A narrow Windows file name would depend on the user's ANSI code page.
    const std::filesystem::path native(nativeLocalPath(path).toStdWString());
    std::ifstream stream(native, std::ios::binary | std::ios::ate);
#else
    std::ifstream stream(QFile::encodeName(path).constData(), std::ios::binary | std::ios::ate);
#endif
    if (!stream)
        throw Failure{ImportError::InvalidInput, "无法读取文件，请检查访问权限。"};
    const std::streamoff size = stream.tellg();
    if (size <= 0)
        throw Failure{ImportError::EmptyModel, "文件为空，请重新导出 STEP。"};

    // Reject disguised and truncated Part 21 files before the permissive reader.
    const auto n = std::min<std::streamoff>(size, 4096);
    QByteArray block(n, Qt::Uninitialized);
    stream.seekg(0);
    stream.read(block.data(), n);
    const int start = block.startsWith("\xEF\xBB\xBF") ? 3 : 0;
    const bool header = block.sliced(start).trimmed().startsWith("ISO-10303-21;");
    stream.seekg(size - n);
    stream.read(block.data(), n);
    if (!stream || !header || !block.trimmed().endsWith("END-ISO-10303-21;"))
        throw Failure{ImportError::InvalidInput, "STEP 文件不完整或格式不正确，请检查文件。"};
    stream.seekg(start);
    return stream;
}

using ConversionAngle = StepBasic_ConversionBasedUnitAndPlaneAngleUnit;
constexpr double radiansPerDegree = std::numbers::pi / 180.;

// Some exporters write NAMED_UNIT(*) for a conversion-based plane angle.
// OCCT flags its missing dimensional exponents, yet retains the conversion.
bool verifiedDegree(const Handle(ConversionAngle)& unit) {
    if (!unit->Dimensions().IsNull() || unit->Name().IsNull())
        return false;
    const auto name = QByteArray(unit->Name()->ToCString()).trimmed().toLower();
    if (name != "degree" && name != "degrees" && name != "deg")
        return false;
    const auto factor = Handle(StepBasic_PlaneAngleMeasureWithUnit)::DownCast(unit->ConversionFactor());
    if (!factor || !factor->ValueComponentMember()
        || QByteArrayView(factor->ValueComponentMember()->Name()) != "PLANE_ANGLE_MEASURE")
        return false;
    const auto base = Handle(StepBasic_SiUnitAndPlaneAngleUnit)::DownCast(
        factor->UnitComponent().NamedUnit());
    return base && !base->HasPrefix() && base->Name() == StepBasic_sunRadian
        && qFuzzyCompare(factor->ValueComponent(), radiansPerDegree);
}

bool hasCartesianPoint(const Handle(StepShape_Vertex)& vertex) {
    const auto point = Handle(StepShape_VertexPoint)::DownCast(vertex);
    return point && Handle(StepGeom_CartesianPoint)::DownCast(point->VertexGeometry());
}

StepIssues checkRecords(const Interface_CheckIterator& checks, Document& doc, BreakIndicator& indicator,
                        const Handle(StepData_StepModel)& model) {
    StepIssues issues;
    const Failure invalid{ImportError::InvalidInput, "STEP 中有无法可靠解析的记录，请检查模型或重新导出。"};
    bool warnings = false;
    int degreeUnits = 0, missingCurves = 0, topologyErrors = 0;
    for (checks.Start(); checks.More(); checks.Next()) {
        indicator.check();
        const auto& check = checks.Value();
        if (!check)
            throw invalid;
        warnings = warnings || check->NbWarnings() > 0;
        if (!check->NbFails())
            continue;
        // Match both the typed entity and the failing field. OCCT can
        // transfer bad coordinates as zeros, so a successful transfer alone
        // does not justify accepting other errors (including global errors).
        if (checks.Number() <= 0 || check->NbWarnings())
            throw invalid;
        auto record = [&](StepIssue issue) {
            const int label = model->IdentLabel(check->Entity());
            if (label<=0 || check->NbFails()>4096-topologyErrors
                || !issues.emplace(label,std::move(issue)).second) throw invalid;
            topologyErrors += check->NbFails();
        };
        if (const auto shell = Handle(StepShape_ClosedShell)::DownCast(check->Entity())) {
            // Multiple errors are admissible only in this one list. A null
            // handle by itself cannot tell us the actual referenced type.
            if (!shell->CfsFaces() || shell->NbCfsFaces()>500000 || check->NbFails()>4096-topologyErrors)
                throw invalid;
            StepIssue issue(StepIssue::ShellMember);
            for (int i=1; i<=shell->NbCfsFaces(); ++i) {
                if (i%4096==0) indicator.check();
                if (shell->CfsFacesValue(i)) continue;
                const int failure = int(issue.badFaceSlots.size())+1;
                if (failure>check->NbFails() || QByteArrayView(check->CFail(failure)) !=
                    "Parameter n0." + QByteArray::number(i) + " (face) : Entity has illegal type")
                    throw invalid;
                issue.badFaceSlots.push_back(i);
            }
            if (int(issue.badFaceSlots.size())!=check->NbFails()) throw invalid;
            record(std::move(issue));
            continue;
        }
        if (check->NbFails()!=1) throw invalid;
        const QByteArrayView message(check->CFail(1));
        const auto angle = Handle(ConversionAngle)::DownCast(check->Entity());
        if (angle && message.endsWith("(dimensions) not an Entity")) {
            if (!verifiedDegree(angle))
                throw Failure{ImportError::UnitUnknown, "无法核实 STEP 平面角到弧度的换算，请检查源文件。"};
            ++degreeUnits;
            continue;
        }
        if (Handle(StepShape_OrientedEdge)::DownCast(check->Entity())
            && message.endsWith("(edge_element) : Entity has illegal type")) {
            record(StepIssue::EdgeElement);
            continue;
        }
        if (Handle(StepShape_EdgeLoop)::DownCast(check->Entity())
            && message.endsWith("(oriented_edge) : Entity has illegal type")) {
            record(StepIssue::LoopMember);
            continue;
        }
        const auto edge = Handle(StepShape_EdgeCurve)::DownCast(check->Entity());
        // A missing or invalid same_sense adds a second failure above.
        if (edge && message.endsWith("(edge_geometry) not an Entity") && !edge->EdgeGeometry()
            && hasCartesianPoint(edge->EdgeStart()) && hasCartesianPoint(edge->EdgeEnd())) {
            record(StepIssue::MissingCurve);
            ++missingCurves;
            continue;
        }
        throw invalid;
    }
    if (int(issues.size())>missingCurves) {
        if (warnings || doc.recovery) throw UnsafeTopology{};
        return issues;
    }
    if (doc.recovery && (warnings || missingCurves)) throw UnsafeTopology{};
    if (degreeUnits)
        doc.warnings.append(QStringLiteral("%1 处平面角单位缺少量纲引用，已核实度到弧度的换算。").arg(degreeUnits));
    if (missingCurves) {
        doc.complete = false;
        doc.warnings.append(QStringLiteral("%1 条边缺少曲线定义，相关面可能缺失，模型不完整。").arg(missingCurves));
    }
    if (warnings)
        doc.warnings.append("STEP 解析存在警告，请核对源文件。");
    return {};
}

// OCCT can return a positive length even for a LENGTH_UNIT based on radians,
// or for an INCH label whose conversion factor describes another unit.
QString lengthUnit(const Handle(StepRepr_GlobalUnitAssignedContext)& units,
                   const STEPConstruct_UnitContext& conversion) {
    QString name;
    const double factor = conversion.LengthFactor();
    bool hasAngle = false;
    for (int i = 1; i <= units->NbUnits(); ++i) {
        const auto unit = units->UnitsValue(i);
        // OCCT silently applies the last angle in a conflicting unit list.
        const auto angle = Handle(ConversionAngle)::DownCast(unit);
        if (angle || Handle(StepBasic_SiUnitAndPlaneAngleUnit)::DownCast(unit)) {
            if (hasAngle)
                return {};
            if (angle && !angle->Dimensions() && (!conversion.PlaneAngleDone()
                || !qFuzzyCompare(conversion.PlaneAngleFactor(), radiansPerDegree)))
                return {};
            hasAngle = true;
            continue;
        }
        const auto si = Handle(StepBasic_SiUnitAndLengthUnit)::DownCast(unit);
        const auto custom = Handle(StepBasic_ConversionBasedUnitAndLengthUnit)::DownCast(unit);
        if (si.IsNull() && custom.IsNull())
            continue;
        if (!name.isEmpty())
            return {};
        if (!si.IsNull()) {
            if (si->Name() != StepBasic_sunMetre)
                return {};
            const auto code = UnitsMethods::GetLengthUnitByFactorValue(factor);
            name = code == UnitsMethods_LengthUnit_Undefined
                ? QStringLiteral("%1 mm").arg(factor, 0, 'g', 15)
                : QString::fromLatin1(UnitsMethods::DumpLengthUnit(code));
            continue;
        }
        if (custom->Name().IsNull() || custom->ConversionFactor().IsNull())
            return {};
        const auto base = Handle(StepBasic_SiUnit)::DownCast(
            custom->ConversionFactor()->UnitComponent().NamedUnit());
        if (base.IsNull() || base->Name() != StepBasic_sunMetre)
            return {};
        auto symbol = QByteArray(custom->Name()->ToCString()).trimmed().toLower();
        if (symbol == "inch" || symbol == "inches")
            symbol = "in";
        else if (symbol == "foot" || symbol == "feet")
            symbol = "ft";
        else if (symbol == "millimetre" || symbol == "millimeter")
            symbol = "mm";
        const auto code = UnitsMethods::LengthUnitFromString(symbol.constData(), false);
        if (code == UnitsMethods_LengthUnit_Undefined
            || !qFuzzyCompare(factor, UnitsMethods::GetLengthFactorValue(code)))
            return {};
        name = code == UnitsMethods_LengthUnit_Inch
            ? QStringLiteral("inch") : QString::fromLatin1(UnitsMethods::DumpLengthUnit(code));
    }
    return name;
}

struct StepFeatures {
    bool shuo = false, styles = false, aspects = false;
    void observe(const Handle(Standard_Transient)& entity) {
        if (shuo && styles && aspects) return;
        // A newer or unrecognized STEP entity needs the full reader.
        if (!entity || entity->IsKind(STANDARD_TYPE(StepData_UndefinedEntity))) {
            shuo = styles = aspects = true;
            return;
        }
        shuo = shuo || entity->IsKind(STANDARD_TYPE(StepRepr_SpecifiedHigherUsageOccurrence));
        styles = styles || entity->IsKind(STANDARD_TYPE(StepVisual_StyledItem));
        aspects = aspects || entity->IsKind(STANDARD_TYPE(StepRepr_ShapeAspect));
    }
};

StepFeatures readUnits(STEPControl_Reader& reader, Document& doc, BreakIndicator& indicator, bool transferring) {
    // A file-level list alone can hide a missing unit in one subassembly.
    const auto model = reader.StepModel();
    const Failure unknown{ImportError::UnitUnknown, "无法确认 STEP 单位，请按明确单位重新导出。"};
    using ContextWithTolerance = StepGeom_GeomRepContextAndGlobUnitAssCtxAndGlobUncertaintyAssCtx;
    using Context = StepGeom_GeometricRepresentationContextAndGlobalUnitAssignedContext;
    QStringList names;
    StepFeatures features;
    for (int i = 1; i <= model->NbEntities(); ++i) {
        if (i % 4096 == 0)
            indicator.check();
        const auto& entity = model->Value(i);
        // The diagnostic pass of a recovery checks units but never transfers.
        if (transferring) features.observe(entity);
        const auto rep = Handle(StepShape_ShapeRepresentation)::DownCast(entity);
        if (rep.IsNull())
            continue;
        const auto ctx = rep->ContextOfItems();
        if (ctx.IsNull())
            throw unknown;
        const int index = model->Number(ctx);
        if (doc.contextToMm.contains(index))
            continue;
        auto units = Handle(StepRepr_GlobalUnitAssignedContext)::DownCast(ctx);
        if (const auto a = Handle(ContextWithTolerance)::DownCast(ctx); !a.IsNull())
            units = a->GlobalUnitAssignedContext();
        else if (const auto b = Handle(Context)::DownCast(ctx); !b.IsNull())
            units = b->GlobalUnitAssignedContext();
        STEPConstruct_UnitContext conversion;
        if (units.IsNull() || conversion.ComputeFactors(units) != 0 || !conversion.LengthDone()
            || !std::isfinite(conversion.LengthFactor()) || conversion.LengthFactor() <= 0)
            throw unknown;
        const auto name = lengthUnit(units, conversion);
        if (name.isEmpty())
            throw unknown;
        doc.contextToMm.insert(index, conversion.LengthFactor());
        if (!names.contains(name))
            names.append(name);
    }
    if (names.isEmpty() || doc.contextToMm.empty())
        throw unknown;
    doc.sourceUnit = names.join(" / ");
    if (names.size() > 1)
        doc.warnings.append("文件使用多种长度单位，已由 STEP 读取器按各自上下文转换到 mm。");
    return features;
}

QString entry(const TDF_Label& label) {
    TCollection_AsciiString value;
    TDF_Tool::Entry(label, value);
    return QString::fromLatin1(value.ToCString());
}

QString nameOf(const TDF_Label& label) {
    Handle(TDataStd_Name) attr;
    if (!label.FindAttribute(TDataStd_Name::GetID(), attr))
        return {};
    return QString::fromUtf16(attr->Get().ToExtString(), attr->Get().Length()).trimmed();
}

std::optional<Quantity_Color> colorOf(const TDF_Label& label) {
    Quantity_Color color;
    for (auto type : {XCAFDoc_ColorSurf, XCAFDoc_ColorGen, XCAFDoc_ColorCurv})
        if (XCAFDoc_ColorTool::GetColor(label, type, color))
            return color;
    return {};
}

Bounds readBounds(const Bnd_Box& box) {
    if (box.IsVoid() || box.IsOpen())
        throw Failure{ImportError::EmptyModel, "没有可显示的有限几何。"};
    Bounds b;
    box.Get(b.min[0], b.min[1], b.min[2], b.max[0], b.max[1], b.max[2]);
    for (int axis = 0; axis < 3; ++axis)
        if (!std::isfinite(b.span(axis)) || b.span(axis) < 0
            || Precision::IsInfinite(b.min[axis]) || Precision::IsInfinite(b.max[axis]))
            throw Failure{ImportError::InvalidInput, "模型的几何范围无效。"};
    return b;
}

bool triangulated(const TopoDS_Face& face) {
    TopLoc_Location location;
    const auto& tris = BRep_Tool::Triangulation(face, location);
    return tris && tris->NbNodes() >= 3 && tris->NbTriangles() > 0;
}

// Preserve original B-Rep identities and placements for picking. A solid that
// lost a face must no longer participate in a solid-to-solid distance test.
// TopoDS_Iterator already composes the parent orientation and location.
TopoDS_Shape displayedGeometry(const TopoDS_Shape& shape, const TopTools_MapOfShape& omitted) {
    if (shape.ShapeType() == TopAbs_FACE)
        return omitted.Contains(shape) ? TopoDS_Shape{} : shape;
    if (shape.ShapeType() > TopAbs_FACE)
        return shape;
    QVector<TopoDS_Shape> kept;
    bool changed = false;
    for (TopoDS_Iterator it(shape); it.More(); it.Next()) {
        const auto child = displayedGeometry(it.Value(), omitted);
        changed |= child.IsNull() || !child.IsSame(it.Value());
        if (!child.IsNull()) kept.append(child);
    }
    if (!changed) return shape;
    if (kept.isEmpty()) return {};
    BRep_Builder builder;
    TopoDS_Compound visible;
    builder.MakeCompound(visible);
    for (const auto& child : std::as_const(kept)) builder.Add(visible, child);
    return visible;
}

// Capture provenance before destroying the transfer process. A TShape is a
// definition identity only. The published permission set uses world shapes.
struct PreviewGeometry {
    TopTools_MapOfShape sheets, affected, original, excluded;
    bool traced = false;
    bool uncertain = false;
    static TopoDS_Shape key(const TopoDS_Shape& shape) { return shape.Located({}); }

    static bool intactBounds(const Handle(StepShape_FaceSurface)& face) {
        if (!face->FaceGeometry() || !face->NbBounds()) return false;
        for (int i=1; i<=face->NbBounds(); ++i) {
            const auto bound = face->BoundsValue(i);
            if (!bound || !bound->Bound()) return false;
            const auto loop = Handle(StepShape_EdgeLoop)::DownCast(bound->Bound());
            if (!loop) continue; // e.g. VERTEX_LOOP at a pole
            for (int j=1; j<=loop->NbEdgeList(); ++j) {
                const auto oriented = loop->EdgeListValue(j);
                if (!oriented || !oriented->EdgeElement()) return false;
                const auto edge = Handle(StepShape_EdgeCurve)::DownCast(oriented->EdgeElement());
                if (edge && !edge->EdgeGeometry()) return false;
            }
        }
        return true;
    }

    void bind(const Handle(StepData_StepModel)& model, const Handle(Transfer_TransientProcess)& process,
              const StepTopologyPlan& plan, BreakIndicator& stop) {
        traced = true;
        stop.gate("核验测量来源", 32ull << 20);
        for (int i=1; i<=model->NbEntities(); ++i) {
            if (i%8192==0) stop.check();
            const auto& entity=model->Value(i);
            int id=model->IdentLabel(entity);
            bool sheet=plan.sheets.contains(id);
            if (!sheet && !plan.affectedItems.contains(id)) {
                TopAbs_ShapeEnum type;
                if (const auto edge = Handle(StepShape_EdgeCurve)::DownCast(entity)) {
                    if (!edge->EdgeGeometry()) continue;
                    type = TopAbs_EDGE;
                } else if (const auto face = Handle(StepShape_FaceSurface)::DownCast(entity)) {
                    if (!intactBounds(face)) continue;
                    type = TopAbs_FACE;
                } else if (Handle(StepShape_VertexPoint)::DownCast(entity)) type = TopAbs_VERTEX;
                else if (Handle(StepShape_ManifoldSolidBrep)::DownCast(entity)) type = TopAbs_SOLID;
                else continue;
                const auto shape = TransferBRep::ShapeResult(process,entity);
                if (!shape.IsNull() && shape.ShapeType()==type) original.Add(key(shape));
                continue;
            }
            auto converted=TransferBRep::ShapeResult(process,entity);
            if (converted.IsNull()) { uncertain=true; continue; }
            for (TopExp_Explorer it(converted,TopAbs_FACE); it.More(); it.Next()) {
                auto face=key(it.Current());
                affected.Add(face);
                if (sheet && sheets.Add(face)) {
                    // A recovered sheet can still contain valid-looking
                    // native edges and vertices. Never snap to those either.
                    for (auto type : {TopAbs_EDGE,TopAbs_VERTEX})
                        for (TopExp_Explorer sub(face,type); sub.More(); sub.Next())
                            excluded.Add(key(sub.Current()));
                }
            }
        }
        // If OCCT changed shape identity, validate every open face below.
        uncertain |= size_t(sheets.Extent())!=plan.sheets.size();
    }

    // Assign only after body splitting, so a transformed child cannot inherit
    // a sibling's permissions. A missing link forbids a precise result on the
    // enclosing face/solid, while independently sourced subshapes stay usable.
    bool grant(Occurrence& node, BreakIndicator& stop) const {
        if (node.shape.IsNull()) return false;
        auto allowed = std::make_shared<TopTools_MapOfShape>();
        const auto rigid = [](const TopLoc_Location& placement) {
            const auto& tr = placement.Transformation();
            if (!qFuzzyCompare(tr.ScaleFactor(),1.)) return false;
            for (int i=1; i<=3; ++i) for (int j=1; j<=4; ++j)
                if (!std::isfinite(tr.Value(i,j))) return false;
            return true;
        };
        int visits = 0;
        auto collect = [&](auto&& self, const TopoDS_Shape& s, int depth) -> bool {
            if ((++visits & 4095)==0) stop.check();
            if (depth>=128) return false;
            const auto identity = key(s);
            if (sheets.Contains(identity)) return false;
            const auto type = s.ShapeType();
            const bool target = type==TopAbs_VERTEX || type==TopAbs_EDGE ||
                                type==TopAbs_FACE || type==TopAbs_SOLID;
            bool valid = !excluded.Contains(identity) && (!target || !traced || original.Contains(identity));
            for (TopoDS_Iterator it(s); it.More(); it.Next())
                valid &= self(self,it.Value(),depth+1);
            if (valid && (target || type==TopAbs_COMPOUND || type==TopAbs_COMPSOLID))
                allowed->Add(s);
            return valid;
        };
        const bool all = !uncertain && rigid(node.localToWorld) && rigid(node.shape.Location())
                         && collect(collect,node.shape,0);
        if (all && !node.geometryOmitted) return true;
        node.measurementGeometry = std::move(allowed);
        return !node.measurementGeometry->IsEmpty();
    }
};

bool validSheet(const TopoDS_Face& face) {
    try {
        if (BRepTools::OuterWire(face).IsNull() || !BRepCheck_Analyzer(face,true,false).IsValid()) return false;
        TopLoc_Location loc;
        const auto& mesh=BRep_Tool::Triangulation(face,loc);
        if (!mesh) return false;
        bool area=false;
        for (int i=1;i<=mesh->NbNodes();++i) {
            const auto p=mesh->Node(i).Transformed(loc.Transformation());
            for (int j=1;j<=3;++j)
                if (!std::isfinite(p.Coord(j)) || Precision::IsInfinite(p.Coord(j))) return false;
        }
        for (int i=1;i<=mesh->NbTriangles();++i) {
            int a,b,c;
            mesh->Triangle(i).Get(a,b,c);
            if (std::min({a,b,c})<1 || std::max({a,b,c})>mesh->NbNodes()) return false;
            gp_Vec u(mesh->Node(a),mesh->Node(b)), v(mesh->Node(a),mesh->Node(c));
            if (u.Crossed(v).SquareMagnitude()<=1.e-28) return false;
            area=true;
        }
        return area;
    } catch (const Standard_OutOfMemory&) { throw; }
      catch (const Standard_Failure&) { return false; }
}

class Walker {
public:
    Walker(Document& result, PreviewGeometry& preview, BreakIndicator& indicator, bool large,
           const std::function<void(QString)>& progress)
        : result_(result), preview_(preview), indicator_(indicator), large_(large), progress_(progress),
          colors_(XCAFDoc_DocumentTool::ColorTool(result.xde->document->Main())) {}

    void run(const StepPreviewSink* sink) {
        sinceUpdate_.start();
        TDF_LabelSequence roots;
        XCAFDoc_DocumentTool::ShapeTool(result_.xde->document->Main())->GetFreeShapes(roots);
        if (sink && sink->publish && previewRoom()) stage(roots,*sink);
        Bnd_Box all;
        for (const auto& root : roots)
            all.Add(visit(root, -1, nullptr));
        result_.bounds = readBounds(all);
        if (recovered_)
            result_.warnings.append(QStringLiteral("已单独重新剖分 %1 个曲面，原始几何未改变。").arg(recovered_));
        if (omitted_)
            result_.warnings.append(QStringLiteral("有 %1 个曲面无法生成有效显示网格，已排除这些面（按零件定义计）。").arg(omitted_));
        if (empty_)
            result_.warnings.append(QStringLiteral("已跳过 %1 个没有可显示几何的零件实例。").arg(empty_));
        if (result_.complete) return;
        QElapsedTimer permissions;
        permissions.start();
        int eligible = 0;
        for (auto& node : result_.nodes) {
            indicator_.check();
            if (preview_.grant(node,indicator_)) ++eligible;
        }
        result_.stepTimings.permissionNs = permissions.nsecsElapsed();
        result_.partialMeasurement = eligible > 0;
        if (result_.recovery) {
            const auto& t=*result_.recovery;
            if (!result_.displayFaceCount || !t.affectedInstances || t.retained>t.submitted) throw UnsafeTopology{};
            result_.warnings.prepend(QStringLiteral("部分模型 · %1 处边界错引，%2 条缺曲线边。排除 %3 个边界损坏的面，隔离 %4 个实体、%5 个开壳。"
                "片体候选 %6 面，送入转换 %7 面，确认保留 %8 面。%9 个零件实例标记为不完整。恢复片体仅供查看，不能测量或构造辅助几何。")
                .arg(t.wrongReferences).arg(t.missingCurves).arg(t.badFaces).arg(t.solids).arg(t.openShells)
                .arg(t.candidates).arg(t.submitted).arg(t.retained).arg(t.affectedInstances));
        }
        result_.warnings.append(eligible
            ? QStringLiteral("%1 个叶实例有可测原始几何，精确测量仅限校验通过的局部对象。整模精确包围盒和剖切已停用，世界包围盒可切换「显示估算」。GLB 仅包含已导入的部分模型。").arg(eligible)
            : QStringLiteral("未能核验可测几何，仅供查看。已停用测量和剖切。GLB 仅包含已导入的部分模型。"));
    }

private:
    struct Prepared {
        TopoDS_Shape shape;
        qint64 faces = 0;
        qint64 triangles = 0;
        int solids = 0;
        bool affected = false;
        bool invalid = false, failedBatch = false, omitted = false, reported = false;
        bool incomplete() const { return invalid || failedBatch || omitted; }
        QVector<ShapeColor> styles;
    };

    Prepared definition(const TDF_Label& def, const TopoDS_Shape& shape) {
        Prepared part;
        part.shape = prepare(shape,part);
        if (part.shape.IsNull()) return part;
        for (TopExp_Explorer it(part.shape, TopAbs_FACE); it.More(); it.Next()) {
            TopLoc_Location loc;
            const auto& mesh = BRep_Tool::Triangulation(TopoDS::Face(it.Current()), loc);
            if (mesh.IsNull() || mesh->NbTriangles() <= 0)
                throw Failure{ImportError::ConversionFailed, "显示网格不完整，请检查模型中的曲面。"};
            if (result_.recovery && preview_.affected.Contains(PreviewGeometry::key(it.Current())))
                part.affected=true;
            ++part.faces;
            part.triangles += mesh->NbTriangles();
        }
        for (TopExp_Explorer it(part.shape, TopAbs_SOLID); it.More(); it.Next())
            ++part.solids;
        TDF_LabelSequence labels;
        XCAFDoc_ShapeTool::GetSubShapes(def, labels);
        TopTools_MapOfShape retained;
        const bool filtered = !part.shape.IsSame(shape);
        if (filtered && !labels.IsEmpty()) TopExp::MapShapes(part.shape, retained);
        for (const auto& label : labels) {
            const auto color = colorOf(label);
            const auto subshape = XCAFDoc_ShapeTool::GetShape(label);
            if (color && !subshape.IsNull() && (!filtered || retained.Contains(subshape)))
                part.styles.append({subshape, *color});
        }
        return part;
    }

    Prepared& prepared(const QString& id, const TDF_Label& def, const TopoDS_Shape& shape) {
        auto found = prepared_.find(id);
        if (found == prepared_.end()) {
            QElapsedTimer partTime;
            partTime.start();
            auto& timing = result_.stepTimings;
            const auto check = timing.topologyNs, mesh = timing.meshNs;
            const auto initial = timing.initialMeshNs, retry = timing.retryNs;
            const auto retries = timing.retryFaces, omitted = timing.omitted;
            found = prepared_.insert(id, definition(def, shape));
            ++timing.definitions;
            StepDefinitionTime rec{staging_ ? staging_->ordinal() : sourceOrdinal_ + 1, int(found.value().faces),
                timing.topologyNs - check, timing.meshNs - mesh, partTime.nsecsElapsed(),
                timing.initialMeshNs - initial, timing.retryNs - retry,
                timing.retryFaces - retries, timing.omitted - omitted};
            auto& slow = timing.slowest;
            if (slow.size() < 8 || rec.totalNs > slow.back().totalNs) {
                auto pos = std::lower_bound(slow.begin(), slow.end(), rec,
                    [](const auto& a, const auto& b){ return a.totalNs > b.totalNs; });
                slow.insert(pos, rec);
                if (slow.size() > 8) slow.removeLast();
            }
            if (progress_ && sinceUpdate_.elapsed() >= 250) {
                progress_(QStringLiteral("正在准备显示… 已处理 %1 个零件定义").arg(prepared_.size()));
                sinceUpdate_.restart();
            }
        }
        return found.value();
    }

    struct Description {
        Occurrence node;
        TDF_Label def;
        TopoDS_Shape localShape;
        bool assembly;
    };

    Description describe(const TDF_Label& instance, int parent, const Occurrence* ancestor) {
        indicator_.check();
        if (path_.size() >= 128 || ++visited_ > 100000)
            throw Failure{ImportError::ResourceLimit, "装配层级过深或实例过多，请拆分后重试。"};
        Occurrence node;
        node.parent = parent;
        node.id = ancestor ? ancestor->id + '/' + entry(instance) : entry(instance);
        TDF_Label def = instance;
        for (int hops = 0; XCAFDoc_ShapeTool::IsReference(def); ++hops) {
            TDF_Label next;
            if (hops >= 128 || !XCAFDoc_ShapeTool::GetReferredShape(def, next) || next.IsNull())
                throw Failure{ImportError::MissingReference, "装配引用无效，请导出自包含 STEP。"};
            node.localToParent = node.localToParent * XCAFDoc_ShapeTool::GetLocation(def);
            def = next;
        }
        node.definitionId = entry(def);
        if (path_.contains(node.definitionId))
            throw Failure{ImportError::InvalidInput, "检测到循环装配引用。"};
        if (XCAFDoc_ShapeTool::IsExternRef(def))
            throw Failure{ImportError::MissingReference, "存在外部零件引用，请合并后另存为 STEP。"};

        node.name = nameOf(instance);
        const auto definitionName = nameOf(def);
        bool numeric = false;
        (void)node.name.toInt(&numeric);
        if ((node.name.isEmpty() || node.name.startsWith("=>") || numeric) && !definitionName.isEmpty())
            node.name = definitionName;
        if (node.name.isEmpty())
            node.name = QStringLiteral("未命名 %1").arg(node.definitionId);
        node.color = colorOf(instance);
        const auto localShape = XCAFDoc_ShapeTool::GetShape(def);
        const bool assembly = XCAFDoc_ShapeTool::IsAssembly(def);
        // A definition's shape retains its own location. Only assembly nodes pass
        // that intrinsic placement to children instead of displaying the shape.
        if (assembly && !localShape.IsNull())
            node.localToParent = node.localToParent * localShape.Location();
        node.localToWorld = ancestor ? ancestor->localToWorld * node.localToParent : node.localToParent;
        if (!assembly && !localShape.IsNull()) {
            node.shape = localShape.Moved(node.localToWorld);
            QElapsedTimer clock;
            clock.start();
            Quantity_Color instanceColor;
            if (result_.stepTimings.shuo && !node.color && (colors_->GetInstanceColor(node.shape, XCAFDoc_ColorSurf, instanceColor)
                                || colors_->GetInstanceColor(node.shape, XCAFDoc_ColorGen, instanceColor)))
                node.color = instanceColor;
            result_.stepTimings.styleNs += clock.nsecsElapsed();
        }
        if (!node.color)
            node.color = colorOf(def);
        if (!node.color && ancestor)
            node.color = ancestor->color;
        return {std::move(node),def,localShape,assembly};
    }

    bool previewRoom() const {
        return !indicator_.policy || (indicator_.policy->allowPreview() && indicator_.policy->room() >= (512ull << 20));
    }

    bool collect(const TDF_Label& instance, int parent, const Occurrence* ancestor, StepPreviewPlan& plan) {
        auto [node,def,shape,assembly] = describe(instance,parent,ancestor);
        const int index = plan.append(node,def,shape,assembly);
        if (index < 0 || !previewRoom()) return false;
        if (assembly) {
            path_.insert(node.definitionId);
            TDF_LabelSequence children;
            XCAFDoc_ShapeTool::GetComponents(def,children,false);
            for (const auto& child : children)
                if (!collect(child,index,&node,plan)) return false;
            path_.remove(node.definitionId);
        }
        return true;
    }

    void stage(const TDF_LabelSequence& roots, const StepPreviewSink& sink) {
        QElapsedTimer timer;
        timer.start();
        auto& times = result_.stepTimings;
        StepPreviewPlan plan(sink,result_.generation,[&]{ indicator_.check(); });
        auto reset = qScopeGuard([&]{ path_.clear(); visited_ = 0; staging_ = nullptr; });
        for (const auto& root : roots) {
            if (!collect(root,-1,nullptr,plan)) {
                times.previewScanNs = timer.nsecsElapsed();
                return;
            }
        }
        plan.start();
        times.previewScanNs = timer.nsecsElapsed();
        staging_ = &plan;
        while (const auto* job = plan.next()) {
            const auto& part = prepared(job->id,job->label,job->shape);
            if (!previewRoom()) break;
            timer.start();
            plan.update(part.shape,part.incomplete() || part.affected || preview_.uncertain);
            times.previewCopyNs += timer.nsecsElapsed();
        }
        plan.flush();
    }

    Bnd_Box visit(const TDF_Label& instance, int parent, const Occurrence* ancestor) {
        auto [node,def,localShape,assembly] = describe(instance,parent,ancestor);

        const int index = static_cast<int>(result_.nodes.size());
        Bnd_Box box;
        if (assembly) {
            path_.insert(node.definitionId);
            result_.nodes.append(node);
            TDF_LabelSequence children;
            XCAFDoc_ShapeTool::GetComponents(def, children, false);
            for (const auto& child : children) {
                const int childIndex = static_cast<int>(result_.nodes.size());
                const auto childBox = visit(child, index, &node);
                if (childBox.IsVoid() || result_.nodes.at(childIndex).geometryOmitted)
                    result_.nodes[index].geometryOmitted = true;
                box.Add(childBox);
            }
            path_.remove(node.definitionId);
            if (box.IsVoid()) {
                result_.nodes.removeLast();
                if (children.IsEmpty()) ++empty_;
                result_.complete = false;
                return {};
            }
        } else {
            auto& part = prepared(node.definitionId,def,localShape);
            // Apply failures in source order even when the preview scheduler
            // prepared this definition early. This preserves bounds and warnings.
            if (!part.reported) {
                ++sourceOrdinal_;
                if (part.invalid) {
                    const QString warning = QStringLiteral("存在拓扑异常，请核对受影响的面和实体。");
                    if (!result_.warnings.contains(warning)) result_.warnings.append(warning);
                }
                if (part.failedBatch)
                    result_.warnings.append("零件网格生成未正常完成，已逐面检查显示结果。");
                if (part.incomplete()) result_.complete = false;
                part.reported = true;
            }
            const auto& display = part.shape;
            if (!display.IsNull()) {
                node.geometryOmitted = !display.IsSame(localShape) || part.affected || preview_.uncertain;
                if (node.geometryOmitted && result_.recovery) ++result_.recovery->affectedInstances;
                if (node.geometryOmitted)
                    node.shape = display.Moved(node.localToWorld);
                // Incomplete documents have no reportable overall extents.
                // Use a display box only for focus. G08 always recomputes
                // eligible local extents from the original B-Rep in Measure.
                QElapsedTimer clock;
                clock.start();
                if (result_.complete)
                    BRepBndLib::AddOptimal(node.shape, box, false, false);
                else
                    BRepBndLib::Add(node.shape, box);
                result_.stepTimings.boundsNs += clock.nsecsElapsed();
            }
            if (box.IsVoid()) {
                ++empty_;
                result_.complete = false;
                return {};
            }
            node.subshapeColors.reserve(part.styles.size());
            for (const auto& style : part.styles)
                node.subshapeColors.append({style.shape.Moved(node.localToWorld), style.color});
            result_.solids += part.solids;
            result_.displayFaceCount += part.faces;
            node.displayTriangleCount = part.triangles;
            result_.displayTriangleCount += part.triangles;
            const bool splitPreview=node.geometryOmitted && !preview_.uncertain;
            appendSelectableBodies(result_, std::move(node));
            // Splitting a mixed definition must not label an intact sibling
            // solid as missing just because some other body became sheets.
            if (splitPreview) for (int i=index+1;i<result_.nodes.size();++i) {
                auto& child=result_.nodes[i];
                // displayedGeometry demotes a solid that lost any face to a
                // compound. Only surviving solids can safely clear that flag.
                if (!display.IsSame(localShape) && child.shape.ShapeType()!=TopAbs_SOLID) continue;
                child.geometryOmitted=false;
                for (TopExp_Explorer it(child.shape,TopAbs_FACE);it.More();it.Next()) {
                    if (preview_.affected.Contains(PreviewGeometry::key(it.Current()))) {
                        child.geometryOmitted=true;
                        break;
                    }
                }
            }
        }
        result_.nodes[index].bounds = readBounds(box);
        return box;
    }

    bool retryFace(const TopoDS_Face& face) {
        // A coarse polygon may self-intersect even for a valid analytic wire.
        // Retry just this face, with a finer boundary and an alternate mesher.
        IMeshTools_Parameters retry;
        retry.Relative = true;
        retry.Deflection = .0002;
        retry.Angle = .16;
        retry.AdjustMinSize = true;
        for (int pass = 0; pass < 2; ++pass) {
            indicator_.check();
            if (pass) {
                ++result_.stepTimings.secondAttempts;
                retry.MeshAlgo = IMeshTools_MeshAlgoType_Delabella;
                retry.Relative = false;
                retry.Deflection = .01;
                retry.Angle = .24;
            }
            indicator_.gate("重试曲面", 128ull << 20);
            BRepMesh_IncrementalMesh mesh(face, retry, indicator_.Start());
            indicator_.check();
            if (mesh.IsDone() && triangulated(face)) return true;
        }
        return false;
    }

    TopoDS_Shape prepare(const TopoDS_Shape& shape, Prepared& part) {
        if (shape.IsNull()) return {};
        TopExp_Explorer faces(shape, TopAbs_FACE);
        int faceCount = 0;
        for (; faces.More(); faces.Next()) {
            if ((++faceCount & 1023) == 0) indicator_.check();
            if (!BRep_Tool::IsGeometric(TopoDS::Face(faces.Current())))
                throw Failure{ImportError::UnsupportedGeometry, "存在仅有网格的面，请导出带原始曲面的 STEP。"};
        }
        // The serial loader exclusively owns this definition. Let OCCT
        // parallelize within its algorithms, never across document transfers.
        auto* policy = indicator_.policy;
        if (policy) policy->beginDefinition();
        if (faceCount >= 64) indicator_.gate("检查拓扑", stepBatchEstimate(StepOperation::Check, faceCount));
        auto& stats = result_.stepTimings;
        QElapsedTimer check;
        check.start();
        bool valid = false;
        const auto workers = runStepBatch(policy, faceCount, StepOperation::Check, [&](bool parallel) {
            const BRepCheck_Analyzer checkShape(shape, false, parallel);
            valid = checkShape.IsValid();
            if (!valid) {
                for (auto type : {TopAbs_FACE, TopAbs_SOLID}) {
                    for (TopExp_Explorer it(shape,type); it.More(); it.Next()) {
                        indicator_.check();
                        if (!checkShape.IsValid(it.Current()))
                            preview_.excluded.Add(PreviewGeometry::key(it.Current()));
                    }
                }
            }
        });
        stats.checkWorkers = std::max(stats.checkWorkers, workers);
        ++stats.checkLimits[workers];
        stats.topologyNs += check.nsecsElapsed();
        indicator_.check();
        part.invalid = !valid;
        indicator_.check();
        faces.ReInit();
        if (!faces.More())
            return shape;
        IMeshTools_Parameters params;
        // On dense assemblies the relative rule over-tessellates thousands
        // of small radii. Use a linear display tolerance in internal mm and
        // an angular limit. All precision calculations use the native shapes.
        params.Relative = !large_;
        params.Deflection = large_ ? .08 : .001;
        params.Angle = large_ ? .40 : .35;
        QElapsedTimer timer;
        timer.start();
        bool success = true;
        auto process = [&](const TopoDS_Shape& batch, int count) {
            indicator_.gate("生成网格", policy ? policy->meshEstimate(count) : 0);
            const auto before = policy ? systemMemory().footprint : 0;
            ++stats.batches;
            stats.largestBatch = std::max(stats.largestBatch, count);
            if (progress_ && sinceUpdate_.elapsed() >= 200) {
                progress_(QStringLiteral("正在生成显示网格… 第 %1 批").arg(stats.batches));
                sinceUpdate_.restart();
            }
            QElapsedTimer initial;
            initial.start();
            const int limit = runStepBatch(policy, count, StepOperation::Mesh, [&](bool parallel) {
                params.InParallel = parallel;
                BRepMesh_IncrementalMesh mesh(batch, params, indicator_.Start());
                if (!mesh.IsDone()) {
                    ++stats.failedBatches;
                    success = false;
                }
            });
            stats.initialMeshNs += initial.nsecsElapsed();
            indicator_.check();
            stats.meshWorkers = std::max(stats.meshWorkers, limit);
            ++stats.meshLimits[limit];
            if (policy && (!stats.minRoom || policy->room() < stats.minRoom)) stats.minRoom = policy->room();
            if (policy && count >= 64) {
                quint64 triangles = 0;
                for (TopExp_Explorer it(batch, TopAbs_FACE); it.More(); it.Next()) {
                    TopLoc_Location loc;
                    const auto& tri = BRep_Tool::Triangulation(TopoDS::Face(it.Current()), loc);
                    if (tri) triangles += tri->NbTriangles();
                }
                const auto after = systemMemory().footprint;
                policy->observeBatch(count, triangles, after > before ? after - before : 0);
            }
        };
        if (shape.ShapeType() == TopAbs_COMPOUND && faceCount > 850) {
            const auto groups = meshGroups(shape, [&] { indicator_.check(); });
            meshBatches(groups, faceCount, [&] {
                return policy ? policy->batchTarget() : 850;
            }, process);
        } else process(shape, faceCount);
        part.failedBatch = !success;
        TopTools_MapOfShape omitted;
        QElapsedTimer sincePreview;
        qint64 previewNs = 0;
        int inspected = 0, lastRecovered = -1;
        for (; faces.More(); faces.Next()) {
            const auto& face = TopoDS::Face(faces.Current());
            indicator_.check();
            ++inspected;
            if (triangulated(face) || omitted.Contains(face)) continue;
            if (staging_) {
                if (!sincePreview.isValid()) {
                    staging_->flush(); // finish all other pending parts before the slow tail
                    sincePreview.start();
                }
                if (progress_ && sinceUpdate_.elapsed() >= 500) {
                    progress_(QStringLiteral("正在逐面补充显示网格… 已检查 %1 / %2 个面")
                        .arg(inspected - 1).arg(faceCount));
                    sinceUpdate_.restart();
                }
                if (sincePreview.elapsed() >= 1500 && previewRoom() && lastRecovered != recovered_) {
                    QElapsedTimer copy;
                    copy.start();
                    // A recovered sheet has no display permission until validSheet below.
                    staging_->update(shape,true,[&](const TopoDS_Shape& item) {
                        return !result_.recovery || (!preview_.uncertain
                            && !preview_.sheets.Contains(PreviewGeometry::key(item)));
                    });
                    staging_->flush();
                    previewNs += copy.nsecsElapsed();
                    lastRecovered = recovered_;
                    sincePreview.restart();
                }
            }
            ++stats.retryFaces;
            QElapsedTimer retry;
            retry.start();
            if (retryFace(face)) { ++recovered_; ++stats.recovered; }
            else omitted.Add(face);
            stats.retryNs += retry.nsecsElapsed();
        }
        for (faces.ReInit(); faces.More(); faces.Next()) {
            const auto& face = TopoDS::Face(faces.Current());
            if (!triangulated(face)) omitted.Add(face);
        }
        if (result_.recovery) {
            indicator_.gate("核验预览面", 16ull << 20);
            for (TopExp_Explorer it(shape,TopAbs_FACE,TopAbs_SOLID);it.More();it.Next()) {
                indicator_.check();
                const auto& f=TopoDS::Face(it.Current());
                if (omitted.Contains(f)) continue;
                bool sheet=preview_.sheets.Contains(PreviewGeometry::key(f));
                if ((sheet || preview_.uncertain) && !validSheet(f)) omitted.Add(f);
                else if (sheet) ++result_.recovery->retained;
            }
        }
        stats.omitted += omitted.Extent();
        stats.meshNs += timer.nsecsElapsed() - previewNs;
        stats.previewCopyNs += previewNs;
        if (omitted.IsEmpty()) return shape;
        part.omitted = true;
        omitted_ += omitted.Extent();
        return displayedGeometry(shape, omitted);
    }

    Document& result_;
    PreviewGeometry& preview_;
    BreakIndicator& indicator_;
    bool large_;
    const std::function<void(QString)>& progress_;
    QElapsedTimer sinceUpdate_;
    Handle(XCAFDoc_ColorTool) colors_;
    QSet<QString> path_;
    QMap<QString, Prepared> prepared_;
    StepPreviewPlan* staging_ = nullptr;
    int sourceOrdinal_ = 0;
    int visited_ = 0, recovered_ = 0, omitted_ = 0, empty_ = 0;
};

} // namespace

ImportResult importStep(const QString& path, quint64 generation,
                        const std::function<bool()>& cancelled,
                        const std::function<void(QString)>& progress, ImportPolicy* policy,
                        const StepPreviewSink* sink) {
    try {
        primeImportCpu();
        Handle(BreakIndicator) indicator = new BreakIndicator(cancelled, policy);
        const auto stage = [&](const QString& text) {
            if (progress)
                progress(text);
            indicator->check();
        };
        indicator->check();
        stage("正在读取 STEP…");
        QElapsedTimer timer;
        timer.start();
        auto result = std::make_shared<Document>();
        result->guardedDisplay = policy != nullptr;
        auto& times = result->stepTimings;
        QElapsedTimer phase;
        qint64 cpu = processCpuNs();
        auto releasePolicy = qScopeGuard([&]{ if (policy) policy->setTransferring(false); });
        bool large = false;
        PreviewGeometry preview;
        StepTopologyPlan plan;
        StepIssues issues;
        int originalRoots=0;
        QString originalUnit;
        QByteArray sourceDigest;
        QFileInfo initial(path);
        const auto stamp=initial.lastModified();
        const auto bytes=initial.size();
        auto unchanged=[&] {
            QFileInfo now(path);
            if (bytes!=now.size() || stamp!=now.lastModified()) throw UnsafeTopology{};
        };
        for (int pass=0;pass<2;++pass) {
            auto stream = openStream(path);
            if (pass) {
                stage("正在核对 STEP 错误边界…");
                phase.start();
#ifdef Q_OS_MACOS
                // Return free allocator pages after the failed session is
                // destroyed, before allocating the recovery input.
                if (policy) malloc_zone_pressure_relief(nullptr,0);
#endif
                unchanged();
                if (bytes<=0 || bytes>(320ll<<20)) throw UnsafeTopology{};
                indicator->gate("检查边界",quint64(bytes)*2+(192ull<<20));
                const auto start=stream.tellg();
                if (start<0 || start>=bytes) throw UnsafeTopology{};
                std::string raw(size_t(bytes-start),' ');
                if (!stream.read(raw.data(),raw.size())) throw UnsafeTopology{};
                sourceDigest=QCryptographicHash::hash(QByteArrayView(raw),QCryptographicHash::Sha256);
                // Diagnostic rollback switches can only make the reader stricter.
                const auto mode=qgetenv("EASYVIEWER_STEP_RECOVERY");
                if (mode=="off") throw UnsafeTopology{};
                plan=isolateTopology(std::move(raw),issues,[&]{indicator->check();},mode!="solid");
                times.isolateNs = phase.nsecsElapsed();
                unchanged();
                indicator->gate("重读局部模型",(128ull<<20)+quint64(bytes)*7);
                const auto firstPass = times;
                *result=Document{};
                times = firstPass;
                result->guardedDisplay=policy!=nullptr;
                result->complete=false;
                auto& t=result->recovery.emplace();
                for (const auto& [id,issue]:issues) {
                    if (issue.kind==StepIssue::MissingCurve) ++t.missingCurves;
                    else if (issue.kind==StepIssue::ShellMember) t.wrongReferences += int(issue.badFaceSlots.size());
                    else ++t.wrongReferences;
                }
                if (plan.closedShells) {
                    result->warnings.append(QStringLiteral("已隔离 %1 个面列表误指向边环的闭壳。按原始边配对和连通性找回 %2 个失去引用的面，作为片体候选。")
                                            .arg(plan.closedShells).arg(plan.detachedFaces));
                    if (plan.nestedEdges)
                        result->warnings.append(QStringLiteral("另有 %1 处有向边嵌套引用，已排除相关面。").arg(plan.nestedEdges));
                }
                t.badFaces=plan.badFaces;
                t.solids=plan.solids;
                t.openShells=plan.openShells;
                t.candidates=plan.candidates;
                t.submitted=int(plan.sheets.size());
                stage("正在重读 STEP 部分预览…");
            }
            STEPCAFControl_Reader reader;
            reader.SetNameMode(true);
            reader.SetColorMode(true);
            reader.SetSHUOMode(true);
            // Avoid extra XDE passes for metadata the viewer never consumes.
            reader.SetLayerMode(false);
            reader.SetPropsMode(false);
            reader.SetMetaMode(false);
            reader.SetProductMetaMode(false);
            reader.SetGDTMode(false);
            reader.SetMatMode(false);
            reader.SetViewMode(false);
            // Do not pass the original file name or a base directory to OCCT.
            auto read = [&] {
                if (!pass) return reader.ReadStream("model.step",stream);
                PreviewBuffer buffer(plan.stream);
                std::istream filtered(&buffer);
                return reader.ReadStream("model.step",filtered);
            };
            phase.start();
            const auto status=read();
            (pass ? times.reparseNs : times.parseNs) = phase.nsecsElapsed();
            if (pass) std::string{}.swap(plan.stream);
#ifdef Q_OS_MACOS
            if (policy) malloc_zone_pressure_relief(nullptr,0);
#endif
            indicator->check();
            if (status != IFSelect_RetDone)
                throw Failure{ImportError::InvalidInput, "STEP 解析失败，请检查文件是否完整。"};

            result->generation = generation;
            result->fileName = QFileInfo(path).fileName();
            phase.start();
            auto& step = reader.ChangeReader();
            const auto session = step.WS();
            auto detected=checkRecords(session->ModelCheckList(false), *result, *indicator, step.StepModel());
            // STEPCAF may follow file links during Transfer. Reject references on
            // the parsed model, including AP203/214 links, before any transfer.
            STEPConstruct_ExternRefs refs(session);
            refs.LoadExternRefs();
            if (refs.NbExternRefs() > 0)
                throw Failure{ImportError::MissingReference, "不读取外部引用，请将装配合并为单个 STEP。"};
            const int roots = reader.NbRootsForTransfer();
            if (roots == 0)
                throw Failure{ImportError::EmptyModel, "STEP 中未找到几何根节点。"};
            const auto features = readUnits(step, *result, *indicator, detected.empty());
            times.validationNs += phase.nsecsElapsed();
            if (!detected.empty()) {
                issues=std::move(detected);
                originalRoots=roots;
                originalUnit=result->sourceUnit;
                continue; // Release the original session before indexing.
            }
            if (pass && (roots!=originalRoots || result->sourceUnit!=originalUnit)) throw UnsafeTopology{};
            times.entities = step.StepModel()->NbEntities();
            large = times.entities >= 200000;
            const auto transferEstimate = (128ull << 20) + quint64(times.entities) * 256;
            if (large && !pass && sink && sink->publish &&
                (!policy || (policy->allowPreview() && policy->room() >= transferEstimate + (192ull << 20)))) {
                stage("正在准备 STEP 轮廓…");
                phase.start();
                const auto outline = stepOutline(step, result->contextToMm, generation, [&] {
                    return (cancelled && cancelled()) || (policy && policy->stopped());
                });
                times.outlineNs = phase.nsecsElapsed();
                indicator->check();
                if (outline) sink->publish(outline);
            }
            // Skip only passes with no matching typed entity. Keep the STEP
            // kernel's precision, wire repair, pcurve and same-parameter rules.
            times.shuo = features.shuo;
            times.styles = features.styles;
            times.aspects = features.aspects;
            reader.SetSHUOMode(features.shuo);
            reader.SetColorMode(features.styles);
            if (!features.aspects) step.StepModel()->InternalParameters.ReadShapeAspect = false;

            times.readNs = timer.nsecsElapsed();
            times.readCpuNs = processCpuNs() - cpu;
            stage("正在转换到毫米…");
            indicator->gate("转换 STEP", transferEstimate);
            timer.start();
            cpu = processCpuNs();
            result->xde = std::make_shared<XdeStorage>();
            const auto& xde = result->xde->document;
            XCAFDoc_DocumentTool::Set(xde->Main());
            XCAFDoc_DocumentTool::SetLengthUnit(xde, 1., UnitsMethods_LengthUnit_Millimeter);
            step.SetSystemLengthUnit(1.);
            if (large) indicator->reportTransfer(progress);
            if (policy) policy->setTransferring(true);
            const auto preTransfer = systemMemory();
#ifdef Q_OS_WIN
            times.transferStart = preTransfer;
#endif
            times.preTransferFootprintBytes = preTransfer.footprint;
            phase.start();
            const bool transferred = reader.Transfer(xde, indicator->Start());
            times.convertNs = phase.nsecsElapsed();
            // Record cumulative peaks before binding and disposing the XDE reader.
            const auto atTransfer = systemMemory();
#ifdef Q_OS_WIN
            times.transferEnd = atTransfer;
#endif
            times.convertFootprintBytes = atTransfer.footprint;
            times.convertPeakBytes = atTransfer.footprintPeak;
            times.convertRssPeakBytes = atTransfer.rssPeak;
            indicator->reportTransfer({});
            indicator->check();
            if (!transferred || step.NbShapes() == 0)
                throw Failure{ImportError::ConversionFailed, "STEP 转换失败，请检查原始几何。"};
            double unit = 0;
            if (!XCAFDoc_DocumentTool::GetLengthUnit(xde, unit, UnitsMethods_LengthUnit_Millimeter)
                || unit != 1. || step.SystemLengthUnit() != 1.)
                throw Failure{ImportError::UnitUnknown, "无法确认转换后的模型单位。"};
            const auto checks = session->TransferReader()->LastCheckList().Status();
            if (checks == Interface_CheckFail || step.NbShapes() < roots) {
                result->complete = false;
                result->warnings.append("部分 STEP 几何未能完整转换，请核对缺失的零件或曲面。");
            } else if (checks == Interface_CheckWarning) {
                result->warnings.append("STEP 转换存在警告，请核对原始几何。");
            }

            if (!result->complete) {
                phase.start();
                preview.bind(step.StepModel(),session->TransferReader()->TransientProcess(),plan,*indicator);
                times.bindNs = phase.nsecsElapsed();
            }
#ifdef Q_OS_WIN
            times.releaseStart = systemMemory();
            times.beforeRelease = times.releaseStart.footprint;
#else
            if (policy) times.beforeRelease = systemMemory().footprint;
#endif
            phase.start();
            break;
        }
#ifdef Q_OS_MACOS
        // Release the transfer graph's allocator pages before preparing
        // display geometry, when they no longer overlap the live XDE graph.
        if (policy) malloc_zone_pressure_relief(nullptr, 0);
#endif
        times.releaseNs = phase.nsecsElapsed();
#ifdef Q_OS_WIN
        times.releaseEnd = systemMemory();
        times.afterRelease = times.releaseEnd.footprint;
#endif
        if (policy) {
            policy->setTransferring(false);
            releasePolicy.dismiss();
            times.limitedTransfer = policy->limitedTransfer();
#ifndef Q_OS_WIN
            times.afterRelease = systemMemory().footprint;
#endif
        }
        times.transferNs = timer.nsecsElapsed();
        times.transferCpuNs = processCpuNs() - cpu;
        stage("正在准备显示…");
        indicator->gate("提取装配", 128ull << 20);
        timer.start();
        cpu = processCpuNs();
        Walker(*result, preview, *indicator, large, progress).run(sink);
#ifdef Q_OS_WIN
        times.afterMesh = systemMemory();
#endif
        if (result->recovery) {
            phase.start();
            indicator->gate("核对源文件", 8ull << 20);
            unchanged();
            auto input=openStream(path);
            QCryptographicHash hash(QCryptographicHash::Sha256);
            QByteArray chunk(1024*1024,Qt::Uninitialized);
            while (input) {
                indicator->check();
                input.read(chunk.data(),chunk.size());
                hash.addData(QByteArrayView(chunk.constData(),input.gcount()));
            }
            if (!input.eof() || hash.result()!=sourceDigest) throw UnsafeTopology{};
            unchanged();
            times.verifyNs = phase.nsecsElapsed();
        }
        times.extractNs = timer.nsecsElapsed() - times.meshNs;
        times.prepareCpuNs = processCpuNs() - cpu;
        indicator->check();
        if (policy) {
            times.preflightNs = policy->preflightNs;
            times.pausedMs = policy->waitedMs;
            times.sourceEstimate = policy->sourceEstimate;
            times.reducedForPressure = policy->reduced();
        }
        return {std::move(result), {}};
    } catch (const UnsafeTopology&) {
        return {{}, "STEP 边界校验失败。无法安全隔离错误引用或源文件已变化，请检查实体并重新导出。", false, ImportError::UnsafeBoundary};
    } catch (const Failure& e) {
        return {{}, e.message, e.code == ImportError::Cancelled, e.code};
    } catch (const std::bad_alloc&) {
        return {{}, "内存不足，请尝试较小的模型。", false, ImportError::ResourceLimit};
    } catch (const Standard_OutOfMemory&) {
        return {{}, "STEP 几何内存分配失败。", false, ImportError::ResourceLimit};
    } catch (const Standard_Failure&) {
        return {{}, "STEP 内核无法解析此模型，请检查源文件。", false, ImportError::ConversionFailed};
    } catch (const std::exception&) {
        return {{}, "STEP 读取异常，请检查文件后重试。", false, ImportError::ConversionFailed};
    }
}

} // namespace rcv
