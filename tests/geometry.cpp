#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <GProp_GProps.hxx>
#include <Standard_Version.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>

int main() {
    constexpr std::array lengths{7.125, 13.625, 27.};
    const auto box = BRepPrimAPI_MakeBox(lengths[0], lengths[1], lengths[2]).Shape();
    TopTools_IndexedMapOfShape edges;
    TopExp::MapShapes(box, TopAbs_EDGE, edges);
    std::array<double, 12> measured{};
    if (edges.Extent() != int(measured.size())) return 1;
    for (int i = 1; i <= edges.Extent(); ++i) {
        GProp_GProps line;
        BRepGProp::LinearProperties(edges(i), line);
        measured[i - 1] = line.Mass();
    }
    std::sort(measured.begin(), measured.end());
    for (size_t i = 0; i < measured.size(); ++i) {
        if (!(std::abs(measured[i] - lengths[i / 4]) < 1e-9)) return 2;
    }
    GProp_GProps volume;
    BRepGProp::VolumeProperties(box, volume);
    std::cout.precision(12);
    std::cout << "OCCT " << OCC_VERSION_COMPLETE << " | 12 edges: "
              << measured[0] << ", " << measured[4] << ", " << measured[8]
              << " mm | volume: " << volume.Mass() << " mm^3\n";
    return std::abs(volume.Mass() - lengths[0] * lengths[1] * lengths[2]) < 1e-8 ? 0 : 3;
}
