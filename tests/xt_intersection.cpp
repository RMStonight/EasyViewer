#include "cad/XtIntersection.h"
#include "cad/XtGeometry.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRep_Tool.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Plane.hxx>
#include <Geom_OffsetSurface.hxx>
#include <Geom_SphericalSurface.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <source_location>
#include <string>

namespace {
void check(bool ok, std::source_location here = std::source_location::current()) {
    if (!ok) throw std::runtime_error("intersection mismatch at line "+std::to_string(here.line()));
}

void checkEdge(const TopoDS_Edge& edge, const QVector<gp_Pnt>& guide, GeomAbs_CurveType type) {
    check(!edge.IsNull() && BRepCheck_Analyzer(edge).IsValid());
    check(BRepAdaptor_Curve(edge).GetType() == type);
    check(BRep_Tool::Pnt(TopExp::FirstVertex(edge,true)).Distance(guide.front()) < 1.e-7);
    check(BRep_Tool::Pnt(TopExp::LastVertex(edge,true)).Distance(guide.back()) < 1.e-7);
}

void checkTrimmedFace() {
    using namespace rcv::xt;
    // A many-sided face in YZ plus an unbounded plane which must fail
    // both attempts. Repeated Y coordinates alone cannot identify a vertex.
    Nodes nodes;
    nodes[1] = {14,{0,0,0,0,0,2,0,3,'+'}};
    nodes[2] = {15,{0,0,10,1,0}};
    nodes[3] = {50,{0,0,0,0,0,0,'+',0,0,0,1,0,0,0,1,0}};
    nodes[4] = {14,{0,0,0,0,0,0,0,3,'+'}};
    constexpr int n = 64;
    QVector<gp_Pnt> source;
    for (int i = 0; i < n; ++i) {
        const double angle = 2.*std::numbers::pi*i/n;
        source.append({0.,50.*std::cos(angle),20.*std::sin(angle)});
    }
    for (int i = 0; i < n; ++i) {
        const int id = 10+5*i;
        const double next = 10+5*((i+1)%n), prev = 10+5*((i+n-1)%n);
        const auto& p = source.at(i);
        const auto dir = gp_Vec(source.at((i+n-1)%n),p).Normalized();
        nodes[id] = {17,{0,2,next,prev,id+1.,0,id+3.,0,0,'+'}};
        nodes[id+1] = {18,{0,0,0,0,0,id+2.,0}};
        nodes[id+2] = {29,{0,0,0,0,0,0,p.Y(),p.Z()}};
        nodes[id+3] = {16,{0,0,0,0,0,0,id+4.}};
        nodes[id+4] = {30,{0,0,0,0,0,0,'+',0,p.Y(),p.Z(),0,dir.Y(),dir.Z()}};
    }
    const std::function<bool()> cancel;
    const Geometry geometry(nodes,1.,cancel);
    const auto part = geometry.build({1,4},{});
    const auto& stats = part.stats;
    check(part.surfaces == 1 && part.omitted == 1 && !part.approximate && part.triangles > 0);
    check(part.original.Extent() == 2*n+1);
    check(stats.retries == 1 && !stats.recovered && stats.retryNs > 0);
    check(stats.boundaryNs > 0 && stats.validationNs > 0 && stats.meshNs > 0);
    check(stats.firstNs+stats.retryNs == stats.boundaryNs+stats.validationNs+stats.meshNs);

    // Projected endpoints outside the exact tolerance must remain ineligible
    // even when the wide-axis search puts them inside the candidate window.
    nodes[12].values[5] = 1.2e-5;
    source[0].SetX(1.2e-5);
    const auto moved = geometry.build({1},{});
    check(moved.approximate + moved.omitted == 1);
    bool rejected = false;
    for (TopExp_Explorer it(moved.shape,TopAbs_VERTEX); it.More(); it.Next()) {
        const auto p = BRep_Tool::Pnt(TopoDS::Vertex(it.Current()));
        const bool match = std::any_of(source.cbegin(),source.cend(),
                                       [&](const gp_Pnt& v) { return v.Distance(p) < 1.e-5; });
        check(moved.original.Contains(it.Current()) == match);
        rejected |= !match;
    }
    check(rejected);
}

Handle(Geom_BSplineSurface) ruledPatch() {
    TColgp_Array2OfPnt poles(1,4,1,2);
    TColStd_Array2OfReal weights(1,4,1,2);
    for (int i = 1; i <= 4; ++i) {
        poles(i,1) = gp_Pnt(2.*i,i%2,-2.-.2*i);
        poles(i,2) = gp_Pnt(2.*i+.2*i,2.+.4*i,4.-.3*i);
        weights(i,1) = 1.+.1*i;
        weights(i,2) = 1.-.05*i;
    }
    TColStd_Array1OfReal u(1,3), v(1,2);
    TColStd_Array1OfInteger mu(1,3), mv(1,2);
    u(1) = 0.; u(2) = .43; u(3) = 1.;
    v(1) = 0.; v(2) = 1.;
    mu(1) = mu(3) = 3; mu(2) = 1;
    mv(1) = mv(2) = 2;
    return new Geom_BSplineSurface(poles,weights,u,v,mu,mv,2,1);
}

Handle(Geom_BSplineSurface) periodicCylinder() {
    TColgp_Array2OfPnt poles(1,8,1,2);
    TColStd_Array2OfReal weights(1,8,1,2);
    for (int i = 1; i <= 8; ++i) {
        const double angle = (i-1)*std::numbers::pi/4.;
        const double w = i%2 ? 1. : std::sqrt(.5);
        for (int j = 1; j <= 2; ++j) {
            poles(i,j) = gp_Pnt(7.*std::cos(angle)/w,7.*std::sin(angle)/w,2.*j-3.);
            weights(i,j) = w;
        }
    }
    TColStd_Array1OfReal u(1,5), v(1,2);
    TColStd_Array1OfInteger mu(1,5), mv(1,2);
    for (int i = 1; i <= 5; ++i) {
        u(i) = i-1;
        mu(i) = 2;
    }
    v(1) = 0.; v(2) = 1.;
    mv(1) = mv(2) = 2;
    return new Geom_BSplineSurface(poles,weights,u,v,mu,mv,2,1,true,false);
}
}

int main() {
    using rcv::xt::exactIntersection;
    checkTrimmedFace();
    const Handle(Geom_Plane) plane = new Geom_Plane(gp::Origin(),gp::DZ());
    const Handle(Geom_Plane) cross = new Geom_Plane(gp_Pnt(3,0,0),gp::DX());
    const QVector<gp_Pnt> line{{3,1,0},{3,0,0},{3,-1,0}};
    checkEdge(exactIntersection(cross,plane,line,false,0.),line,GeomAbs_Line);
    check(exactIntersection(plane,plane,line,false,0.).IsNull());

    const Handle(Geom_Surface) cylinder = new Geom_CylindricalSurface(gp_Ax3(),7.);
    const auto onCircle = [](double t){ return gp_Pnt(7.*std::cos(t),7.*std::sin(t),0.); };
    QVector<gp_Pnt> arc;
    for (int i = -3; i <= 3; ++i) arc.append(onCircle(i*.2));
    checkEdge(exactIntersection(cylinder,plane,arc,false,.1),arc,GeomAbs_Circle);
    std::reverse(arc.begin(),arc.end());
    checkEdge(exactIntersection(plane,cylinder,arc,false,.1),arc,GeomAbs_Circle);
    check(exactIntersection(plane,cylinder,arc,true,.1).IsNull());
    check(exactIntersection(plane,cylinder,arc,false,.001).IsNull());
    check(exactIntersection(plane,cylinder,arc,false,std::numeric_limits<double>::infinity()).IsNull());
    std::swap(arc[2],arc[3]);
    check(exactIntersection(plane,cylinder,arc,false,10.).IsNull());
    std::swap(arc[2],arc[3]);
    arc[2].SetZ(.001);
    check(exactIntersection(plane,cylinder,arc,false,10.).IsNull());
    QVector<gp_Pnt> ring;
    for (int i = 0; i <= 8; ++i) ring.append(onCircle(i*std::numbers::pi/4.));
    checkEdge(exactIntersection(cylinder,plane,ring,true,1.),ring,GeomAbs_Circle);
    check(exactIntersection(cylinder,plane,{onCircle(0.),onCircle(1.e-6)},true,1.).IsNull());
    check(exactIntersection(cylinder,plane,{onCircle(0.),onCircle(.2)},false,30.).IsNull());
    checkEdge(exactIntersection(periodicCylinder(),plane,ring,true,1.),ring,GeomAbs_BSplineCurve);

    // Two cylinders of unequal radii cut a pair of non-conic, closed
    // branches. Verify the whole upper branch, including between guides.
    const Handle(Geom_Surface) barrel = new Geom_CylindricalSurface(gp_Ax3(gp::Origin(),gp::DX()),11.);
    QVector<gp_Pnt> upper;
    for (int i = 0; i <= 24; ++i) {
        auto p = onCircle(i*std::numbers::pi/12.);
        p.SetZ(std::sqrt(121.-p.Y()*p.Y()));
        upper.append(p);
    }
    auto closed = exactIntersection(cylinder,barrel,upper,true,.12);
    checkEdge(closed,upper,GeomAbs_BSplineCurve);
    const BRepAdaptor_Curve trace(closed);
    check(trace.Continuity() >= GeomAbs_C1);
    for (int i = 0; i <= 400; ++i) {
        const auto p = trace.Value(std::lerp(trace.FirstParameter(),trace.LastParameter(),i/400.));
        check(p.Z() > 0. && std::abs(std::hypot(p.X(),p.Y())-7.) < 1.e-7);
        check(std::abs(std::hypot(p.Y(),p.Z())-11.) < 1.e-7);
    }
    auto part = upper.mid(3,9);
    std::reverse(part.begin(),part.end());
    checkEdge(exactIntersection(cylinder,barrel,part,false,.12),part,GeomAbs_BSplineCurve);
    check(exactIntersection(cylinder,barrel,part,false,.001).IsNull());
    check(exactIntersection(cylinder,barrel,part,true,.12).IsNull());
    std::swap(part[2],part[3]);
    check(exactIntersection(cylinder,barrel,part,false,1.).IsNull());
    std::swap(part[2],part[3]);
    part[1].SetZ(part[1].Z()+.001);
    check(exactIntersection(cylinder,barrel,part,false,1.).IsNull());
    part[1].SetZ(-upper[10].Z());
    check(exactIntersection(cylinder,barrel,part,false,.12).IsNull());
    check(exactIntersection(cylinder,cylinder,ring,true,1.).IsNull());

    // Internal tangency. The contact and opposite generator alone fit
    // two arcs, so an interior guide is needed to identify the branch.
    const Handle(Geom_Surface) innerCylinder = new Geom_CylindricalSurface(gp_Ax3(),2.);
    const Handle(Geom_Surface) large = new Geom_CylindricalSurface(gp_Ax3({-3.,0.,0.},gp::DY()),5.);
    for (double sy : {-1.,1.}) for (double sz : {-1.,1.}) {
        QVector<gp_Pnt> path;
        for (int i = 0; i <= 32; ++i) {
            const double angle = i*std::numbers::pi/32.;
            const double x = 2.*std::cos(angle);
            path.append({x,sy*2.*std::sin(angle),sz*std::sqrt(25.-(x+3.)*(x+3.))});
        }
        const auto e = exactIntersection(innerCylinder,large,path,false,.03);
        checkEdge(e,path,GeomAbs_BSplineCurve);
        const BRepAdaptor_Curve c(e);
        check(c.IsRational() && c.Degree() == 4);
        for (int i = 1; i < 200; ++i) {
            const auto p = c.Value(std::lerp(c.FirstParameter(),c.LastParameter(),i/200.));
            check(sy*p.Y() > 0. && sz*p.Z() > 0.);
            check(std::abs(std::hypot(p.X(),p.Y())-2.) < 1.e-9);
            check(std::abs(std::hypot(p.X()+3.,p.Z())-5.) < 1.e-9);
        }
        check(exactIntersection(innerCylinder,large,{path.front(),path.back()},false,10.).IsNull());
        std::reverse(path.begin(),path.end());
        checkEdge(exactIntersection(large,innerCylinder,path,false,.03),path,GeomAbs_BSplineCurve);
        path[3].SetY(-path[3].Y());
        check(exactIntersection(innerCylinder,large,path,false,10.).IsNull());
    }

    // A meridian circle rotated about Z and a native torus give the
    // same noncircular section at x = 3. Check both source encodings.
    const Handle(Geom_Surface) torus = new Geom_ToroidalSurface(gp_Ax3(),7.,2.);
    const Handle(Geom_Circle) profile = new Geom_Circle(gp_Ax2({7.,0.,0.},gp::DY()),2.);
    const Handle(Geom_Surface) spun = new Geom_SurfaceOfRevolution(profile,gp::OZ());
    QVector<gp_Pnt> cut;
    for (int i = -10; i <= 10; ++i) {
        const double r = 7.+2.*std::cos(i*.1);
        cut.append({3.,std::sqrt(r*r-9.),2.*std::sin(i*.1)});
    }
    for (const auto& surface : {torus,spun}) {
        const auto e = exactIntersection(surface,cross,cut,false,.02);
        checkEdge(e,cut,GeomAbs_BSplineCurve);
        const BRepAdaptor_Curve c(e);
        for (int i = 0; i <= 200; ++i) {
            const auto p = c.Value(std::lerp(c.FirstParameter(),c.LastParameter(),i/200.));
            check(std::abs(p.X()-3.) < 1.e-7 && p.Y()>0.);
            check(std::abs(std::hypot(std::hypot(p.X(),p.Y())-7.,p.Z())-2.) < 1.e-7);
        }
    }
    const Handle(Geom_Surface) sphere = new Geom_SphericalSurface(gp_Ax3({1.,0.,0.},gp::DZ()),7.);
    cut.clear();
    for (int i = 130; i <= 200; i+=5) {
        const double r = 7.+2.*std::cos(i*.01), x = 2.5+14.*std::cos(i*.01);
        cut.append({x,std::sqrt(r*r-x*x),2.*std::sin(i*.01)});
    }
    checkEdge(exactIntersection(sphere,torus,cut,false,.2),cut,GeomAbs_BSplineCurve);

    // A laterally displaced cylinder cuts the torus on two sides. This
    // is a quartic section, not an iso or a surface-of-revolution circle.
    const Handle(Geom_Surface) shiftedBarrel =
        new Geom_CylindricalSurface(gp_Ax3({1.,0.,0.},gp::DZ()),7.);
    cut.clear();
    for (int i=13;i<=18;++i) {
        const double r=7.+2.*std::cos(i*.1), x=(r*r-48.)/2.;
        cut.append({x,std::sqrt(r*r-x*x),2.*std::sin(i*.1)});
    }
    const auto quartic=exactIntersection(torus,shiftedBarrel,cut,false,.2);
    checkEdge(quartic,cut,GeomAbs_BSplineCurve);
    const BRepAdaptor_Curve qcut(quartic);
    for (int i=0;i<=200;++i) {
        const auto p=qcut.Value(std::lerp(qcut.FirstParameter(),qcut.LastParameter(),i/200.));
        check(p.Y()>0. && std::abs(std::hypot(p.X()-1.,p.Y())-7.)<1.e-7);
        check(std::abs(std::hypot(std::hypot(p.X(),p.Y())-7.,p.Z())-2.)<1.e-7);
    }
    cut[2].SetY(-cut[2].Y());
    check(exactIntersection(torus,shiftedBarrel,cut,false,.2).IsNull());

    const Handle(Geom_Surface) cone = new Geom_ConicalSurface(gp_Ax3(),.4,1.);
    QVector<gp_Pnt> hyperbola;
    for (double y : {-2.,0.,2.}) hyperbola.append({3.,y,(std::hypot(3.,y)-1.)/std::tan(.4)});
    checkEdge(exactIntersection(cone,cross,hyperbola,false,1.),hyperbola,GeomAbs_Hyperbola);

    // Independently intersect each ruling in Cartesian space. Check many
    // between-guide points, spanning both sides of the nonuniform knot.
    auto patch = ruledPatch();
    const auto point = [&](double t) {
        const auto p = patch->Value(t,0.), q = patch->Value(t,1.);
        return p.Translated(gp_Vec(p,q)*(-p.Z()/(q.Z()-p.Z())));
    };
    QVector<gp_Pnt> guide;
    for (int i = 0; i <= 12; ++i) guide.append(point(i/12.));
    const auto edge = exactIntersection(patch,plane,guide,false,.3);
    checkEdge(edge,guide,GeomAbs_BSplineCurve);
    const BRepAdaptor_Curve section(edge);
    check(section.Continuity() >= GeomAbs_C1);
    for (int i = 0; i <= 200; ++i) check(section.Value(i/200.).Distance(point(i/200.)) < 1.e-8);
    patch->ExchangeUV();
    checkEdge(exactIntersection(plane,patch,guide,false,.3),guide,GeomAbs_BSplineCurve);
    check(exactIntersection(plane,patch,line,false,100.).IsNull());

    // No extrapolation across a nearly coplanar, strictly one-sided patch.
    patch->ExchangeUV();
    for (int i = 1; i <= 4; ++i) {
        patch->SetPole(i,1,{0.,double(i),8.e-8},1.);
        patch->SetPole(i,2,{100.,double(i),2.e-7},1.);
    }
    const double outsideX = -200./3.;
    check(exactIntersection(plane,patch,{{outsideX,1,0},{outsideX,2,0},{outsideX,4,0}},false,.1).IsNull());

    // A non-ruled surface whose v=1/2 iso lies in the XY plane.
    patch->IncreaseDegree(2,2);
    for (int i = 1; i <= 4; ++i) {
        for (int j = 1; j <= 3; ++j)
            patch->SetPole(i,j,{double(i),double(i%2+j%2),j-2.});
    }
    guide.clear();
    for (int i = 0; i <= 12; ++i) guide.append(patch->Value(i/12.,.5));
    checkEdge(exactIntersection(plane,patch,guide,false,.3),guide,GeomAbs_BSplineCurve);
    patch->SetPole(2,2,{2,0,1.e-4});
    // The old v=1/2 iso no longer lies on the plane. At this symmetric
    // extremum the new section nevertheless moves in Y only to second
    // order. Recover the non-iso and check its two independent UV traces.
    check(rcv::xt::intersection::isoSections(plane->Pln(),patch,guide[6]).isEmpty());
    const auto shifted=exactIntersection(plane,patch,guide,false,.3);
    checkEdge(shifted,guide,GeomAbs_BSplineCurve);
    const BRepAdaptor_Curve lifted(shifted);
    double a,b;
    const auto shiftedUV=BRep_Tool::CurveOnSurface(shifted,patch,TopLoc_Location(),a,b);
    check(shiftedUV && a==lifted.FirstParameter() && b==lifted.LastParameter());
    double movement=0.;
    for (int j=0;j<=300;++j) {
        const double t=std::lerp(a,b,j/300.);
        const auto uv=shiftedUV->Value(t);
        movement=std::max(movement,std::abs(uv.Y()-.5));
        check(std::abs(lifted.Value(t).Z())<1.e-8);
        check(lifted.Value(t).Distance(patch->Value(uv.X(),uv.Y()))<1.e-7);
    }
    check(movement>1.e-5);
    patch->SetPole(2,2,{2,0,.05});
    check(exactIntersection(plane,patch,guide,false,10.).IsNull());

    // A parabolic extrusion intersects the cylinder in two branches.
    // Sample the positive graph and validate it between guide points.
    TColgp_Array2OfPnt rails(1,3,1,2);
    for (int i=1;i<=3;++i) {
        rails(i,1)={4.*(i-2),i==2?4.:2.,-15.};
        rails(i,2)={4.*(i-2),i==2?4.:2.,15.};
    }
    TColStd_Array1OfReal range(1,2);
    TColStd_Array1OfInteger mu(1,2),mv(1,2);
    range(1)=0.; range(2)=1.;
    mu(1)=mu(2)=3;
    mv(1)=mv(2)=2;
    Handle(Geom_BSplineSurface) sheet=new Geom_BSplineSurface(rails,range,range,mu,mv,2,1);
    guide.clear();
    for (int i=-6;i<=6;++i) {
        const double x=i*.6,y=3.-x*x/16.;
        guide.append({x,y,std::sqrt(121.-y*y)});
    }
    const auto edge3=exactIntersection(sheet,barrel,guide,false,.05);
    checkEdge(edge3,guide,GeomAbs_BSplineCurve);
    const BRepAdaptor_Curve curve3(edge3);
    for (const Handle(Geom_Surface)& s : {Handle(Geom_Surface)(sheet),barrel}) {
        const auto uv=BRep_Tool::CurveOnSurface(edge3,s,TopLoc_Location(),a,b);
        check(uv && a==curve3.FirstParameter() && b==curve3.LastParameter());
        for (int i=0;i<=600;++i) {
            const double t=std::lerp(a,b,i/600.);
            const auto p=curve3.Value(t);
            const auto xy=uv->Value(t);
            check(p.Z()>0. && std::abs(std::hypot(p.Y(),p.Z())-11.)<1.e-7);
            check(std::abs(p.Y()-3.+p.X()*p.X()/16.)<1.e-7);
            check(p.Distance(s->Value(xy.X(),xy.Y()))<1.e-7);
        }
    }
    check(exactIntersection(sheet,barrel,guide,false,.0001).IsNull());
    check(exactIntersection(sheet,barrel,guide,true,.05).IsNull());
    std::reverse(guide.begin(),guide.end());
    checkEdge(exactIntersection(barrel,sheet,guide,false,.05),guide,GeomAbs_BSplineCurve);
    std::swap(guide[2],guide[3]);
    check(exactIntersection(sheet,barrel,guide,false,5.).IsNull());
    std::swap(guide[2],guide[3]);
    guide[2].SetZ(-guide[2].Z());
    check(exactIntersection(sheet,barrel,guide,false,5.).IsNull());
    guide[2].SetZ(.0001-guide[2].Z());
    check(exactIntersection(sheet,barrel,guide,false,5.).IsNull());

    const Handle(Geom_Surface) tangent =
        new Geom_CylindricalSurface(gp_Ax3(gp::Origin(),gp::DX()),3.);
    guide.clear();
    for (double x : {-1.,0.,1.}) {
        const double y=3.-x*x/16.;
        guide.append({x,y,std::sqrt(9.-y*y)});
    }
    check(exactIntersection(sheet,tangent,guide,false,.2).IsNull());

    // The same transverse cut must work on a checked offset and through
    // a C1 spline knot strictly between successive guides.
    const auto checkSection = [&](const Handle(Geom_Surface)& support) {
        QVector<gp_Pnt> path;
        for (int i=1;i<=9;++i) {
            auto p=support->Value(i/10.,.5);
            p.SetZ(std::sqrt(121.-p.Y()*p.Y()));
            path.append(p);
        }
        const auto edge=exactIntersection(support,barrel,path,false,.3);
        checkEdge(edge,path,GeomAbs_BSplineCurve);
        const BRepAdaptor_Curve c(edge);
        const auto uv=BRep_Tool::CurveOnSurface(edge,support,TopLoc_Location(),a,b);
        check(uv && a==c.FirstParameter() && b==c.LastParameter());
        for (int i=0;i<=500;++i) {
            const double t=std::lerp(a,b,i/500.);
            const auto p=c.Value(t);
            const auto xy=uv->Value(t);
            check(p.Z()>0. && std::abs(std::hypot(p.Y(),p.Z())-11.)<1.e-7);
            check(p.Distance(support->Value(xy.X(),xy.Y()))<1.e-7);
        }
    };
    checkSection(new Geom_OffsetSurface(sheet,.25));
    sheet->IncreaseDegree(3,1);
    sheet->InsertUKnot(.473,2,Precision::PConfusion());
    for (int j:{1,2}) sheet->SetPole(2,j,sheet->Pole(2,j).Translated({0.,.1,0.}));
    check(sheet->IsCNu(1) && !sheet->IsCNu(2));
    checkSection(sheet);
}
