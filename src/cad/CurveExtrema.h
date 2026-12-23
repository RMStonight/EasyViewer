#pragma once

#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>

#include <optional>
#include <vector>

namespace rcv {
struct CurveExtremum {
    gp_Pnt point;
    double parameter;
};

// Interior extrema of the world X, Y, Z coordinates of a finite circular
// or elliptical edge. A full turn may also have an extremum on its seam.
std::vector<CurveExtremum> curveExtrema(const TopoDS_Shape& edge);
std::optional<gp_Pnt> curveExtremum(const TopoDS_Shape& edge, double parameter);
}
