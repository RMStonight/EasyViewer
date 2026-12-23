#include "cad/XtSplines.h"
#include "cad/XtOffsetTrim.h"

#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Ellipse.hxx>
#include <Geom_Plane.hxx>
#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>

using namespace rcv::xt;
namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
void reject(auto action, const char* what) {
    try { action(); }
    catch (const std::runtime_error&) { return; }
    throw std::runtime_error(what);
}

void offsetRims() {
    // Changing the speed of a planar strip across a C0 knot leaves the
    // normal intact. A crease or an interior rather than boundary iso fails.
    TColgp_Array2OfPnt net(1,2,1,3);
    for (int i=1;i<=2;++i) {
        net(i,1)={double(i),0.,0.};
        net(i,2)={double(i),1.,0.};
        net(i,3)={double(i),4.,0.};
    }
    TColStd_Array1OfReal u(1,2), v(1,3);
    TColStd_Array1OfInteger mu(1,2), mv(1,3);
    u(1)=v(1)=0.; u(2)=v(3)=1.; v(2)=.5;
    mu(1)=mu(2)=mv(1)=mv(3)=2; mv(2)=1;
    Handle(Geom_BSplineSurface) sheet=new Geom_BSplineSurface(net,u,v,mu,mv,1,1);
    const gp_Pln plane({0,0,2},gp::DZ());
    require(preview::planarRim(sheet,plane,2.,{0,1},{0,0}),"one-sided offset rim");
    require(!preview::planarRim(sheet,plane,2.,{.5,0},{.5,1}),"interior offset iso");
    require(!preview::planarRim(sheet,plane,-2.,{1,0},{1,1}),"reversed offset");
    sheet->SetPole(1,3,{1.,4.,1.});
    require(!preview::planarRim(sheet,plane,2.,{0,0},{0,1}),"offset normal discontinuity");
    Handle(Geom_OffsetSurface) flat=new Geom_OffsetSurface(new Geom_Plane(gp_Ax3()),2.);
    require(preview::followsOffset(flat,plane,{0,0,2},{2,0,2},{3,0,2}),"short continuation");
    require(!preview::followsOffset(flat,plane,{0,0,2},{2,0,2},{1,0,2}),"backtracking continuation");
    require(!preview::followsOffset(flat,plane,{0,0,2},{2,0,2},{3,0,2.001}),"off-surface tail");
}
}

int main() try {
    offsetRims();
    // A quarter circle with a non-unit middle weight. Extra storage at the
    // ends of the three transmit arrays must never become an extra knot/pole.
    constexpr double w = std::numbers::sqrt2 / 2.;
    constexpr double unset = std::numeric_limits<double>::quiet_NaN();
    Nodes nodes{
        {1, {45, {1.,0.,0.,1., w,w,0.,w, 0.,1.,0.,1., unset}}},
        {2, {127, {3.,3.,unset}}},
        {3, {128, {-2.,4.,unset}}},
        {4, {45, {1.,0.,1., w,w,w, 0.,1.,1.}}},
    };
    const Node arc{136, {2,3,4,2,4,0,0,1,4,1,2,3}};
    const auto curve = splineCurve(nodes, arc, 1000.);
    require(curve->IsRational() && curve->Value(1.).Distance({1000.*w,1000.*w,0.}) < 1.e-9,
            "rational curve or source unit");
    auto uv = arc;
    uv.values[2] = 3;
    uv.values[9] = 4;
    require(parameterCurve(nodes, uv)->Value(1.).Distance({w,w}) < 1.e-12, "UV weight or scale");

    // Matching endpoints do not suffice for a pcurve shared by two
    // supports. Changing only its interior must invalidate the trace.
    const Handle(Geom_Surface) plane = new Geom_Plane(gp_Ax3());
    const auto unitArc = splineCurve(nodes,arc,1.);
    const auto trace = parameterCurve(nodes,uv);
    require(trimDeviation(unitArc,trace,plane,-2.,4.) < 1.e-9, "coincident trim");
    const auto fragment = parameterCurve(nodes,uv);
    fragment->Segment(-1.,2.);
    require(tracesAgree(unitArc,fragment,plane,trace,plane,-1.,2.,1.e-5), "trim after seam split");
    require(!tracesAgree(unitArc,fragment,plane,trace,plane,-2.,2.,1.e-5), "incomplete split coverage");
    trace->SetPole(2,{1.,1.001});
    require(!tracesAgree(unitArc,fragment,plane,trace,plane,-1.,2.,1.e-5), "wrong source trim");
    const double deviation = trimDeviation(unitArc,trace,plane,-2.,4.);
    require(deviation > 4.e-4 && deviation < 5.e-4, "missed interior pcurve discrepancy");
    require(trimDeviation(unitArc,trace,plane,1.,1.) > 1.e-5, "accepted an empty trim");

    // A generator with a jump in parameter speed at the interior knot.
    const Handle(Geom_Surface) cone = new Geom_ConicalSurface(gp_Ax3(),.4,2.);
    TColgp_Array1OfPnt poles(1,3);
    TColStd_Array1OfReal knots(1,3);
    TColStd_Array1OfInteger mult(1,3);
    knots(1) = 0.; knots(2) = .41; knots(3) = 1.;
    mult(1) = mult(3) = 2; mult(2) = 1;
    for (int i = 1; i <= 3; ++i) poles(i) = cone->Value(.3,i*i);
    const Handle(Geom_BSplineCurve) generator = new Geom_BSplineCurve(poles,knots,mult,1);
    const auto side = sideTrim(generator,cone,0.,1.,1.e-6);
    require(side && trimDeviation(generator,side,cone,0.,1.) < 1.e-9, "one-sided UV derivatives");
    generator->SetPole(2,{0.,0.,0.});
    require(!sideTrim(generator,cone,0.,1.,1.e-6), "accepted off-surface generator");

    // x=4 cos(t), y=4 sin(t), z=3 cos(t), crossing the periodic seam.
    const Handle(Geom_Surface) cylinder = new Geom_CylindricalSurface(gp_Ax3(),4.);
    const gp_Ax2 frame({0,0,0},{-3,0,4},{4,0,3});
    Handle(Geom_Curve) section = new Geom_Ellipse(frame,5.,4.);
    const auto cylSide = sideTrim(section,cylinder,4.6,7.5,1.e-6);
    require(cylSide && trimDeviation(section,cylSide,cylinder,4.6,7.5)<=1.e-6,
            "oblique elliptic section across seam");
    section->Translate({.002,0.,0.});
    require(!sideTrim(section,cylinder,4.6,7.5,1.e-6), "accepted offset ellipse");

    // A 3 x 2 net with V varying fastest. A transposed net cannot yield
    // this cylindrical patch, even at the middle of the parameter domain.
    nodes[5] = {45, {1.,0.,0.,1., 1.,0.,2.,1., w,w,0.,w, w,w,2.*w,w, 0.,1.,0.,1., 0.,1.,2.,1.}};
    nodes[6] = {127, {2.,2.}};
    nodes[7] = {128, {0.,1.}};
    const Node patch{126, {0,0,2,1,3,2,4,4,2,2,1,0,0,4,4,5,2,6,3,7}};
    const auto surface = splineSurface(nodes, patch, 25.4);
    const gp_Pnt expected(25.4*w,25.4*w,12.7);
    require(surface->Value(1.,.25).Distance(expected) < 1.e-10, "surface order, weights or scale");

    // A periodic uniform quadratic with two repeated control points.
    nodes[8] = {45, {1.,0., 0.,1., -1.,0., 0.,-1., 1.,0., 0.,1.}};
    nodes[9] = {127, {1,1,1,1,1,1,1,1,1}};
    nodes[10] = {128, {-2.,-1.,0.,1.,2.,3.,4.,5.,6.}};
    const Node periodic{136, {2,6,2,9,3,1,1,0,2,8,9,10}};
    const auto loop = parameterCurve(nodes, periodic);
    require(loop->IsPeriodic() && loop->FirstParameter() == 0. && loop->LastParameter() == 4.
            && loop->Value(0.).Distance({.5,.5}) < 1.e-10
            && loop->Value(-.125).Distance(loop->Value(3.875)) < 1.e-10, "periodic storage");

    reject([&]{ splineCurve(nodes, uv, 1.); }, "accepted UV poles in 3D");
    reject([&]{ splineCurve(nodes, arc, unset); }, "accepted invalid unit");
    auto malformed = patch;
    malformed.values[4] = malformed.values[5] = std::numeric_limits<int>::max();
    reject([&]{ splineSurface(nodes, malformed, 1.); }, "accepted overflowing dimensions");
    malformed = arc;
    malformed.values[0] = 0.;
    reject([&]{ splineCurve(nodes, malformed, 1.); }, "accepted zero degree");
    malformed = arc;
    malformed.values[9] = 0.;
    reject([&]{ splineCurve(nodes, malformed, 1.); }, "accepted missing controls");
    reject([&]{ splineCurve(nodes, arc, 1.e12); }, "accepted out-of-range pole");
    malformed = arc;
    malformed.values[6] = 2;
    reject([&]{ splineCurve(nodes, malformed, 1.); }, "accepted invalid closed flag");
    nodes[1].values[7] = 0.;
    reject([&]{ splineCurve(nodes, arc, 1.); }, "accepted zero weight");
    nodes[2].values[1] = 2.;
    reject([&]{ splineSurface(nodes, patch, 1.); }, "accepted wrong knot multiplicity");
    nodes[2].values[1] = 3.;
    nodes[3].values[1] = nodes[3].values[0];
    reject([&]{ parameterCurve(nodes, uv); }, "accepted duplicate knot");
    nodes[3].values[1] = unset;
    reject([&]{ parameterCurve(nodes, uv); }, "accepted missing knot");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
