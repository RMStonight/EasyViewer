#include "cad/GlbExport.h"
#include "cad/GlbImport.h"
#include "cad/Import.h"
#include "cad/Measure.h"
#include "cad/XtGeometry.h"
#include "cad/XtImport.h"
#include "xt_sample.h"
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QDebug>
#include <cmath>
#include <numbers>
#include <stdexcept>

using namespace rcv;
namespace {
void check(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}
void checkNear(double a, double b) { check(std::abs(a-b) < 1.e-5, "value mismatch"); }

void inspect(const QString& path) {
    QElapsedTimer timer;
    timer.start();
    const auto result = importXt(path,17,1000.);
    check(bool(result.document),qPrintable(result.error));
    const auto& d = *result.document;
    qInfo() << "ms" << timer.elapsed() << "faces" << d.displayFaceCount
            << "triangles" << d.displayTriangleCount << "complete" << d.complete;
    int bodies=0, points=0, edges=0, faces=0, styles=0, supports=0;
    bool measured=false;
    for (int i = 0; i < d.nodes.size(); ++i) {
        const auto& part = d.nodes[i];
        if (part.shape.IsNull()) continue;
        ++bodies;
        styles += part.subshapeColors.size();
        for (TopTools_MapOfShape::Iterator it(*part.measurementGeometry); it.More(); it.Next()) {
            const auto& s = it.Key();
            points += s.ShapeType()==TopAbs_VERTEX;
            edges += s.ShapeType()==TopAbs_EDGE;
            faces += s.ShapeType()==TopAbs_FACE;
            if (!measured && s.ShapeType()==TopAbs_EDGE)
                measured = measure(d,MeasureMode::EdgeLength,{d.generation,i,s}).ok();
        }
        if (part.analyticSupports) {
            check(part.geometryOmitted, "partial support on a complete part");
            for (TopExp_Explorer it(part.shape,TopAbs_FACE); it.More(); it.Next())
                if (part.analyticSupports->Contains(it.Current())) ++supports;
            for (TopTools_MapOfShape::Iterator it(*part.analyticSupports); it.More(); it.Next()) {
                const auto& s=it.Key();
                check(!part.measurementGeometry->Contains(s), "support promoted to bounded face");
                const bool plane=matchesSupport(s,FaceUse::Plane);
                check(plane || matchesSupport(s,FaceUse::Cylinder), "unknown partial support");
                const Entity input{d.generation,i,s};
                const auto error=validateInput(d,plane ? MeasureMode::PlaneDistance : MeasureMode::Diameter,
                                               input,false);
                check(error.isEmpty(),qPrintable(error));
                check(!validateInput(d,MeasureMode::Minimum,input,false).isEmpty(), "partial finite distance");
            }
        }
    }
    qInfo() << "leaves" << bodies << "color overrides" << styles << "verified picks"
            << points << edges << faces << "analytic supports" << supports;
    for (int i=0;i<3;++i)
        check(std::isfinite(d.bounds.min[i]) && std::isfinite(d.bounds.max[i]) &&
              d.bounds.min[i]<=d.bounds.max[i], "invalid display bounds");
    for (const auto& warning : d.warnings) qInfo().noquote() << warning;
    check(d.displayTriangleCount>0 && measured, "no measurable boundary");
    if (!d.complete) {
        check(!measureBounds(d,{}).ok(),"partial model incorrectly measurable");
        QSet<int> visible;
        for (int i = 0; i < d.nodes.size(); ++i)
            if (!d.nodes[i].shape.IsNull()) visible.insert(i);
        const auto display = estimateDisplayBounds(d,visible);
        check(display.ok() && display.category=="display_approx" && display.note.contains("估算"),
              "missing display estimate or mislabeled as exact");
        check(!estimateDisplayBounds(d,{}).ok(),"hidden assembly produced a display estimate");
    }
    QTemporaryDir dir;
    const auto glb = dir.filePath("review.glb");
    check(dir.isValid(), "temporary directory");
    const auto error = exportGlb(d,glb,false);
    check(error.isEmpty(),qPrintable(error));
    const auto back = importGlb(glb,18).document;
    check(back && back->complete == d.complete && back->displayTriangleCount == d.displayTriangleCount,
          "GLB read back");
    check(back->nodes.size()==d.nodes.size(), "GLB assembly size");
    for (int i = 0; i < d.nodes.size(); ++i) {
        const auto& a = d.nodes[i];
        const auto& b = back->nodes[i];
        check(a.name==b.name && a.parent==b.parent && a.geometryOmitted==b.geometryOmitted &&
              a.displayTriangleCount==b.displayTriangleCount, "GLB hierarchy or partial flag");
    }
    if (!d.complete) check(!back->canMeasure(),"partial mesh must remain preview only");
}

void planarContact() {
    auto nodes=xt::decode(xtSample());
    std::function<bool()> cancel;
    xt::Geometry g(nodes,1000.,cancel);
    // The plane at z=0 and a bounded spline at y=-1 mm have inward
    // normals +Z and +Y. The 1 mm rolling ball touches z=0 along y=0.
    nodes[25]={38,{0,0,0,0,0,0,'+',9,29,28}};
    nodes[28]={40,{0,0,3,.0001,0,0,0,0,0,0,.015,0,0,.03,0,0}};
    nodes[29]={59,{0,0,0,0,0,0,'+',1,30}};
    nodes[30]={56,{0,0,0,0,0,0,'+','R',9,31,0,.001,.001}};
    nodes[31]={124,{0,0,0,0,0,0,'+',32}};
    nodes[32]={126,{0,0,1,1,2,2,3,4,2,2,0,0,0,4,3,33,34,34,35,35}};
    nodes[33]={45,{-.001,-.001,.005,-.001,-.001,-.005,.031,-.001,.005,.031,-.001,-.005}};
    nodes[34]={127,{2,2}};
    nodes[35]={128,{0,1}};
    const auto part=g.build({7},{});
    check(part.surfaces==1 && !part.approximate && !part.omitted,"planar rail from signed offsets");
    GProp_GProps props;
    BRepGProp::SurfaceProperties(part.shape,props);
    checkNear(props.Mass(),600.);
    nodes[30].values[12]=-.001;
    const auto reversed=g.build({7},{});
    check(reversed.approximate+reversed.omitted==1,"wrong rolling contact promoted");
}

void originalSurfaces() {
    auto nodes=xt::decode(xtSample());
    std::function<bool()> cancel;
    xt::Geometry g(nodes,1000.,cancel);
    // A quadratic UV trim on the plane replaces the lower straight edge.
    // The middle control point gives a 5 mm sag and adds 100 mm².
    nodes[25]={137,{0,0,0,0,0,0,'+',9,28}};
    nodes[28]={134,{0,0,0,0,0,0,'+',29}};
    nodes[29]={136,{2,3,2,2,4,0,0,0,2,30,31,32}};
    nodes[30]={45,{0,0,.015,-.01,.03,0}};
    nodes[31]={127,{3,3}};
    nodes[32]={128,{0,1}};
    const auto sheet=g.build({7},{});
    check(sheet.surfaces==1 && !sheet.approximate && !sheet.omitted, "exact plane UV trim");
    GProp_GProps props;
    BRepGProp::SurfaceProperties(sheet.shape,props);
    checkNear(props.Mass(),700.);
    // Non-analytic chart samples permit display, never finite-face picks.
    nodes[25]={38,{0,0,0,0,0,0,'+',9,9,28}};
    nodes[28]={40,{0,0,3,.001,0,0,0,0,0,0,.015,-.005,0,.03,0,0}};
    const auto preview=g.build({7},{});
    check(preview.surfaces==1 && preview.approximate==1 && preview.analyticSupports.Extent()==1,
          "partial plane support");
    check(!preview.original.Contains(TopExp_Explorer(preview.shape,TopAbs_FACE).Current()),
          "partial face marked complete");
    // A closed carrier may have no source loops. Its rendering seam
    // has no matching source edge or vertex and must stay unselectable.
    nodes[7].values[5]=0;
    check(g.build({7},{}).omitted==1, "unbounded plane must remain empty");
    nodes[9]={54,{0,0,0,0,0,0,'+',0,0,0,0,0,1,.02,.003,1,0,0}};
    const auto ring=g.build({7},{});
    check(ring.surfaces==1 && !ring.approximate && ring.original.Extent()==1, "closed torus");
    BRepGProp::SurfaceProperties(ring.shape,props);
    checkNear(props.Mass(),4.*std::numbers::pi*std::numbers::pi*20.*3.);
    // Opposing round rims have independent parameter origins. Moving a
    // seam must preserve the complete area without adding a source vertex.
    nodes[7].values[5]=8;
    nodes[8]={15,{0,0,13,7,33}};
    nodes[33]={15,{0,0,14,7,0}};
    nodes[9]={51,{0,0,0,0,0,0,'+',0,0,0,0,0,1,.02,1,0,0}};
    nodes[13]={17,{0,8,13,13,0,16,10,0,0,'+'}};
    nodes[14]={17,{0,33,14,14,0,17,11,0,0,'-'}};
    nodes[25]={31,{0,0,0,0,0,0,'+',0,0,0,0,0,1,1,0,0,.02}};
    nodes[26]={31,{0,0,0,0,0,0,'+',0,0,.01,0,0,1,0,1,0,.02}};
    const auto band=g.build({7},{});
    check(band.surfaces==1 && !band.approximate, "repositioned cylinder seam");
    BRepGProp::SurfaceProperties(band.shape,props);
    checkNear(props.Mass(),2.*std::numbers::pi*20.*10.);
    for (TopTools_MapOfShape::Iterator it(band.original); it.More(); it.Next())
        check(it.Key().ShapeType()!=TopAbs_VERTEX, "cylinder seam marked as a source point");
    // A vertex-free loop cannot be a short arc even if its endpoints
    // fall within the model matching tolerance.
    nodes[25]={133,{0,0,0,0,0,0,'+',34,.02,0,0,.02,2.e-9,0,0,1.e-7}};
    nodes[34]={31,{0,0,0,0,0,0,'+',0,0,0,0,0,1,1,0,0,.02}};
    check(g.build({7},{}).omitted==1, "short arc accepted as a closed rim");
}

void synthetic() {
    originalSurfaces();
    planarContact();
    {
        // Two source trims meet exactly. The shared topological vertex is
        // 0.1 mm away in its 0.2 mm envelope. It must not move either trim
        // or turn the face-side intersection into a selectable model vertex.
        auto nodes = xt::decode(xtSample());
        std::function<bool()> cancel;
        xt::Geometry geometry(nodes,1000.,cancel);
        nodes[20].values[6] = .0002;
        nodes[23].values[5] = .0301;
        nodes[10].values[6] = 40;
        nodes[11].values[6] = 41;
        nodes[40] = {133,{0,0,0,0,0,0,'+',25,0,0,0,.03,0,0,0,.03}};
        nodes[41] = {133,{0,0,0,0,0,0,'+',26,.03,0,0,0,.04,0,0,.05}};
        const auto part = geometry.build({7},{});
        check(part.surfaces == 1 && !part.omitted && !part.approximate, "closed face trims");
        GProp_GProps props;
        BRepGProp::SurfaceProperties(part.shape,props);
        checkNear(props.Mass(),600.);
        int vertices = 0;
        for (TopTools_MapOfShape::Iterator it(part.original); it.More(); it.Next())
            vertices += it.Key().ShapeType() == TopAbs_VERTEX;
        check(vertices == 2, "face-side endpoint is not a shared source vertex");
        nodes[40].values[11] = .02998;
        nodes[40].values[15] = .02998;
        const auto gap = geometry.build({7},{});
        check(gap.approximate + gap.omitted == 1, "open source trims must remain ineligible");
        nodes[20].values[6] = .00001;
        check(geometry.build({7},{}).omitted == 1, "vertex outside declared tolerance");
        // Only the second trim reaches the actual vertex. If preview
        // healing joins them at the first trim, keep the source point.
        nodes[20].values[6] = .0002;
        nodes[23].values[5] = .03;
        nodes[40].values[11] = .029999;
        nodes[40].values[15] = .029999;
        const auto joined = geometry.build({7},{});
        check(joined.approximate==1 && !joined.omitted,"tolerant trim preview");
        bool found=false;
        for (TopTools_MapOfShape::Iterator it(joined.original); it.More(); it.Next()) {
            if (it.Key().ShapeType()!=TopAbs_VERTEX) continue;
            const auto p=BRep_Tool::Pnt(TopoDS::Vertex(it.Key()));
            check(p.Distance({29.999,0.,0.})>1.e-5,"displaced point became measurable");
            if (p.Distance({30.,0.,0.})<1.e-5) found=true;
        }
        check(found,"lost original vertex after healing");
    }
    QTemporaryDir temp;
    check(temp.isValid(),"temporary directory");
    const auto path=temp.filePath("三角 片.X_T");
    const auto write=[&](QByteArray contents) {
        QFile f(path);
        check(f.open(QIODevice::WriteOnly) && f.write(contents)==contents.size(),"temporary file");
    };
    write(xtSample());
    const auto automatic=importModel(path,1).document;
    check(automatic && automatic->sourceUnit=="m" && automatic->internalUnit=="mm","default X_T metres");
    checkNear(measureBounds(*automatic,{}).bounds.span(0),30.);
    check(importXt(path,1,0.).code==ImportError::UnitUnknown,"invalid source unit");
    check(importXt(path,1,1.,[]{return true;}).cancelled,"cancelled");
    for (double factor : {1000.,1.,25.4}) {
        auto result=importXt(path,6,factor);
        check(bool(result.document),qPrintable(result.error));
        const auto& d=*result.document;
        check(d.nodes.size()==2 && d.nodes[1].parent==0 && d.complete && d.canMeasure() && !d.solids
              && d.sourceFormat=="X_T" && d.displayFaceCount==1 && d.displayTriangleCount==1,"sheet metadata");
        const auto m=measureBounds(d,{});
        check(m.ok(),"world bounds");
        checkNear(m.bounds.min[0],.1*factor);
        checkNear(m.bounds.min[1],.2*factor);
        checkNear(m.bounds.min[2],.3*factor);
        checkNear(m.bounds.span(0),.03*factor);
        checkNear(m.bounds.span(1),.04*factor);
        double perimeter=0;
        const auto& part=d.nodes[1];
        for (TopExp_Explorer it(part.shape,TopAbs_EDGE);it.More();it.Next()) {
            auto length=measure(d,MeasureMode::EdgeLength,{6,1,it.Current()});
            check(length.ok(),qPrintable(length.error));
            perimeter+=length.value;
        }
        checkNear(perimeter,.12*factor);
    }
    inspect(path);
    write(xtSample().replace("1 0 0 0 1 0 0 0 1 .1 .2 .3 1 1 ?", "0 -1 0 1 0 0 0 0 1 .1 .2 .3 1 3 ?"));
    const auto rotated=importXt(path,8,1000.).document;
    check(bool(rotated),"rotation");
    auto b=measureBounds(*rotated,{}).bounds;
    checkNear(b.min[0],60.);
    checkNear(b.max[1],230.);
    // A reversed, seamless ring cuts a real hole in the sheet. No seam
    // vertex may appear among the three source vertices.
    auto hole = xtSample().replace("8 8 0 13 7 0","8 8 0 13 7 28");
    hole.replace("\n 1 0\n", R"XT(
 15 28 28 0 29 7 0
 17 29 0 28 29 29 0 30 31 0 0 -
 17 30 0 0 0 0 0 29 31 0 0 +
 16 31 31 0 ?30 0 0 32 0 0 4
 31 255 32 32 0 31 0 0 0 +.01 .01 0 0 0 1 1 0 0 .003
 1 0
)XT");
    write(hole);
    const auto plate = importXt(path,9,1000.);
    check(plate.document && plate.document->complete,"inner boundary import");
    const auto& part = plate.document->nodes.at(1);
    GProp_GProps props;
    BRepGProp::SurfaceProperties(part.shape,props);
    checkNear(props.Mass(),600.-9.*std::numbers::pi);
    int points=0;
    for (TopTools_MapOfShape::Iterator it(*part.measurementGeometry); it.More(); it.Next())
        points+=it.Key().ShapeType()==TopAbs_VERTEX;
    check(points==3,"artificial seam vertex");
    // A second instance must retain its own transform and color-independent
    // selection identity even when the underlying definition is shared.
    write(xtSample().replace("\n 1 0\n", R"XT(
 11 28 28 0 1 4 29 1 0 0 0 0
 100 29 29 28 0 0 1 0 0 0 1 0 0 0 1 .5 .2 .3 1 1 ?
 1 0
)XT"));
    const auto shared=importXt(path,10,1000.).document;
    check(shared && shared->nodes.size()==3 && shared->nodes[1].id!=shared->nodes[2].id &&
          shared->nodes[1].definitionId==shared->nodes[2].definitionId,"repeated instance");
    checkNear(measureBounds(*shared,{}).bounds.span(0),430.);
    inspect(path);
    // A 30 mm edge far from the definition's origin collapses if its world
    // coordinates go directly into the GLB float32 buffer.
    auto remote=xtSample();
    remote.replace("19 23 0 0 0 0","19 23 0 800000 0 0");
    remote.replace("20 24 22 .03","20 24 22 800000.03");
    remote.replace("21 0 23 0 .04","21 0 23 800000 .04");
    remote.replace("26 0 0 +0 0 0 1","26 0 0 +800000 0 0 1");
    remote.replace("25 0 +.03","25 0 +800000.03");
    remote.replace("26 0 +0 .04","26 0 +800000 .04");
    write(remote);
    inspect(path);
    write(xtSample().replace("13 0 8 14 15","13 0 8 15 15"));
    check(!importXt(path,6,1000.).document,"invalid fin order");
    write(xtSample().replace(".1 .2 .3 1 1 ?",".1 .2 .3 2 4 ?"));
    check(!importXt(path,6,1000.).document,"unsupported transform");
    write(xtSample().replace("0 1 4 3 1 0 0 0 0","0 1 1 3 1 0 0 0 0"));
    check(!importXt(path,6,1000.).document,"cyclic assembly");
    write(xtSample().chopped(9));
    check(!importXt(path,6,1000.).document,"truncated stream");
}
}

int main(int argc,char** argv) try {
    QCoreApplication app(argc,argv);
    if (argc==2) inspect(app.arguments().at(1));
    else synthetic();
    return 0;
} catch (const std::exception& e) {
    qCritical() << e.what();
    return 1;
}
