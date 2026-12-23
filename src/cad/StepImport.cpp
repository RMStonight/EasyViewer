#include "cad/StepImport.h"
#include "cad/BodySelection.h"
#include "core/LocalPath.h"

#include <QByteArrayView>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSet>

#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <Interface_Check.hxx>
#include <Interface_CheckIterator.hxx>
#include <Message_ProgressIndicator.hxx>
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
#include <StepGeom_CartesianPoint.hxx>
#include <StepGeom_GeomRepContextAndGlobUnitAssCtxAndGlobUncertaintyAssCtx.hxx>
#include <StepGeom_GeometricRepresentationContextAndGlobalUnitAssignedContext.hxx>
#include <StepRepr_GlobalUnitAssignedContext.hxx>
#include <StepShape_EdgeCurve.hxx>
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

struct Failure {
    ImportError code;
    QString message;
};

class BreakIndicator final : public Message_ProgressIndicator {
public:
    explicit BreakIndicator(const std::function<bool()>& stop) : stop_(stop) {}

    void reportTransfer(const std::function<void(QString)>& callback) {
        transfer_ = callback;
        sinceUpdate_.start();
    }

    void check() {
        if (UserBreak())
            throw Failure{ImportError::Cancelled, {}};
    }

private:
    bool UserBreak() override { return stop_ && stop_(); }
    void Show(const Message_ProgressScope&, bool) override {
        if (!transfer_) return;
        const auto percent = int(GetPosition() * 100);
        if (percent <= last_ || percent >= 100 || sinceUpdate_.elapsed() < 200) return;
        last_ = percent;
        sinceUpdate_.restart();
        transfer_(QStringLiteral("正在转换 STEP 几何… %1%").arg(percent));
    }
    const std::function<bool()>& stop_;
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

void checkRecords(const Interface_CheckIterator& checks, Document& doc, BreakIndicator& indicator) {
    const Failure invalid{ImportError::InvalidInput, "STEP 中有无法可靠解析的记录，请检查模型或重新导出。"};
    bool warnings = false;
    int degreeUnits = 0, missingCurves = 0;
    for (checks.Start(); checks.More(); checks.Next()) {
        indicator.check();
        const auto& check = checks.Value();
        if (!check)
            throw invalid;
        warnings = warnings || check->NbWarnings() > 0;
        if (!check->NbFails())
            continue;
        // Match both the typed entity and its sole failing field. OCCT can
        // transfer bad coordinates as zeros, so a successful transfer alone
        // does not justify accepting other errors (including global errors).
        if (checks.Number() <= 0 || check->NbFails() != 1 || check->NbWarnings())
            throw invalid;
        const QByteArrayView message(check->CFail(1));
        const auto angle = Handle(ConversionAngle)::DownCast(check->Entity());
        if (angle && message.endsWith("(dimensions) not an Entity")) {
            if (!verifiedDegree(angle))
                throw Failure{ImportError::UnitUnknown, "无法核实 STEP 平面角到弧度的换算，请检查源文件。"};
            ++degreeUnits;
            continue;
        }
        const auto edge = Handle(StepShape_EdgeCurve)::DownCast(check->Entity());
        // A missing or invalid same_sense adds a second failure above.
        if (edge && message.endsWith("(edge_geometry) not an Entity") && !edge->EdgeGeometry()
            && hasCartesianPoint(edge->EdgeStart()) && hasCartesianPoint(edge->EdgeEnd())) {
            ++missingCurves;
            continue;
        }
        throw invalid;
    }
    if (degreeUnits)
        doc.warnings.append(QStringLiteral("%1 处平面角单位缺少量纲引用，已核实度到弧度的换算。").arg(degreeUnits));
    if (missingCurves) {
        doc.complete = false;
        doc.warnings.append(QStringLiteral("%1 条边缺少曲线定义，相关面可能缺失，模型不完整。").arg(missingCurves));
    }
    if (warnings)
        doc.warnings.append("STEP 解析存在警告，请核对源文件。");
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

void readUnits(STEPControl_Reader& reader, Document& doc, BreakIndicator& indicator) {
    // A file-level list alone can hide a missing unit in one subassembly.
    const auto model = reader.StepModel();
    const Failure unknown{ImportError::UnitUnknown, "无法确认 STEP 单位，请按明确单位重新导出。"};
    using ContextWithTolerance = StepGeom_GeomRepContextAndGlobUnitAssCtxAndGlobUncertaintyAssCtx;
    using Context = StepGeom_GeometricRepresentationContextAndGlobalUnitAssignedContext;
    QStringList names;
    for (int i = 1; i <= model->NbEntities(); ++i) {
        if (i % 4096 == 0)
            indicator.check();
        const auto rep = Handle(StepShape_ShapeRepresentation)::DownCast(model->Value(i));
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

class Walker {
public:
    Walker(Document& result, BreakIndicator& indicator, bool large,
           const std::function<void(QString)>& progress)
        : result_(result), indicator_(indicator), large_(large), progress_(progress),
          colors_(XCAFDoc_DocumentTool::ColorTool(result.xde->document->Main())) {}

    void run() {
        sinceUpdate_.start();
        TDF_LabelSequence roots;
        XCAFDoc_DocumentTool::ShapeTool(result_.xde->document->Main())->GetFreeShapes(roots);
        Bnd_Box all;
        for (const auto& root : roots)
            all.Add(visit(root, -1, {}));
        result_.bounds = readBounds(all);
        if (recovered_)
            result_.warnings.append(QStringLiteral("已单独重新剖分 %1 个曲面，原始几何未改变。").arg(recovered_));
        if (omitted_)
            result_.warnings.append(QStringLiteral("有 %1 个曲面无法生成有效显示网格，已排除这些面（按零件定义计）。").arg(omitted_));
        if (empty_)
            result_.warnings.append(QStringLiteral("已跳过 %1 个没有可显示几何的零件实例。").arg(empty_));
        if (!result_.complete) {
            result_.partialMeasurement = true;
            result_.warnings.append("精确测量仅限校验通过的局部几何。整模精确包围盒和剖切已停用，世界包围盒可切换「显示估算」。GLB 仅包含已导入的部分模型。");
        }
    }

private:
    struct Prepared {
        TopoDS_Shape shape;
        qint64 faces = 0;
        qint64 triangles = 0;
        int solids = 0;
        QVector<ShapeColor> styles;
    };

    Prepared definition(const TDF_Label& def, const TopoDS_Shape& shape) {
        Prepared part;
        part.shape = prepare(shape);
        if (part.shape.IsNull()) return part;
        for (TopExp_Explorer it(part.shape, TopAbs_FACE); it.More(); it.Next()) {
            TopLoc_Location loc;
            const auto& mesh = BRep_Tool::Triangulation(TopoDS::Face(it.Current()), loc);
            if (mesh.IsNull() || mesh->NbTriangles() <= 0)
                throw Failure{ImportError::ConversionFailed, "显示网格不完整，请检查模型中的曲面。"};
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

    Bnd_Box visit(const TDF_Label& instance, int parent, const TopLoc_Location& parentWorld) {
        indicator_.check();
        if (path_.size() >= 128 || ++visited_ > 100000)
            throw Failure{ImportError::ResourceLimit, "装配层级过深或实例过多，请拆分后重试。"};
        Occurrence node;
        node.parent = parent;
        node.id = parent < 0 ? entry(instance) : result_.nodes.at(parent).id + '/' + entry(instance);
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
        node.localToWorld = parentWorld * node.localToParent;
        if (!assembly && !localShape.IsNull()) {
            node.shape = localShape.Moved(node.localToWorld);
            Quantity_Color instanceColor;
            if (!node.color && (colors_->GetInstanceColor(node.shape, XCAFDoc_ColorSurf, instanceColor)
                                || colors_->GetInstanceColor(node.shape, XCAFDoc_ColorGen, instanceColor)))
                node.color = instanceColor;
        }
        if (!node.color)
            node.color = colorOf(def);
        if (!node.color && parent >= 0)
            node.color = result_.nodes.at(parent).color;

        const int index = static_cast<int>(result_.nodes.size());
        Bnd_Box box;
        if (assembly) {
            path_.insert(node.definitionId);
            result_.nodes.append(node);
            TDF_LabelSequence children;
            XCAFDoc_ShapeTool::GetComponents(def, children, false);
            for (const auto& child : children) {
                const int childIndex = static_cast<int>(result_.nodes.size());
                const auto childBox = visit(child, index, node.localToWorld);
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
            auto found = prepared_.find(node.definitionId);
            if (found == prepared_.end()) {
                found = prepared_.insert(node.definitionId, definition(def, localShape));
                if (progress_ && sinceUpdate_.elapsed() >= 250) {
                    progress_(QStringLiteral("正在准备显示… 已处理 %1 个零件定义").arg(prepared_.size()));
                    sinceUpdate_.restart();
                }
            }
            const auto& part = found.value();
            const auto& display = part.shape;
            if (!display.IsNull()) {
                node.geometryOmitted = !display.IsSame(localShape);
                if (node.geometryOmitted)
                    node.shape = display.Moved(node.localToWorld);
                // Incomplete documents have no reportable overall extents.
                // Use a display box only for focus. G08 always recomputes
                // eligible local extents from the original B-Rep in Measure.
                if (result_.complete)
                    BRepBndLib::AddOptimal(node.shape, box, false, false);
                else
                    BRepBndLib::Add(node.shape, box);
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
            appendSelectableBodies(result_, std::move(node));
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
                retry.MeshAlgo = IMeshTools_MeshAlgoType_Delabella;
                retry.Relative = false;
                retry.Deflection = .01;
                retry.Angle = .24;
            }
            BRepMesh_IncrementalMesh mesh(face, retry, indicator_.Start());
            indicator_.check();
            if (mesh.IsDone() && triangulated(face)) return true;
        }
        return false;
    }

    TopoDS_Shape prepare(const TopoDS_Shape& shape) {
        if (shape.IsNull()) return {};
        TopExp_Explorer faces(shape, TopAbs_FACE);
        int faceCount = 0;
        for (; faces.More(); faces.Next()) {
            ++faceCount;
            if (!BRep_Tool::IsGeometric(TopoDS::Face(faces.Current())))
                throw Failure{ImportError::UnsupportedGeometry, "存在仅有网格的面，请导出带原始曲面的 STEP。"};
        }
        // The serial loader exclusively owns this definition. Let OCCT
        // parallelize within its algorithms, never across document transfers.
        const bool parallel = faceCount >= 64;
        if (!BRepCheck_Analyzer(shape, false, parallel).IsValid()) {
            result_.complete = false;
            const QString warning = QStringLiteral("存在拓扑异常，请核对受影响的面和实体。");
            if (!result_.warnings.contains(warning))
                result_.warnings.append(warning);
        }
        faces.ReInit();
        if (!faces.More())
            return shape;
        IMeshTools_Parameters params;
        params.InParallel = parallel;
        // On dense assemblies the relative rule over-tessellates thousands
        // of small radii. Use a linear display tolerance in internal mm and
        // an angular limit. All precision calculations use the native shapes.
        params.Relative = !large_;
        params.Deflection = large_ ? .08 : .001;
        params.Angle = large_ ? .40 : .35;
        QElapsedTimer timer;
        timer.start();
        BRepMesh_IncrementalMesh mesh(shape, params, indicator_.Start());
        indicator_.check();
        if (!mesh.IsDone()) {
            result_.complete = false;
            result_.warnings.append("零件网格生成未正常完成，已逐面检查显示结果。");
        }
        TopTools_MapOfShape omitted;
        for (; faces.More(); faces.Next()) {
            const auto& face = TopoDS::Face(faces.Current());
            if (triangulated(face) || omitted.Contains(face)) continue;
            if (retryFace(face)) ++recovered_;
            else omitted.Add(face);
        }
        result_.stepTimings.meshNs += timer.nsecsElapsed();
        if (omitted.IsEmpty()) return shape;
        result_.complete = false;
        omitted_ += omitted.Extent();
        return displayedGeometry(shape, omitted);
    }

    Document& result_;
    BreakIndicator& indicator_;
    bool large_;
    const std::function<void(QString)>& progress_;
    QElapsedTimer sinceUpdate_;
    Handle(XCAFDoc_ColorTool) colors_;
    QSet<QString> path_;
    QMap<QString, Prepared> prepared_;
    int visited_ = 0, recovered_ = 0, omitted_ = 0, empty_ = 0;
};

} // namespace

ImportResult importStep(const QString& path, quint64 generation,
                        const std::function<bool()>& cancelled,
                        const std::function<void(QString)>& progress) {
    try {
        Handle(BreakIndicator) indicator = new BreakIndicator(cancelled);
        const auto stage = [&](const QString& text) {
            if (progress)
                progress(text);
            indicator->check();
        };
        indicator->check();
        stage("正在读取 STEP…");
        QElapsedTimer timer;
        timer.start();
        auto stream = openStream(path);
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
        const auto status = reader.ReadStream("model.step", stream);
        indicator->check();
        if (status != IFSelect_RetDone)
            throw Failure{ImportError::InvalidInput, "STEP 解析失败，请检查文件是否完整。"};

        auto result = std::make_shared<Document>();
        result->generation = generation;
        result->fileName = QFileInfo(path).fileName();
        auto& step = reader.ChangeReader();
        const auto session = step.WS();
        checkRecords(session->ModelCheckList(false), *result, *indicator);
        // STEPCAF may follow file links during Transfer. Reject references on
        // the parsed model, including AP203/214 links, before any transfer.
        STEPConstruct_ExternRefs refs(session);
        refs.LoadExternRefs();
        if (refs.NbExternRefs() > 0)
            throw Failure{ImportError::MissingReference, "不读取外部引用，请将装配合并为单个 STEP。"};
        const int roots = reader.NbRootsForTransfer();
        if (roots == 0)
            throw Failure{ImportError::EmptyModel, "STEP 中未找到几何根节点。"};
        readUnits(step, *result, *indicator);
        const bool large = step.StepModel()->NbEntities() >= 200000;

        auto& times = result->stepTimings;
        times.readNs = timer.nsecsElapsed();
        stage("正在转换到毫米…");
        timer.start();
        result->xde = std::make_shared<XdeStorage>();
        const auto& xde = result->xde->document;
        XCAFDoc_DocumentTool::Set(xde->Main());
        XCAFDoc_DocumentTool::SetLengthUnit(xde, 1., UnitsMethods_LengthUnit_Millimeter);
        step.SetSystemLengthUnit(1.);
        if (large) indicator->reportTransfer(progress);
        const bool transferred = reader.Transfer(xde, indicator->Start());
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

        times.transferNs = timer.nsecsElapsed();
        stage("正在准备显示…");
        timer.start();
        Walker(*result, *indicator, large, progress).run();
        times.extractNs = timer.nsecsElapsed() - times.meshNs;
        indicator->check();
        return {std::move(result), {}};
    } catch (const Failure& e) {
        return {{}, e.message, e.code == ImportError::Cancelled, e.code};
    } catch (const std::bad_alloc&) {
        return {{}, "内存不足，请尝试较小的模型。", false, ImportError::ResourceLimit};
    } catch (const Standard_Failure&) {
        return {{}, "STEP 内核无法解析此模型，请检查源文件。", false, ImportError::ConversionFailed};
    } catch (const std::exception&) {
        return {{}, "STEP 读取异常，请检查文件后重试。", false, ImportError::ConversionFailed};
    }
}

} // namespace rcv
