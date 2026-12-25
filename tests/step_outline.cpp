#include "cad/StepOutline.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>

#include <BRepBndLib.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <STEPCAFControl_Reader.hxx>
#include <StepData_StepModel.hxx>
#include <StepRepr_RepresentationContext.hxx>
#include <StepShape_ShapeRepresentation.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
void require(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

struct Input {
    STEPCAFControl_Reader reader;
    QMap<int, double> units;

    explicit Input(const QByteArray& bytes, double mm = 1.) {
        std::istringstream stream(bytes.toStdString());
        require(reader.ReadStream("model.step", stream) == IFSelect_RetDone, "read synthetic STEP");
        const auto model = reader.Reader().StepModel();
        for (int i = 1; i <= model->NbEntities(); ++i) {
            auto rep = Handle(StepShape_ShapeRepresentation)::DownCast(model->Value(i));
            if (rep) units.insert(model->Number(rep->ContextOfItems()), mm);
        }
    }

    rcv::StepPreviewPtr outline() const {
        return rcv::stepOutline(reader.Reader(), units, 17);
    }

    // Transfer the very same reader afterwards. For planar box assemblies
    // check every distinct vertex, including rotated, nested instances.
    void compare(const rcv::StepPreview& preview, bool boxes) {
        auto& step = reader.ChangeReader();
        require(step.NbShapes() == 0 && step.TransferRoots() > 0, "outline modified reader");
        const auto shape = step.OneShape();
        Bnd_Box box;
        BRepBndLib::AddOptimal(shape, box, false, false);
        std::array<double, 6> b;
        box.Get(b[0], b[1], b[2], b[3], b[4], b[5]);
        for (int k = 0; k < 6; ++k)
            require(std::abs(b[k] - (*preview.tree->bounds)[k]) < 1e-6, "world bounds differ from STEP");
        if (!boxes) return;
        QVector<gp_Pnt> points;
        for (const auto& node : preview.tree->nodes) {
            if (node.definition < 0) continue;
            const auto& m = node.world;
            for (const auto& p : preview.meshes[node.definition]->positions) {
                auto coord = [&](int k) { return p[0]*m[k]+p[1]*m[k+1]+p[2]*m[k+2]+m[k+3]; };
                points.push_back({coord(0), coord(4), coord(8)});
            }
        }
        for (TopExp_Explorer it(shape, TopAbs_VERTEX); it.More(); it.Next()) {
            auto v = BRep_Tool::Pnt(TopoDS::Vertex(it.Current()));
            require(std::any_of(points.begin(), points.end(), [&](auto p){ return p.IsEqual(v, 1e-6); }),
                    "instance pose differs from STEP");
        }
    }
};

void assembly(const QByteArray& bytes) {
    Input model(bytes);
    int checks = 0;
    require(!rcv::stepOutline(model.reader.Reader(), model.units, 17, [&]{ return ++checks > 1; })
            && checks > 1, "cancel outline");
    auto p = model.outline();
    require(p && p->stage == rcv::StepPreview::Stage::Outline && p->generation == 17
            && p->tree && p->tree->nodes.size() == 5 && p->tree->bounds
            && p->meshes.size() == 2 && p->ready == 2, "nested assembly");
    const auto& nodes = p->tree->nodes;
    require(nodes[3].parent == 2 && nodes[4].parent == 2
            && nodes[3].definition == nodes[4].definition, "repeated child");
    for (const auto& m : p->meshes)
        require(m && m->triangles.isEmpty() && m->lines.size() == 12, "deduplicate box edges");
    model.compare(*p, true);
    model.units.first() = 0.01;
    require(!model.outline(), "mixed units");
}
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        require(argc == 2, "supply fixture directory");
        auto fixture = [&](const QString& name) {
            QFile f(QDir(app.arguments()[1]).filePath(name));
            require(f.open(QIODevice::ReadOnly), "open fixture");
            return f.readAll();
        };
        auto platform = fixture("F02_platform.stp");
        assembly(platform);
        const auto reversed = [](QByteArray bytes) {
            bytes.replace("RELATIONSHIP('','',#36,#10)", "RELATIONSHIP('','',#10,#36)");
            bytes.replace("RELATIONSHIP('','',#385,#10)", "RELATIONSHIP('','',#10,#385)");
            bytes.replace("RELATIONSHIP('','',#412,#385)", "RELATIONSHIP('','',#385,#412)");
            bytes.replace("TRANSFORMATION('','',#11,#15)", "TRANSFORMATION('','',#15,#11)");
            bytes.replace("TRANSFORMATION('','',#11,#19)", "TRANSFORMATION('','',#19,#11)");
            for (const auto& child : {QByteArray("#11"), QByteArray("#950")})
                for (const auto& parent : {QByteArray("#386"), QByteArray("#390")})
                    bytes.replace("TRANSFORMATION('','',"+child+","+parent+")",
                                  "TRANSFORMATION('','',"+parent+","+child+")");
            return bytes;
        };
        assembly(reversed(platform));
        auto curved = platform;
        curved.replace("#49 = LINE('',#50,#51);",
                       "#915 = CARTESIAN_POINT('',(2.,0.,3.));\n"
                       "#49 = B_SPLINE_CURVE_WITH_KNOTS('',2,(#45,#915,#47),.UNSPECIFIED.,"
                       ".F.,.F.,(3,3),(0.,1.),.UNSPECIFIED.);");
        const auto spline = Input(curved).outline();
        require(spline && spline->meshes.front()->lines.size() == 15,
                "clamped spline absent from outline");
        curved.replace("(#45,#915,#47)", "(#915,#45,#47)");
        const auto trimmed = Input(curved).outline();
        require(trimmed && trimmed->meshes.front()->lines.size() == 11,
                "trimmed spline incorrectly drawn as a whole curve");
        auto offset = platform;
        offset.replace("#412 = ADVANCED_BREP_SHAPE_REPRESENTATION('',(#11,#413),#743);",
                       "#412 = ADVANCED_BREP_SHAPE_REPRESENTATION('',(#950,#413),#743);\n"
                       "#950 = AXIS2_PLACEMENT_3D('',#951,#13,#22);\n"
                       "#951 = CARTESIAN_POINT('',(5.,10.,4.));");
        offset.replace("TRANSFORMATION('','',#11,#38", "TRANSFORMATION('','',#950,#38");
        offset.replace("TRANSFORMATION('','',#11,#39", "TRANSFORMATION('','',#950,#39");
        assembly(offset);
        assembly(reversed(offset));
        auto bridge = platform;
        bridge.replace("AUTOMOTIVE_DESIGN { 1 0 10303 214 1 1 1 1 }", "CONFIG_CONTROL_DESIGN");
        bridge.replace("#412 = ADVANCED_BREP_SHAPE_REPRESENTATION",
                       "#412 = SHAPE_REPRESENTATION('',(#11),#743);\n"
                       "#901 = SHAPE_REPRESENTATION_RELATIONSHIP('','',#412,#902);\n"
                       "#902 = ADVANCED_BREP_SHAPE_REPRESENTATION");
        assembly(bridge);
        platform.replace("TRANSFORMATION('','',#11,#390)", "TRANSFORMATION('','',#11,#19)");
        require(!Input(platform).outline(), "incorrect placement owner");

        Input inch(fixture("F03_inch.step"), 25.4);
        auto p = inch.outline();
        require(p && p->tree->bounds, "inch outline");
        inch.compare(*p, true);

        Input array(fixture("F09_array.step"));
        p = array.outline();
        require(p && p->tree->nodes.size() == 401 && p->meshes.size() == 1
                && p->meshes[0]->lines.size() > 60, "reuse definition with circular edges");
        array.compare(*p, false);

        auto shell = fixture("F01_mount.step");
        shell.replace("ADVANCED_BREP_SHAPE_REPRESENTATION", "MANIFOLD_SURFACE_SHAPE_REPRESENTATION");
        shell.replace("MANIFOLD_SOLID_BREP('',#16)", "SHELL_BASED_SURFACE_MODEL('',(#16))");
        require(bool(Input(shell).outline()), "shell-based outline");
        shell.replace("AUTOMOTIVE_DESIGN { 1 0 10303 214 1 1 1 1 }", "AP242_MANAGED_MODEL_BASED_3D_ENGINEERING_MIM_LF");
        require(!Input(shell).outline(), "unsupported schema");
        std::cout << "STEP outline OK\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
