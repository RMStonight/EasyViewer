#include "cad/CurveExtrema.h"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Circ.hxx>
#include <gp_Elips.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace {
void check(bool ok) {
    if (!ok) throw std::runtime_error("curve extremum mismatch");
}
bool contains(const std::vector<rcv::CurveExtremum>& hits, const gp_Pnt& p) {
    return std::any_of(hits.begin(), hits.end(), [&](const auto& hit){
        return hit.point.Distance(p) < 1.e-8;
    });
}
}

int main() {
    using namespace rcv;
    constexpr double pi = std::numbers::pi;
    const gp_Circ circle(gp::XOY(), 17.);
    const auto arc = BRepBuilderAPI_MakeEdge(circle, 2.3, 3.7).Edge();
    const auto tips = curveExtrema(arc);
    check(tips.size() == 1 && contains(tips,{-17,0,0}));
    check(std::abs(tips.front().parameter-pi) < 1.e-12);
    check(curveExtremum(arc.Reversed(),pi).has_value());
    check(!curveExtremum(arc,0.) && !curveExtremum(arc,3.));
    check(!curveExtremum(arc,std::numeric_limits<double>::quiet_NaN()));
    const auto wrap = BRepBuilderAPI_MakeEdge(circle, -0.2, 0.6).Edge();
    check(curveExtrema(wrap).size() == 1 && contains(curveExtrema(wrap),{17,0,0}));
    check(curveExtrema(BRepBuilderAPI_MakeEdge(circle,0.,pi/2.).Edge()).empty());
    const auto whole = curveExtrema(BRepBuilderAPI_MakeEdge(circle).Edge());
    check(whole.size() == 4 && contains(whole,{17,0,0}) && contains(whole,{0,-17,0}));

    // In a rotated occurrence the longest X extent is not a local axis tip.
    const auto ellipse = BRepBuilderAPI_MakeEdge(gp_Elips(gp::XOY(),11.,3.)).Edge();
    gp_Trsf transform;
    transform.SetRotation(gp::OZ(),pi/4.);
    transform.SetTranslationPart({100.,30.,15.});
    const auto moved = ellipse.Moved(TopLoc_Location(transform));
    const auto roots = curveExtrema(moved);
    const double radius = std::sqrt(65.);
    check(roots.size() == 4 && contains(roots,{100.+radius,30.+56./radius,15.}));
    check(contains(roots,{100.-56./radius,30.-radius,15.}));
    const gp_Circ tilted(gp_Ax2({0,0,0},{1,2,3}),12.);
    check(curveExtrema(BRepBuilderAPI_MakeEdge(tilted).Edge()).size() == 6);

    check(curveExtrema({}).empty());
    check(curveExtrema(BRepBuilderAPI_MakeVertex({0,0,0}).Vertex()).empty());
    check(curveExtrema(BRepBuilderAPI_MakeEdge(gp_Pnt(),gp_Pnt(1,2,3)).Edge()).empty());
    auto degenerate = BRepBuilderAPI_MakeEdge(circle).Edge();
    BRep_Builder().Degenerated(degenerate,true);
    check(curveExtrema(degenerate).empty());
}
