#include "cad/StepTopologyPlan.h"
#include "cad/GlbImport.h"
#include "cad/GlbExport.h"
#include "cad/Measure.h"
#include "cad/Construction.h"
#include "cad/Import.h"
#include "core/LocalPath.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSet>
#include <QTemporaryDir>

#include <BRepAdaptor_Surface.hxx>
#include <BRep_Builder.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRep_Tool.hxx>
#include <Precision.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <TDocStd_Document.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>

#include <algorithm>
#include <numeric>
#include <cmath>
#include <iostream>
#include <numbers>
#include <sstream>
#include <stdexcept>
#ifdef Q_OS_WIN
#include <cstdio>
#include <share.h>
#endif

namespace {

using namespace rcv;

void require(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

bool nearlyEqual(double a, double b) {
    return std::abs(a - b) < 1e-6;
}

DocumentPtr load(const QString& path, quint64 generation) {
    QStringList stages;
    const auto result = importStep(path, generation, {}, [&](QString stage) { stages << stage; });
    require(result.document && result.error.isEmpty() && !result.cancelled
            && result.code == ImportError::None, "STEP import failed");
    const auto& doc = *result.document;
    require(doc.generation == generation && doc.complete && doc.xde && !doc.nodes.empty(),
            "incomplete snapshot");
    require(!stages.isEmpty() && doc.internalUnit == "mm" && !doc.contextToMm.isEmpty(),
            "missing progress or length unit evidence");
    const auto& t = doc.stepTimings;
    require(t.parseNs > 0 && t.reparseNs == 0 && t.validationNs > 0 &&
            t.readNs >= t.parseNs + t.validationNs && t.convertNs > 0 &&
            t.transferNs >= t.convertNs + t.releaseNs && t.extractNs >= t.topologyNs &&
            t.meshNs >= t.initialMeshNs + t.retryNs && (!t.batches || t.initialMeshNs > 0) &&
            t.retryFaces >= t.recovered && t.retryFaces >= t.secondAttempts && t.failedBatches <= t.batches &&
            t.batches == std::accumulate(t.meshLimits.cbegin(), t.meshLimits.cend(), 0) &&
            (t.meshLimits.empty() || (t.meshLimits.firstKey() >= 1 && t.meshLimits.lastKey() == t.meshWorkers)) &&
            (t.checkLimits.empty() || (t.checkLimits.firstKey() >= 1 && t.checkLimits.lastKey() == t.checkWorkers)) &&
            t.definitions > 0 && !t.slowest.empty() && t.slowest.size() <= 8 &&
            std::is_sorted(t.slowest.cbegin(), t.slowest.cend(),
                [](const auto& a, const auto& b) { return a.totalNs > b.totalNs; }),
            "inconsistent STEP stage accounting");
    return result.document;
}

void reject(const QString& path, ImportError expected) {
    const auto result = importStep(path, 10);
    require(!result.document && !result.error.isEmpty() && !result.cancelled
            && result.code == expected, "invalid input did not produce the expected error");
}

QString writeFile(const QTemporaryDir& dir, const QString& name, const QByteArray& bytes) {
    QFile file(dir.filePath(name));
    require(file.open(QIODevice::WriteOnly | QIODevice::NewOnly) && file.write(bytes) == bytes.size(),
            "temporary input creation");
    return file.fileName();
}

QByteArray writeShape(const TopoDS_Shape& shape, bool external = false) {
    Handle(TDocStd_Document) xde = new TDocStd_Document("BinXCAF");
    XCAFDoc_DocumentTool::Set(xde->Main());
    XCAFDoc_DocumentTool::ShapeTool(xde->Main())->AddShape(shape, false);
    STEPCAFControl_Writer writer;
    require(writer.Transfer(xde, STEPControl_AsIs, external ? "child_" : nullptr),
            "generate STEP control model");
    // In multi-file mode only serialize the root, leaving the child deliberately absent.
    std::ostringstream out;
    require(writer.ChangeWriter().WriteStream(out) == IFSelect_RetDone, "serialize STEP root");
    return QByteArray::fromStdString(out.str());
}

void testDegreeUnits(const QTemporaryDir& dir) {
    // Make the cone's angle depend on the unit conversion as well as testing
    // the length context. Keep the OCCT-generated source in memory.
    auto degrees = writeShape(BRepPrimAPI_MakeCone(20., 10., 10.).Shape());
    const auto cone = degrees.indexOf("CONICAL_SURFACE(");
    const auto end = degrees.indexOf(')', cone);
    const auto comma = degrees.lastIndexOf(',', end);
    const QByteArray radians = "( NAMED_UNIT(*) PLANE_ANGLE_UNIT() SI_UNIT($,.RADIAN.) );";
    require(cone >= 0 && comma > cone && end > comma && degrees.count(radians) == 1,
            "locate generated cone and angle unit");
    degrees.replace(comma + 1, end - comma - 1, "45.");
    degrees.replace(radians,
        "( CONVERSION_BASED_UNIT('DEGREE',#9901) NAMED_UNIT(*) PLANE_ANGLE_UNIT() );\n"
        "#9901 = PLANE_ANGLE_MEASURE_WITH_UNIT(PLANE_ANGLE_MEASURE(1.745329251994E-2),#9902);\n"
        "#9902 = " + radians);
    const auto doc = load(writeFile(dir, "degree.step", degrees), 12);
    require(doc->sourceUnit == "mm" && nearlyEqual(doc->bounds.span(0), 40.) && nearlyEqual(doc->bounds.span(2), 10.)
            && doc->warnings.join(" ").contains("弧度"), "degree recovery: units, bounds or warning");
    bool found = false;
    for (TopExp_Explorer it(doc->nodes.front().shape, TopAbs_FACE); it.More(); it.Next()) {
        const BRepAdaptor_Surface surface(TopoDS::Face(it.Current()));
        if (surface.GetType() == GeomAbs_Cone) {
            found = true;
            require(nearlyEqual(std::abs(surface.Cone().SemiAngle()), std::numbers::pi / 4.),
                    "cone angle was not converted from degrees");
        }
    }
    require(found, "cone surface missing");

    reject(writeFile(dir, "factor.step", QByteArray(degrees).replace("1.745329251994E-2", "1.")),
           ImportError::UnitUnknown);
    reject(writeFile(dir, "base.step", QByteArray(degrees).replace(".RADIAN.", ".METRE.")),
           ImportError::UnitUnknown);
    reject(writeFile(dir, "unit-type.step", QByteArray(degrees).replace("PLANE_ANGLE_MEASURE(", "LENGTH_MEASURE(")),
           ImportError::UnitUnknown);
    auto conflict = degrees;
    const auto close = conflict.indexOf("))", conflict.indexOf("GLOBAL_UNIT_ASSIGNED_CONTEXT"));
    require(close > 0, "locate generated units for conflicting angles");
    conflict.insert(close, ",#9902");
    reject(writeFile(dir, "conflict.step", conflict), ImportError::UnitUnknown);
    // A valid angle exception must not relax any coordinate errors.
    degrees.replace("CARTESIAN_POINT('',(0.,0.,0.))", "CARTESIAN_POINT('',(0.,$,0.))");
    reject(writeFile(dir, "coordinate.step", degrees), ImportError::InvalidInput);
}

void testMissingCurve(const QTemporaryDir& dir, const QByteArray& bytes) {
    const auto edge = bytes.indexOf("EDGE_CURVE(");
    const auto end = bytes.indexOf(");", edge);
    const auto sense = bytes.lastIndexOf(',', end);
    const auto curve = bytes.lastIndexOf(',', sense - 1);
    require(edge >= 0 && curve > edge && sense > curve && end > sense, "locate generated edge");
    auto invalid = bytes;
    invalid.replace(curve + 1, end - curve - 1, "$,$");
    reject(writeFile(dir, "missing-direction.step", invalid), ImportError::InvalidInput);

    auto missing = bytes;
    missing.replace(curve + 1, sense - curve - 1, "$");
    int stages = 0;
    const auto result = importStep(writeFile(dir, "missing-curve.step", missing), 13, {},
                                   [&](QString) { ++stages; });
    require(stages >= 2, "a missing curve should reach conversion for partial preview");
    const auto& doc = result.document;
    require(doc && !doc->complete && doc->canMeasure() && doc->warnings.join(" ").contains("缺少曲线"),
            "missing curve must preserve the remaining box faces as a partial model");
    require(doc->nodes.size() == 1 && doc->nodes.front().geometryOmitted,
            "damaged box must not be treated as an intact part");
    int retained = 0;
    for (TopExp_Explorer it(doc->nodes.front().shape, TopAbs_FACE); it.More(); it.Next()) {
        TopLoc_Location loc;
        const auto& tri = BRep_Tool::Triangulation(TopoDS::Face(it.Current()), loc);
        require(tri && tri->NbTriangles() > 0, "face without a mesh left in preview");
        ++retained;
    }
    require(retained > 0 && retained < 6, "unexpected number of retained box faces");
    for (int i = 0; i < 3; ++i)
        require(std::isfinite(doc->bounds.span(i)) && !Precision::IsInfinite(doc->bounds.span(i)),
                "missing edge left an infinite face in the preview");
}

void testSessionReuse(const QTemporaryDir& dir, const QByteArray& bytes) {
    SessionImporter importer(1); // Exercise the large-file branch with a generated solid.
    const auto path = writeFile(dir, "reuse.step", bytes);
    const auto first = importer(path, 71).document;
    const auto second = importer(path, 72).document;
    require(first && second && first != second && first->xde == second->xde
            && first->generation == 71 && second->generation == 72
            && second->stepTimings.transferNs == 0 && second->canMeasure(),
            "cache hit must reuse geometry with a fresh generation");
    const auto cancelled = importer(path, 73, [] { return true; });
    require(!cancelled.document && cancelled.cancelled && cancelled.code == ImportError::Cancelled,
            "content check must honor cancellation");
    // Replace a file in place without changing its length. A path/size cache
    // would now return a different physical part, with the wrong unit scale.
    auto changed = bytes;
    changed.replace(".MILLI.", ".CENTI.");
    QFile file(path);
    require(changed != bytes && changed.size() == bytes.size() && file.open(QIODevice::WriteOnly)
            && file.write(changed) == changed.size(), "replace generated STEP");
    file.close();
    auto third = importer(path, 74).document;
    require(third && third->xde != first->xde && third->sourceUnit == "cm"
            && nearlyEqual(third->bounds.span(0), 10 * first->bounds.span(0)), "stale cached geometry");
    const std::weak_ptr<const Document> released = third;
    third.reset();
    require(released.expired(), "the cache kept a closed or rejected document alive");
}

void testBoundaryRecovery(const QTemporaryDir& dir, const QByteArray& source) {
    const auto shell=source.indexOf(" = CLOSED_SHELL");
    const auto label=source.lastIndexOf('#',shell);
    require(shell>label && label>=0,"generated shell");
    const auto shellId=source.mid(label,shell-label);
    for (auto type:{"ORIENTED_EDGE(","EDGE_LOOP("}) {
        auto raw=source;
        const auto off=raw.indexOf(type);
        auto start=raw.indexOf('#',off), end=start+1;
        while (end<raw.size() && std::isdigit((unsigned char)raw[end])) ++end;
        require(off>0 && start>off && end<raw.indexOf(';',off),"generated edge");
        raw.replace(start,end-start,shellId);
        raw.replace("DATA;", "DATA;\n/* #900=FAKE(''); */");
        raw.replace("'design'","'design; #700 '' q'");
        const auto path=writeFile(dir,QString::fromLatin1(type,4)+".step",raw);
        SessionImporter importer(1);
        auto result=importer(path,120);
        const auto doc=result.document;
        require(doc && doc->recovery && !doc->complete && !doc->canMeasure(),"controlled preview");
        const auto& stats=*doc->recovery;
        const auto& t = doc->stepTimings;
        require(t.parseNs > 0 && t.isolateNs > 0 && t.reparseNs > 0 && t.bindNs > 0 && t.permissionNs > 0 &&
                t.verifyNs > 0 && t.readNs >= t.parseNs+t.isolateNs+t.reparseNs+t.validationNs,
                "missing first or second pass diagnostics");
        require(stats.wrongReferences==1 && stats.badFaces==1 && stats.solids==1 &&
                stats.submitted==5 && stats.retained==5 && doc->displayFaceCount==5 &&
                !doc->solids && doc->nodes.front().geometryOmitted,"source coverage");
        require(!measure(*doc,MeasureMode::Bounds).ok(),"recovered bounds reported as precise");
        require(doc->nodes.front().measurementGeometry && doc->nodes.front().measurementGeometry->IsEmpty(),
                "a sheet-only preview must deny all exact targets");
        auto again=importer(path,121);
        require(again.document && again.document->xde==doc->xde && again.document->recovery &&
                again.document->stepTimings.reused && again.document->generation==121 &&
                !again.document->complete && !again.document->canMeasure() &&
                again.document->warnings==doc->warnings && again.document->nodes.front().geometryOmitted &&
                again.document->recovery->retained==stats.retained,"recovery lost snapshot restrictions");
        qputenv("EASYVIEWER_STEP_RECOVERY","off");
        auto strict=importer(path,122);
        qunsetenv("EASYVIEWER_STEP_RECOVERY");
        require(!strict.document && strict.code==ImportError::UnsafeBoundary,"strict mode used cached preview");
        auto glb=path+".glb";
        require(exportGlb(*doc,glb,false).isEmpty(),"partial GLB export");
        auto back=importGlb(glb,122);
        require(back.document && !back.document->complete &&
                back.document->nodes.front().geometryOmitted,"partial GLB lost markers");
        bool stop=false;
        auto cancelled=importStep(path,123,[&]{return stop;},[&](QString s){stop=s.contains("错误边界");});
        require(cancelled.cancelled && !cancelled.document,"cancel recovery");
        auto mixed=raw;
        mixed.replace("CARTESIAN_POINT('',(0.,0.,0.))","CARTESIAN_POINT('',(0.,$,0.))");
        require(mixed!=raw,"mixed control");
        reject(writeFile(dir,QString::fromLatin1(type,4)+"mixed.step",mixed),ImportError::InvalidInput);
        auto replaced=importStep(path,124,{},[&](QString s){
            if (s.contains("重读 STEP")) {
                QFile f(path);
                require(f.open(QIODevice::Append) && f.write(" ")==1,"replace control");
            }
        });
        require(!replaced.document && replaced.code==ImportError::UnsafeBoundary,"changed file accepted");
    }
}

void checkSheet(const Document& doc, int index) {
    const auto& n=doc.nodes.at(index);
    require(doc.stepAccess(n)==StepAccess::Preview && n.measurementGeometry &&
            n.measurementGeometry->IsEmpty(),"unrestricted recovered sheet");
    require(!measureBounds(doc,{index}).ok(),"precise extent of a recovered sheet");
    const auto estimate=estimateDisplayBounds(doc,{index});
    require(estimate.ok() && estimate.category=="display_approx","preview estimate not distinguished");
    for (auto type : {TopAbs_FACE,TopAbs_EDGE,TopAbs_VERTEX}) {
        TopExp_Explorer it(n.shape,type);
        require(it.More(),"preview should contain the original-looking feature");
        for (;it.More();it.Next()) {
            Entity e{doc.generation,index,it.Current()};
            if (type==TopAbs_FACE) {
                require(!validateInput(doc,MeasureMode::PlaneAngle,e,false).isEmpty(),"sheet promoted to plane");
                require(!validateInput(doc,MeasureMode::Minimum,e,false).isEmpty(),"sheet used as finite face");
                e.snap=SnapKind::TangentPlane;
                require(!validateGuide(doc,e).isEmpty(),"sheet used for construction");
            } else {
                if (type==TopAbs_EDGE) {
                    require(!measure(doc,MeasureMode::EdgeLength,e).ok(),"preview edge length");
                    e.snap=SnapKind::Midpoint;
                }
                require(!validateInput(doc,MeasureMode::VertexDistance,e,false).isEmpty(),"preview snap");
            }
        }
    }
}

// Break a shared part's oriented edge by pointing it at the base plate's shell.
// The base must keep its own geometry, placement and style in both instances' assembly.
void testWrongReference(const QDir& fixtures, const QTemporaryDir& dir) {
    const auto file=fixtures.filePath("F02_platform.stp");
    auto original=load(file,301);
    QFile f(file);
    require(f.open(QIODevice::ReadOnly),"assembly source");
    auto raw=f.readAll();
    auto shell=raw.indexOf(" = CLOSED_SHELL"), id=raw.lastIndexOf('#',shell);
    auto second=raw.indexOf(" = CLOSED_SHELL",shell+1);
    auto use=raw.indexOf("ORIENTED_EDGE(",second);
    auto ref=raw.indexOf('#',use);
    require(id>=0 && second>shell && use>second && ref>use,"assembly edge control");
    raw.replace(ref,raw.indexOf(',',ref)-ref,raw.mid(id,shell-id));
    auto result=importStep(writeFile(dir,"two-uses.step",raw),302);
    auto doc=result.document;
    require(doc && doc->recovery && !doc->complete && doc->canMeasure() && doc->recovery->affectedInstances==2
            && doc->nodes.size()==original->nodes.size(),"wrong repeated occurrence count");
    int intact=0, affected=0;
    for (int i=0;i<doc->nodes.size();++i) {
        const auto& node=doc->nodes.at(i);
        const auto& before=original->nodes.at(i);
        if (node.shape.IsNull()) {
            require(node.geometryOmitted,"assembly not marked");
            continue;
        }
        require(node.color && before.color && node.color->IsEqual(*before.color),"lost assembly style");
        for (int j=1;j<=3;++j) for (int k=1;k<=4;++k)
            require(nearlyEqual(node.localToWorld.Transformation().Value(j,k),
                                before.localToWorld.Transformation().Value(j,k)),"moved sibling");
        if (node.geometryOmitted) {
            checkSheet(*doc,i);
            ++affected;
        }
        else {
            ++intact;
            require(node.displayTriangleCount==before.displayTriangleCount,"target geometry lost");
            const auto extents=measureBounds(*doc,{i});
            require(doc->stepAccess(node)==StepAccess::Full && extents.ok() &&
                    nearlyEqual(extents.bounds.span(0),before.bounds.span(0)),"intact base lost exact bounds");
        }
    }
    require(intact==1 && affected==2,"recovery affected unrelated definition");
}

// A surface model may contain a CLOSED_SHELL directly. Corrupt several
// non-adjacent member slots with loops belonging to the intact base plate.
void testShellMembers(const QDir& fixtures, const QTemporaryDir& dir) {
    QFile f(fixtures.filePath("F02_platform.stp"));
    require(f.open(QIODevice::ReadOnly),"read shell member control");
    const auto source=f.readAll();
    const QByteArray type="ADVANCED_BREP_SHAPE_REPRESENTATION";
    const auto rep=source.lastIndexOf(type);
    const auto solid=source.indexOf("MANIFOLD_SOLID_BREP(",rep);
    const auto shell=source.indexOf(" = CLOSED_SHELL",solid);
    const auto first=source.indexOf('#',shell), end=source.indexOf(')',first);
    require(rep>0 && solid>rep && shell>solid && first>shell && end>first,"shared shell control");
    auto label=[&](qsizetype at) {
        const auto id=source.lastIndexOf('#',at);
        require(at>0 && id>=0 && id<at,"missing control label");
        return source.mid(id,at-id);
    };
    const auto shellId=label(shell);
    const auto loop=source.indexOf(" = EDGE_LOOP");
    const auto next=source.indexOf(" = EDGE_LOOP",loop+1);
    const auto last=source.indexOf(" = EDGE_LOOP",next+1);
    require(loop>0 && next>loop && last>next && last<rep,"intact sibling loops");
    auto members=source.mid(first,end-first).split(',');
    require(members.size()>=5,"shared shell faces");
    members.front()=label(loop);
    members.back()=label(last);
    auto damage=[&](qsizetype middle) {
        auto raw=source;
        members[2]=label(middle);
        raw.replace(first,end-first,members.join(",\n"));
        raw.replace(solid,raw.indexOf(';',solid)-solid,"SHELL_BASED_SURFACE_MODEL('',("+shellId+"))");
        raw.replace(rep,type.size(),"SHAPE_REPRESENTATION");
        return raw;
    };
    const auto raw=damage(next);
    const auto path=writeFile(dir,"shell-members.step",raw);
    const auto doc=importStep(path,303).document;
    require(doc && doc->recovery && !doc->complete && doc->canMeasure() &&
            doc->recovery->wrongReferences==3 && doc->recovery->affectedInstances==2 &&
            !measureBounds(*doc,{}).ok(),"shell errors must count slots separately from instances");
    require(doc->recovery->submitted==members.size() && doc->recovery->retained==members.size(),
            "uniquely paired source faces were not retained as sheets");
    int intact=0, affected=0;
    for (int i=0;i<doc->nodes.size();++i) {
        const auto& node=doc->nodes.at(i);
        if (node.shape.IsNull()) continue;
        if (node.geometryOmitted) {
            checkSheet(*doc,i);
            ++affected;
        } else {
            require(doc->stepAccess(node)==StepAccess::Full && measureBounds(*doc,{i}).ok(),
                    "loop owner lost exact geometry");
            ++intact;
        }
    }
    require(affected==2 && intact==1,"misdirected loop affected its owner");

    // A face outside all shells uses the same base-plate loop as one of
    // the bad links. That alone must not put it into either shared block.
    const auto face=raw.indexOf(" = ADVANCED_FACE");
    const auto stop=raw.indexOf(';',face);
    require(face>0 && stop>face && stop<loop,"base face control");
    auto decoy=raw;
    decoy.insert(raw.lastIndexOf("ENDSEC;"),"#900001"+raw.mid(face,stop-face+1)+"\n");
    const auto withDecoy=importStep(writeFile(dir,"unrelated-face.step",decoy),304).document;
    require(withDecoy && withDecoy->recovery &&
            withDecoy->recovery->submitted==doc->recovery->submitted &&
            withDecoy->displayFaceCount==doc->displayFaceCount,"unrelated face entered shell preview");

    // Reversing just one detached boundary preserves the geometric edge
    // names but destroys the opposite-use proof. Keep only direct members.
    auto reversed=raw;
    const auto bound=reversed.indexOf(" = FACE_BOUND(",shell);
    const auto sense=reversed.indexOf('.',bound);
    require(bound>shell && sense>bound && sense<reversed.indexOf(';',bound),"face sense control");
    reversed[sense+1]=reversed[sense+1]=='T' ? 'F' : 'T';
    const auto unpaired=importStep(writeFile(dir,"unpaired.step",reversed),306).document;
    require(unpaired && unpaired->recovery && unpaired->recovery->submitted==members.size()-3,
            "detached face with inconsistent orientation accepted");

    // An oriented edge can pass type checking while aliasing another
    // oriented edge. Isolate the user, never the referenced base plate.
    auto nested=raw;
    const auto foreign=source.indexOf(" = ORIENTED_EDGE(");
    const auto direct=nested.indexOf(members[1].trimmed()+" = ADVANCED_FACE",shell);
    const auto use=nested.indexOf(" = ORIENTED_EDGE(",direct);
    const auto ref=nested.indexOf('#',use);
    require(foreign>0 && foreign<rep && direct>shell && use>direct && ref>use,"nested edge control");
    nested.replace(ref,nested.indexOf(',',ref)-ref,label(foreign));
    const auto mixedShell=importStep(writeFile(dir,"nested-edge.step",nested),307).document;
    require(mixedShell && mixedShell->recovery && mixedShell->recovery->badFaces==1 &&
            mixedShell->recovery->submitted==members.size()-4 && mixedShell->canMeasure() &&
            mixedShell->recovery->affectedInstances==2,"nested edge escaped shell isolation");

    qputenv("EASYVIEWER_STEP_RECOVERY","off");
    const auto strict=importStep(path,305);
    qunsetenv("EASYVIEWER_STEP_RECOVERY");
    require(!strict.document && strict.code==ImportError::UnsafeBoundary,"shell recovery bypassed off mode");
    auto mixed=raw;
    mixed.replace("CARTESIAN_POINT('',(0.,0.,0.))","CARTESIAN_POINT('',(0.,$,0.))");
    require(mixed!=raw,"coordinate mutation");
    reject(writeFile(dir,"shell-coordinate.step",mixed),ImportError::InvalidInput);
    const auto vertex=source.indexOf(" = VERTEX_POINT");
    reject(writeFile(dir,"shell-vertex.step",damage(vertex)),ImportError::UnsafeBoundary);
}

// Damage the plate instead. Both blocks share one definition, under a
// rotated and translated subassembly. Exercise actual occurrences on reload.
void testRecoveredInstances(const QDir& fixtures,const QTemporaryDir& dir) {
    QFile f(fixtures.filePath("F02_platform.stp"));
    require(f.open(QIODevice::ReadOnly),"read controlled assembly");
    auto raw=f.readAll();
    const auto shell=raw.indexOf(" = CLOSED_SHELL"), id=raw.lastIndexOf('#',shell);
    const auto use=raw.indexOf("ORIENTED_EDGE(",shell), ref=raw.indexOf('#',use);
    require(id>=0 && use>shell && ref>use,"base shell control");
    raw.replace(ref,raw.indexOf(',',ref)-ref,raw.mid(id,shell-id));
    const auto path=writeFile(dir,"rotated-intact.step",raw);
    SessionImporter importer(1);
    const auto doc=importer(path,310).document;
    require(doc && doc->recovery && !doc->complete && doc->canMeasure(),"verified blocks unavailable");
    QVector<Entity> blocks;
    for (int i=0;i<doc->nodes.size();++i) {
        const auto& node=doc->nodes.at(i);
        if (node.shape.IsNull()) continue;
        if (node.geometryOmitted) checkSheet(*doc,i);
        else blocks.append({doc->generation,i,node.shape});
    }
    require(blocks.size()==2,"expected two intact instances");
    auto a=blocks[0], b=blocks[1];
    const auto gap=measure(*doc,MeasureMode::Minimum,a,b);
    require(gap.ok() && gap.note.contains("局部") && nearlyEqual(gap.value,15.) &&
            nearlyEqual(std::abs(gap.delta[1]),15.),"local world-space solid gap");
    const auto subtree=measureBounds(*doc,{doc->nodes[a.node].parent});
    require(!measureBounds(*doc,{}).ok() && !measureBounds(*doc,{0}).ok() && subtree.ok() &&
            nearlyEqual(subtree.bounds.span(1),75.),"whole or partial subtree bounds");
    a.shape=TopExp_Explorer(a.shape,TopAbs_EDGE).Current();
    b.shape=TopExp_Explorer(b.shape,TopAbs_EDGE).Current();
    a.snap=b.snap=SnapKind::Midpoint;
    auto pitch=measure(*doc,MeasureMode::VertexDistance,a,b);
    require(pitch.ok() && nearlyEqual(pitch.value,45.) && nearlyEqual(std::abs(pitch.delta[1]),45.),
            "world positions of sibling midpoints");
    const auto again=importer(path,311).document;
    require(again && again->stepTimings.reused && again->canMeasure() &&
            !measure(*again,MeasureMode::VertexDistance,a,b).ok(),"stale generation on local reload");
    a.generation=b.generation=again->generation;
    require(measure(*again,MeasureMode::VertexDistance,a,b).ok(),"local permissions lost on reload");
    a.node=b.node;
    require(!measure(*again,MeasureMode::EdgeLength,{a.generation,a.node,a.shape}).ok(),
            "subshape from another occurrence accepted");
}

void testMixedDefinition(const QTemporaryDir& dir) {
    TopoDS_Compound compound;
    BRep_Builder builder;
    builder.MakeCompound(compound);
    builder.Add(compound,BRepPrimAPI_MakeBox(1.,2.,3.).Shape());
    builder.Add(compound,BRepPrimAPI_MakeBox(gp_Pnt(5.,0.,0.),4.75,2.,3.).Shape());
    auto raw=writeShape(compound);
    const auto shell=raw.indexOf(" = CLOSED_SHELL"), id=raw.lastIndexOf('#',shell);
    const auto use=raw.indexOf("ORIENTED_EDGE(",shell), ref=raw.indexOf('#',use);
    require(id>=0 && use>shell && ref>use,"multi-body control");
    raw.replace(ref,raw.indexOf(',',ref)-ref,raw.mid(id,shell-id));
    const auto doc=importStep(writeFile(dir,"mixed-bodies.step",raw),320).document;
    require(doc && doc->canMeasure() && doc->recovery && doc->nodes.size()==3 &&
            doc->nodes[0].geometryOmitted,"failed to split mixed parent");
    for (int i : {1,2}) {
        const auto& n=doc->nodes[i];
        require(n.parent==0,"mixed child detached");
        if (n.shape.ShapeType()==TopAbs_SOLID) {
            const auto extents=measureBounds(*doc,{i});
            require(!n.geometryOmitted && extents.ok() && nearlyEqual(extents.bounds.span(0),4.75),
                    "intact sibling in same definition not measurable");
        } else checkSheet(*doc,i);
    }
}

// Exercise list rewriting independently of the kernel, including sparse
// source ids, quoted tokens, literal semicolons and dropped presentation items.
void testPlan() {
    const std::string source=R"(ISO-10303-21;
HEADER;ENDSEC;DATA;
#90000001=ORIENTED_EDGE('q'';#603',*,*,#88,.T.);
#1=EDGE_LOOP('',(#90000001));
#2=FACE_OUTER_BOUND('',#1,.T.);
#3=ADVANCED_FACE('',(#2),#100,.T.);
#4=CLOSED_SHELL('',(#3));
#5=MANIFOLD_SOLID_BREP('',#4);
#6=ADVANCED_BREP_SHAPE_REPRESENTATION('',(#5,/*);*/#7),#100);
#7=MANIFOLD_SOLID_BREP('',#88);
#88=CLOSED_SHELL('',(#100));
#100=TEST();
#101=STYLED_ITEM('',(#100),#5);
#102=PRESENTATION_LAYER_ASSIGNMENT('','',(#101));
#103=MECHANICAL_DESIGN_GEOMETRIC_PRESENTATION_REPRESENTATION('',(#101),#100);
ENDSEC;END-ISO-10303-21;)";
    StepIssues issues{{90000001,StepIssue::EdgeElement}};
    auto plan=isolateTopology(source,issues,[]{},false);
    require(plan.solids==1 && plan.badFaces==1 && !plan.candidates &&
            plan.stream.find("#7=MANIFOLD")!=std::string::npos &&
            plan.stream.find("#5=MANIFOLD")==std::string::npos &&
            plan.stream.find("STYLED_ITEM")==std::string::npos &&
            plan.stream.find("PRESENTATION_LAYER")==std::string::npos,"whole-body isolation");
    auto rejectPlan=[&](std::string raw) {
        try { (void)isolateTopology(raw,issues,[]{}); }
        catch (const UnsafeTopology&) {return;}
        throw std::runtime_error("unsafe topology accepted");
    };
    for (auto bad:{"#100=TEST();","#200=UNKNOWN(#5);","#201=TEST(#404);","ENDSEC;DATA;"}) {
        auto raw=source;
        raw.insert(raw.find("ENDSEC;END-ISO"),bad);
        rejectPlan(raw);
    }
    auto unrelated=source;
    unrelated.replace(unrelated.find("#88,.T."),3,"#7");
    rejectPlan(unrelated);
}

void testGenerated(const QTemporaryDir& dir) {
    const std::array<double, 3> size{13.125, 27.875, 2.625};
    const auto box = BRepPrimAPI_MakeBox(size[0], size[1], size[2]).Shape();
    const auto bytes = writeShape(box);
    const auto doc = load(writeFile(dir, "block.stp", bytes), 1);
    require(!doc->stepTimings.styles && !doc->stepTimings.shuo && !doc->stepTimings.aspects,
            "unadorned B-Rep used optional XDE passes");
    for (int axis = 0; axis < 3; ++axis)
        require(nearlyEqual(doc->bounds.span(axis), size[axis]), "generated box extent");

    auto unknown = bytes;
    const auto context = unknown.indexOf("GLOBAL_UNIT_ASSIGNED_CONTEXT");
    const auto first = unknown.indexOf('#', context);
    const auto comma = unknown.indexOf(',', first);
    require(context >= 0 && first > context && comma > first, "locate generated length unit");
    unknown.remove(first, comma - first + 1);
    reject(writeFile(dir, "unknown.step", unknown), ImportError::UnitUnknown);
    auto wrongDimension = bytes;
    wrongDimension.replace(".METRE.", ".RADIAN.");
    reject(writeFile(dir, "angle.step", wrongDimension), ImportError::UnitUnknown);
    auto centimetres = bytes;
    centimetres.replace(".MILLI.", ".CENTI.");
    const auto cm = load(writeFile(dir, "centimetres.step", centimetres), 11);
    require(cm->sourceUnit == "cm" && nearlyEqual(cm->bounds.span(0), size[0] * 10.),
            "SI centimetres not converted exactly once");
    testSessionReuse(dir, bytes);
    testMissingCurve(dir, bytes);
    testBoundaryRecovery(dir, bytes);
    reject(writeFile(dir, "external.step", writeShape(box, true)), ImportError::MissingReference);
    reject(writeFile(dir, "wrong.obj", bytes), ImportError::UnsupportedFormat);
    reject(writeFile(dir, "empty.stp", {}), ImportError::EmptyModel);
    reject(writeFile(dir, "fake.step", "solid cube\nendsolid cube"), ImportError::InvalidInput);
    reject(dir.filePath("missing.step"), ImportError::InvalidInput);
    // A recognised payload with an unsupported suffix must not reach a reader.
    for (const auto& suffix : QStringList{
#ifndef RCV_ENABLE_XT
             "X_T",
#endif
#ifndef RCV_ENABLE_SLDPRT
             "sldprt",
#endif
             "x_b", "sldasm", "slddrw", "dwg"}) {
        const auto refused = importModel(writeFile(dir, "excluded." + suffix, bytes), 14);
        require(!refused.document && refused.code == ImportError::UnsupportedFormat
                && !refused.error.isEmpty(), "unexpected format enabled");
    }
#ifdef RCV_ENABLE_SLDPRT
    const auto disguised = importModel(writeFile(dir, "fake.SldPrt", bytes), 15);
    require(!disguised.document && !disguised.error.isEmpty() && !disguised.cancelled,
            "STEP disguised as a SolidWorks part opened");
#endif
}

void testLocalPaths(const QTemporaryDir& dir, const QByteArray& bytes, const Document& original) {
    require(!isLocalPath({}) && !isLocalPath(QStringLiteral("bad\0.stp"))
            && !isLocalPath("//server/share/example.stp"), "invalid path accepted");
#ifdef Q_OS_WIN
    require(!isLocalPath(R"(\\server\share\example.stp)")
            && !isLocalPath(R"(\\?\C:\example.stp)") && !isLocalPath("C:/example:stream.stp"),
            "network, device or alternate stream path accepted");
#endif
    const auto folder = QStringLiteral("组件 folder-0001/").repeated(18);
    require(QDir(dir.path()).mkpath(folder), "create nested STEP folder");
    auto crlf = bytes;
    crlf.replace("\r\n", "\n").replace("\n", "\r\n");
    const auto path = writeFile(dir, folder + "复测 Ω.STP", crlf);
    const auto copy = load(QDir::toNativeSeparators(path), 8);
    require(copy->fileName == "复测 Ω.STP" && copy->sourceUnit == original.sourceUnit,
            "long Unicode STEP path");
    for (int axis = 0; axis < 3; ++axis)
        require(nearlyEqual(copy->bounds.span(axis), original.bounds.span(axis)), "CRLF STEP extent");
#ifdef Q_OS_WIN
    auto* locked = _wfsopen(nativeLocalPath(path).toStdWString().c_str(), L"rb", _SH_DENYRW);
    require(locked, "lock STEP input");
    const auto result = importStep(path, 9);
    std::fclose(locked);
    require(!result.document && result.code == ImportError::InvalidInput, "locked STEP was accepted");
#endif
}

void testFiles(const QDir& fixtures, const QTemporaryDir& dir) {
    QFile source(fixtures.filePath("F01_mount.step"));
    require(source.open(QIODevice::ReadOnly), "read fixture");
    const auto bytes = source.readAll();
    const auto path = writeFile(dir, "测试 安装板.STEP", bytes);
    const auto plate = load(path, 2);
    require(plate->fileName == "测试 安装板.STEP" && plate->sourceUnit == "mm"
            && nearlyEqual(plate->contextToMm.first(), 1.), "Unicode name and mm evidence");
    QFile copy(path);
    require(copy.open(QIODevice::ReadOnly) && copy.readAll() == bytes, "input changed");
    testLocalPaths(dir, bytes, *plate);
    const auto block = load(fixtures.filePath("F03_inch.step"), 3);
    require(block->xde != plate->xde && block->sourceUnit == "inch"
            && nearlyEqual(block->contextToMm.first(), 25.4), "inch evidence or XDE ownership");
    QFile inch(fixtures.filePath("F03_inch.step"));
    require(inch.open(QIODevice::ReadOnly), "read inch fixture");
    auto mismatched = inch.readAll();
    mismatched.replace("'INCH'", "'mm'"); // Keep the original factor, contradict the label.
    reject(writeFile(dir, "mismatched.step", mismatched), ImportError::UnitUnknown);
    reject(fixtures.filePath("F08_invalid.stp"), ImportError::InvalidInput);

    const auto& shape = plate->nodes.front().shape;
    TopExp_Explorer faces(shape, TopAbs_FACE);
    require(faces.More(), "no faces");
    for (; faces.More(); faces.Next()) {
        TopLoc_Location location;
        const auto& mesh = BRep_Tool::Triangulation(TopoDS::Face(faces.Current()), location);
        require(!mesh.IsNull() && mesh->NbTriangles() > 0, "unmeshed face in published snapshot");
    }
}

void testInstances(const QDir& fixtures, const QTemporaryDir& dir) {
    const auto platform = load(fixtures.filePath("F02_platform.stp"), 4);
    require(platform->stepTimings.styles && !platform->stepTimings.shuo && !platform->stepTimings.aspects,
            "unexpected optional XDE passes for styled assembly");
    QFile source(fixtures.filePath("F02_platform.stp"));
    require(source.open(QIODevice::ReadOnly), "optional shape test input");
    auto extra = source.readAll();
    const auto end = extra.lastIndexOf("ENDSEC;");
    require(end > 0, "missing data section");
    // Reference the nested occurrence via its parent and usage. This tests
    // both branches of the fast path without modifying a baseline fixture.
    extra.insert(end, "#800 = SHAPE_ASPECT('test','',#4,.F.);\n"
                      "#801 = SPECIFIED_HIGHER_USAGE_OCCURRENCE('5','nested','',#5,#407,$,#403,#752);\n");
    const auto annotated = load(writeFile(dir,"annotated.step",extra), 8);
    require(annotated->stepTimings.shuo && annotated->stepTimings.aspects && annotated->stepTimings.styles
            && annotated->displayFaceCount == platform->displayFaceCount
            && annotated->nodes.size() == platform->nodes.size(), "lost optional XDE information");
    QVector<const Occurrence*> leaves;
    for (const auto& node : platform->nodes)
        if (!node.shape.IsNull())
            leaves.append(&node);
    require(leaves.size() == 3, "assembly leaf count");
    std::sort(leaves.begin(), leaves.end(), [](const auto* a, const auto* b) {
        return a->bounds.min[1] < b->bounds.min[1];
    });
    const auto& base = *leaves[0];
    const auto& a = *leaves[1];
    const auto& b = *leaves[2];
    require(a.parent >= 0 && a.parent == b.parent && a.parent != base.parent
            && a.id != b.id && a.definitionId == b.definitionId && a.shape.IsPartner(b.shape),
            "repeated parts must share a definition but have distinct instance paths");
    require(base.color && a.color && b.color && base.color->IsDifferent(*a.color)
            && a.color->IsEqual(*b.color), "definition colors");
    const auto delta = b.localToWorld.Transformation().TranslationPart()
                       - a.localToWorld.Transformation().TranslationPart();
    require(nearlyEqual(delta.X(), 0.) && nearlyEqual(delta.Y(), b.localToParent.Transformation().TranslationPart().X())
            && nearlyEqual(delta.Y(), b.bounds.min[1] - a.bounds.min[1]), "parent rotation applied incorrectly");
    const auto arrayPath = fixtures.filePath("F09_array.step");
    const auto array = load(arrayPath, 5);
    QSet<QString> ids, definitions;
    qint64 faces = 0, triangles = 0;
    for (const auto& node : array->nodes) {
        if (!node.shape.IsNull()) {
            ids.insert(node.id);
            definitions.insert(node.definitionId);
            qint64 count = 0;
            for (TopExp_Explorer it(node.shape, TopAbs_FACE); it.More(); it.Next()) {
                ++faces;
                TopLoc_Location loc;
                const auto& mesh = BRep_Tool::Triangulation(TopoDS::Face(it.Current()), loc);
                require(!mesh.IsNull(), "missing display mesh");
                count += mesh->NbTriangles();
            }
            require(count > 0 && node.displayTriangleCount == count, "wrong instance cost");
            triangles += count;
        }
    }
    require(ids.size() == 400 && definitions.size() == 1, "array instance expansion");
    require(array->displayFaceCount == faces && array->displayTriangleCount == triangles,
            "display counts must include repeated occurrences");
    const auto cancelled = importStep(arrayPath, 6, [] { return true; });
    require(!cancelled.document && cancelled.cancelled && cancelled.code == ImportError::Cancelled,
            "cancel before read");
    int stages = 0;
    const auto late = importStep(arrayPath, 7, [&] { return stages >= 3; }, [&](QString) { ++stages; });
    require(!late.document && late.cancelled && late.code == ImportError::Cancelled,
            "cancel after transfer");
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        require(argc == 2, "expected fixtures directory");
        const QDir fixtures(app.arguments().at(1));
        QTemporaryDir tmp;
        require(tmp.isValid(), "temporary directory");
        testFiles(fixtures, tmp);
        testDegreeUnits(tmp);
        testGenerated(tmp);
        testInstances(fixtures, tmp);
        testPlan();
        testWrongReference(fixtures,tmp);
        testShellMembers(fixtures,tmp);
        testRecoveredInstances(fixtures,tmp);
        testMixedDefinition(tmp);
        std::cout << "STEP/XDE units, meshing, rejection, cancellation and instances passed\n";
    } catch (const std::exception& e) {
        std::cerr << "STEP test failed: " << e.what() << '\n';
        return 1;
    }
}
