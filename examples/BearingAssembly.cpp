// Synthetic STEP assembly for the README. Dimensions in mm, Y up, shaft along Z.
#include "core/LocalPath.h"

#include <QCoreApplication>
#include <QFile>
#include <QTextStream>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <DESTEP_Parameters.hxx>
#include <Quantity_Color.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <Standard_Failure.hxx>
#include <TDataStd_Name.hxx>
#include <TDocStd_Document.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <gp.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Lin.hxx>

#include <array>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <numbers>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
using Shape = TopoDS_Shape;
using Point = std::pair<double, double>;
using std::numbers::pi;

constexpr double shaftHeight = 81.;
constexpr double ballDepth = 22.5;
constexpr unsigned paint = 0x1F406E, steel = 0x8795A5, darkSteel = 0x2B3B4D;
constexpr unsigned black = 0x192839, brass = 0xBE5B0E;
constexpr std::array<Point, 4> footHoles{{{-69., -19.}, {-69., 19.}, {69., -19.}, {69., 19.}}};

template<std::size_t N>
auto pitchCircle(double radius) {
    std::array<Point, N> points;
    for (std::size_t i = 0; i < N; ++i) {
        const double angle = 2. * pi * static_cast<double>(i) / static_cast<double>(N);
        points[i] = {radius * std::cos(angle), shaftHeight + radius * std::sin(angle)};
    }
    return points;
}
const auto coverHoles = pitchCircle<8>(45.);
const auto ballCenters = pitchCircle<12>(28.);

Shape cylinder(double x, double y, double z, double radius, double length, const gp_Dir& axis = gp::DZ()) {
    return BRepPrimAPI_MakeCylinder({{x, y, z}, axis}, radius, length).Shape();
}

Shape cut(const Shape& blank, const Shape& tool) {
    BRepAlgoAPI_Cut op(blank, tool);
    op.SimplifyResult();
    return op.Shape();
}

Shape fuse(const Shape& a, const Shape& b) {
    BRepAlgoAPI_Fuse op(a, b);
    op.SimplifyResult();
    return op.Shape();
}

enum class Edges { All, Upright, Axial };

Shape fillet(const Shape& solid, double radius, Edges edges = Edges::All) {
    BRepFilletAPI_MakeFillet op(solid);
    for (TopExp_Explorer it(solid, TopAbs_EDGE); it.More(); it.Next()) {
        const auto& edge = TopoDS::Edge(it.Current());
        if (edges != Edges::All) {
            const BRepAdaptor_Curve curve(edge);
            if (curve.GetType() != GeomAbs_Line) continue;
            // Include the inclined uprights on the tapered housing.
            const auto axis = edges == Edges::Upright ? gp::DY() : gp::DZ();
            if (std::abs(curve.Line().Direction().Dot(axis)) < .9) continue;
        }
        op.Add(radius, edge);
    }
    op.Build();
    if (!op.IsDone()) throw std::runtime_error("Failed to round a component");
    return op.Shape();
}

Shape extrude(std::initializer_list<Point> outline, double z, double depth) {
    BRepBuilderAPI_MakePolygon polygon;
    for (auto [x, y] : outline) polygon.Add({x, y, z});
    polygon.Close();
    return BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(polygon.Wire()).Face(), gp_Vec{0., 0., depth}).Shape();
}

// The profile lists (radius, Z) pairs. Fasteners are turned about their own local Z axis.
Shape turn(std::initializer_list<Point> profile, double axisY = shaftHeight) {
    BRepBuilderAPI_MakePolygon polygon;
    for (auto [radius, z] : profile) polygon.Add({radius, axisY, z});
    polygon.Close();
    const gp_Ax1 axis({0., axisY, 0.}, gp::DZ());
    return BRepPrimAPI_MakeRevol(BRepBuilderAPI_MakeFace(polygon.Wire()).Face(), axis).Shape();
}

Shape socketScrew(double r, double length) {
    const auto blank = turn({{0., -length}, {.49*r, -length}, {.59*r, .5-length}, {.59*r, 0.},
                             {r-.4, 0.}, {r, .4}, {r, r}, {r-.5, r+.5}, {0., r+.5}}, 0.);
    BRepBuilderAPI_MakePolygon socket;
    for (int i = 0; i < 6; ++i)
        socket.Add({.55*r*std::cos(i*pi/3.), .55*r*std::sin(i*pi/3.), .45*r});
    socket.Close();
    return cut(blank, BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(socket.Wire()).Face(), gp_Vec{0., 0., r}).Shape());
}

// Keep each reusable part as a single XDE definition. Placements belong to occurrences.
class Assembly {
public:
    explicit Assembly(const Handle(TDocStd_Document)& doc)
        : shapes_(XCAFDoc_DocumentTool::ShapeTool(doc->Main())),
          colors_(XCAFDoc_DocumentTool::ColorTool(doc->Main())) {}

    TDF_Label group(const TDF_Label& parent, const std::string& name) {
        const auto label = shapes_->NewShape();
        setName(label, name);
        if (!parent.IsNull()) place(parent, label, name);
        return label;
    }

    TDF_Label define(const std::string& name, const Shape& shape, unsigned rgb) {
        TopExp_Explorer solids(shape, TopAbs_SOLID);
        if (!solids.More()) throw std::runtime_error("No solid in " + name);
        const Shape solid = solids.Current();
        solids.Next();
        if (solids.More() || !BRepCheck_Analyzer(solid).IsValid())
            throw std::runtime_error("Expected one valid solid in " + name);
        const auto label = shapes_->AddShape(solid, false);
        setName(label, name);
        const Quantity_Color color((rgb >> 16) / 255., ((rgb >> 8) & 255) / 255., (rgb & 255) / 255.,
                                   Quantity_TOC_sRGB);
        colors_->SetColor(label, color, XCAFDoc_ColorGen);
        return label;
    }

    void place(const TDF_Label& parent, const TDF_Label& part, const std::string& name,
               gp_Vec offset = {}, bool upright = false) {
        gp_Trsf tr;
        if (upright) tr.SetRotation(gp::OX(), -pi/2.);
        tr.SetTranslationPart(offset);
        setName(shapes_->AddComponent(parent, part, TopLoc_Location(tr)), name);
    }

    void add(const TDF_Label& parent, const std::string& name, const Shape& part, unsigned rgb) {
        place(parent, define(name, part, rgb), name);
    }

    void finish() { shapes_->UpdateAssemblies(); }

private:
    static void setName(const TDF_Label& label, const std::string& name) {
        TDataStd_Name::Set(label, TCollection_ExtendedString(name.c_str(), true));
    }
    Handle(XCAFDoc_ShapeTool) shapes_;
    Handle(XCAFDoc_ColorTool) colors_;
};

void addHousing(Assembly& assembly, const TDF_Label& root) {
    const auto body = assembly.group(root, "轴承座");
    auto plate = fillet(BRepPrimAPI_MakeBox({-110., 0., -47.}, 220., 12., 94.).Shape(), 12., Edges::Upright);
    plate = fillet(plate, 1.7);
    for (double x : {-92., 92.}) {
        for (double z : {-31., 31.}) {
            plate = cut(plate, cylinder(x, -1., z, 6.5, 15., gp::DY()));
            plate = cut(plate, cylinder(x, 9., z, 10., 5., gp::DY()));
        }
    }
    auto foot = fillet(BRepPrimAPI_MakeBox({-79., 12., -31.}, 158., 14., 62.).Shape(), 7., Edges::Upright);
    foot = fillet(foot, 1.1);
    for (auto [x, z] : footHoles) {
        foot = cut(foot, cylinder(x, 11., z, 4.3, 17., gp::DY()));
        plate = cut(plate, cylinder(x, -1., z, 4.3, 15., gp::DY()));
    }
    assembly.add(body, "安装底板", plate, 0x778A9C);
    assembly.add(body, "支承底座", foot, paint);

    auto wall = extrude({{-60., 26.}, {60., 26.}, {46., 95.}, {-46., 95.}}, -17., 34.);
    wall = fuse(fillet(wall, 3., Edges::Upright), fillet(cylinder(0., shaftHeight, -23., 54., 46.), 1.4));
    for (double side : {-1., 1.}) {
        const auto opening = extrude({{side*30., 30.}, {side*55., 30.}, {side*50., 54.}}, -20., 40.);
        wall = cut(wall, fillet(opening, 3.5, Edges::Axial));
    }
    wall = cut(wall, cylinder(0., shaftHeight, -25., 39.12, 50.));
    auto cover = turn({{39.2, 23.}, {50., 23.}, {51., 24.}, {51., 28.8}, {49.8, 30.}, {40.1, 30.}, {39.2, 29.1}});
    for (auto [x, y] : coverHoles) {
        wall = cut(wall, cylinder(x, y, 8., 2.65, 17.));
        cover = cut(cover, cylinder(x, y, 22., 2.85, 10.));
    }
    assembly.add(body, "轴承座壳体", wall, paint);
    assembly.add(body, "前端压盖", cover, 0x235482);
    const auto fitting = turn({{0., 0.}, {4., 0.}, {4., 1.5}, {3., 2.}, {2., 3.5},
                               {2., 4.5}, {3., 5.3}, {3., 7.}, {2., 8.}, {0., 8.}}, 0.);
    assembly.place(body, assembly.define("注油嘴", fitting, brass), "注油嘴", {0., shaftHeight+54., 0.}, true);
}

void addBearing(Assembly& assembly, const TDF_Label& root) {
    const auto bearing = assembly.group(root, "滚动轴承");
    assembly.add(bearing, "轴承外圈", turn({{35., -21.}, {38., -21.}, {39., -20.}, {39., 31.},
                                           {38., 32.}, {34.4, 32.}, {33.4, 31.}, {33.4, -20.}}), steel);
    assembly.add(bearing, "轴承内圈", turn({{16.08, -23.}, {21.6, -23.}, {22.6, -22.}, {22.6, 31.},
                                           {21.6, 32.}, {17., 32.}, {16.08, 31.}}), steel);
    assembly.add(bearing, "防尘圈", turn({{22.7, 11.}, {33.3, 11.}, {33.3, 14.}, {22.7, 14.}}), black);
    auto cage = turn({{23.1, 20.5}, {32.9, 20.5}, {32.9, 26.}, {23.1, 26.}});
    for (auto [x, y] : ballCenters)
        cage = cut(cage, BRepPrimAPI_MakeSphere(gp_Pnt{x, y, ballDepth}, 5.5).Shape());
    assembly.add(bearing, "保持架", cage, brass);
    const auto balls = assembly.group(bearing, "钢球组");
    const gp_Ax2 axis(gp::Origin(), gp::DX(), gp::DZ().Reversed());
    const auto ball = assembly.define("滚珠", BRepPrimAPI_MakeSphere(axis, 5.4).Shape(), 0x92A1B0);
    int index = 0;
    for (auto [x, y] : ballCenters)
        assembly.place(balls, ball, "滚珠 " + std::to_string(++index), {x, y, ballDepth});
}

void addShaft(Assembly& assembly, const TDF_Label& root) {
    const auto shaft = assembly.group(root, "轴系");
    const auto axle = turn({{0., -47.}, {18.5, -47.}, {20., -45.5}, {20., -23.}, {16., -23.}, {16., 60.},
                            {14.5, 61.5}, {5.6, 61.5}, {4.5, 60.4}, {4.5, 42.}, {0., 39.}});
    const auto slot = BRepPrimAPI_MakeBox({-4., shaftHeight+12., 36.}, 8., 6., 28.).Shape();
    const auto keyway = fuse(slot, cylinder(0., shaftHeight+12., 36., 4., 6., gp::DY()));
    assembly.add(shaft, "传动轴", cut(axle, keyway), 0x596C83);
    assembly.add(shaft, "后端挡圈", turn({{20.05, -27.}, {25., -27.}, {26., -26.},
                                         {26., -24.}, {25., -23.}, {20.05, -23.}}), darkSteel);
}

void addFasteners(Assembly& assembly, const TDF_Label& root) {
    const auto fasteners = assembly.group(root, "紧固件");
    const auto screw = assembly.define("内六角螺钉", socketScrew(4.5, 19.), black);
    int index = 0;
    for (auto [x, y] : coverHoles)
        assembly.place(fasteners, screw, "压盖螺钉 " + std::to_string(++index), {x, y, 30.});
    const auto bolt = assembly.define("内六角螺栓", socketScrew(6.8, 24.), darkSteel);
    const auto washer = assembly.define("平垫圈", turn({{4.2, 0.}, {8.5, 0.}, {8.5, 1.4}, {4.2, 1.4}}, 0.), steel);
    index = 0;
    for (auto [x, z] : footHoles) {
        const auto number = std::to_string(++index);
        assembly.place(fasteners, washer, "平垫圈 " + number, {x, 26., z}, true);
        assembly.place(fasteners, bolt, "底座螺栓 " + number, {x, 27.4, z}, true);
    }
}

std::string makeStep() {
    Handle(TDocStd_Document) doc;
    XCAFApp_Application::GetApplication()->NewDocument("BinXCAF", doc);
    Assembly assembly(doc);
    const auto root = assembly.group({}, "传动轴支承总成");
    addHousing(assembly, root);
    addBearing(assembly, root);
    addShaft(assembly, root);
    addFasteners(assembly, root);
    assembly.finish();

    STEPCAFControl_Writer writer;
    DESTEP_Parameters params;
    params.WriteSchema = DESTEP_Parameters::WriteMode_StepSchema_AP242DIS;
    std::ostringstream output;
    if (!writer.Transfer(doc, params) || writer.WriteStream(output) != IFSelect_RetDone || !output)
        throw std::runtime_error("STEP serialization failed");
    return std::move(output).str();
}
} // namespace

int main(int argc, char** argv) try {
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() != 2 || !rcv::isLocalPath(args.at(1))) {
        QTextStream(stderr) << "Usage: bearing_example <new local output.step>\n";
        return 2;
    }

    // OCCT trims product names byte by byte. In some locales a trailing
    // UTF-8 continuation byte (e.g. 0xA0 in 珠) is classified as whitespace.
    std::setlocale(LC_CTYPE, "C");
    const auto bytes = makeStep();
    if (!QByteArrayView(bytes.data(), qsizetype(bytes.size())).isValidUtf8())
        throw std::runtime_error("STEP writer produced an invalid UTF-8 product name");
    QFile file(args.at(1));
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        QTextStream(stderr) << "Cannot create a new STEP file. " << file.errorString() << '\n';
        return 1;
    }
    const auto size = static_cast<qint64>(bytes.size());
    const bool written = size > 0 && file.write(bytes.data(), size) == size && file.flush();
    file.close();
    if (!written || file.error() != QFileDevice::NoError) {
        QTextStream(stderr) << "Failed to write the STEP file.\n";
        if (!file.remove()) QTextStream(stderr) << "Failed to remove the incomplete output.\n";
        return 1;
    }
    QTextStream(stdout) << "Bearing assembly written (" << size << " bytes).\n";
    return 0;
} catch (const Standard_Failure& failure) {
    QTextStream(stderr) << "OCCT error. " << failure.GetMessageString() << '\n';
    return 1;
} catch (const std::exception& error) {
    QTextStream(stderr) << error.what() << '\n';
    return 1;
}
