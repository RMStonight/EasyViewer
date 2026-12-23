#pragma once
#include "cad/XtSplines.h"
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRep_Builder.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <Geom_OffsetSurface.hxx>
#include <Precision.hxx>
#include <TopoDS_Edge.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <type_traits>

// A transverse section whose carriers do not both have implicit equations.
// The source chart only limits the branch and the trim. Solve the two
// surface equations simultaneously in their original parameter domains,
// then check both lifted pcurves against the resulting 3-D edge.
namespace rcv::xt::parametric {
class Section {
    template<class P, class V> struct Jet { P point; V tangent, curvature; };
    using Space = Jet<gp_Pnt,gp_Vec>;
    using Chart = Jet<gp_Pnt2d,gp_Vec2d>;
    struct Station {
        Space space;
        std::array<Chart,2> uv;
        double sine=0.;
    };
    template<class P> using Poles = std::array<P,6>;
    struct Span {
        Poles<gp_Pnt> space;
        std::array<Poles<gp_Pnt2d>,2> uv;
        double dt;
    };
    struct Surface {
        Handle(Geom_Surface) surface;
        double u0,u1,v0,v1,pu,pv;

        bool init(const Handle(Geom_Surface)& s) {
            surface=s;
            auto base=s;
            if (const auto off=Handle(Geom_OffsetSurface)::DownCast(s)) base=off->BasisSurface();
            if (const auto spline=Handle(Geom_BSplineSurface)::DownCast(base)) {
                if (double(spline->NbUPoles())*spline->NbVPoles()>4096. ||
                    spline->UDegree()>8 || spline->VDegree()>8) return false;
            }
            s->Bounds(u0,u1,v0,v1);
            pu=s->IsUPeriodic()?s->UPeriod():0.;
            pv=s->IsVPeriodic()?s->VPeriod():0.;
            return u0<u1 && v0<v1;
        }
        gp_Pnt2d constrain(gp_Pnt2d p) const {
            if (!pu) p.SetX(std::clamp(p.X(),u0,u1));
            if (!pv) p.SetY(std::clamp(p.Y(),v0,v1));
            return p;
        }
        bool seed(const gp_Pnt& point, gp_Pnt2d& uv, double tolerance) const {
            GeomAPI_ProjectPointOnSurf pr(point,surface);
            if (!pr.NbPoints()) return false;
            double u,v;
            pr.LowerDistanceParameters(u,v);
            for (int i=1;i<=pr.NbPoints();++i) {
                if (pr.Distance(i)>tolerance) continue;
                double x,y;
                pr.Parameters(i,x,y);
                const double du=pu?std::remainder(x-u,pu):x-u;
                const double dv=pv?std::remainder(y-v,pv):y-v;
                if (std::abs(du)>Precision::PConfusion() || std::abs(dv)>Precision::PConfusion()) return false;
            }
            uv=constrain({u,v});
            return true;
        }
    };
    struct Frame {
        gp_Pnt point;
        gp_Vec normal,gu,gv,duu,dvv,duv;
        bool evaluate(const Surface& s, const gp_Pnt2d& p) {
            gp_Vec u,v;
            s.surface->D2(p.X(),p.Y(),point,u,v,duu,dvv,duv);
            normal=u.Crossed(v);
            const double area=normal.SquareMagnitude();
            if (!(area>1.e-10*u.SquareMagnitude()*v.SquareMagnitude() && area>1.e-30)) return false;
            gu=v.Crossed(normal)/area;
            gv=normal.Crossed(u)/area;
            normal.Normalize();
            return true;
        }
        gp_Vec2d map(const gp_Vec& v) const { return {v.Dot(gu),v.Dot(gv)}; }
        gp_Vec second(const gp_Vec2d& v) const {
            return duu*(v.X()*v.X())+dvv*(v.Y()*v.Y())+duv*(2.*v.X()*v.Y());
        }
    };

    std::array<Surface,2> sides;
    QVector<Span> spans;
    double minSine=1.;

    // Each Newton step intersects the two tangent planes with the plane
    // through target normal to their common tangent. A tangent or singular
    // contact has no unique continuation and must stay preview-only.
    bool solve(const gp_Pnt& target, Station& s, double limit) const {
        Frame f[2];
        // At shallow angles a numerically converged update can still
        // exceed the stricter, angle-scaled trace budget. Take a few more
        // steps, retaining the smallest joint residual before roundoff.
        Station best;
        constexpr double convergence=1.e-10;
        double residual=convergence;
        for (int step=0; step<12; ++step) {
            for (int i:{0,1}) if (!f[i].evaluate(sides[i],s.uv[i].point)) return false;
            const auto n=f[0].normal, m=f[1].normal, cross=n.Crossed(m);
            const double d=cross.SquareMagnitude();
            if (!(d>1.e-6)) return false;
            const auto x=m.Crossed(cross)/d, y=cross.Crossed(n)/d;
            const auto p=target.Translated(x*n.Dot(gp_Vec(target,f[0].point))+
                                           y*m.Dot(gp_Vec(target,f[1].point)));
            const double separation=std::max(p.Distance(f[0].point),p.Distance(f[1].point));
            if (separation<residual) {
                if (!(p.Distance(target)<=limit)) return false;
                s.sine=std::sqrt(d);
                const auto tangent=cross/s.sine;
                gp_Vec shape[2];
                for (int i:{0,1}) {
                    s.uv[i].tangent=f[i].map(tangent);
                    shape[i]=f[i].second(s.uv[i].tangent);
                }
                const auto acceleration=x*n.Dot(shape[0])+y*m.Dot(shape[1]);
                s.space={p,tangent,acceleration};
                for (int i:{0,1}) s.uv[i].curvature=f[i].map(acceleration-shape[i]);
                if (separation<3.e-9*s.sine) return true;
                residual=separation;
                best=s;
            } else if (residual<convergence && step>6) break;
            if (!(p.Distance(target)<1.e7)) return false;
            for (int i:{0,1}) {
                auto& uv=s.uv[i].point;
                uv=sides[i].constrain(uv.Translated(f[i].map(gp_Vec(f[i].point,p))));
            }
        }
        if (residual>=convergence) return false;
        s=best;
        return true;
    }

    template<class P,class V>
    static Poles<P> hermite(const Jet<P,V>& p,const Jet<P,V>& q,double dt) {
        const auto s=p.tangent*(dt/5.), t=q.tangent*(dt/5.);
        const double k=dt*dt/20.;
        return {p.point,p.point.Translated(s),p.point.Translated(s*2.+p.curvature*k),
                q.point.Translated(t*(-2.)+q.curvature*k),q.point.Translated(-t),q.point};
    }
    template<class P>
    static P value(const Poles<P>& p,double t) {
        P result;
        for (int axis=1;axis<=(std::is_same_v<P,gp_Pnt>?3:2);++axis) {
            double x[6];
            for (int i=0;i<=5;++i) x[i]=p[i].Coord(axis);
            for (int j=5;j>0;--j)
                for (int i=0;i<j;++i) x[i]=std::lerp(x[i],x[i+1],t);
            result.SetCoord(axis,x[0]);
        }
        return result;
    }
    bool follows(const Span& span,const gp_Pnt& a,const gp_Pnt& b,double error,double& sine) const {
        const gp_Vec guide(a,b);
        for (int j=0;j<=5;++j) {
            const auto& p=span.space[j];
            const double t=std::clamp(gp_Vec(a,p).Dot(guide)/guide.SquareMagnitude(),0.,1.);
            if (!(p.Distance(a.Translated(guide*t))<=error)) return false;
            if (j && !(gp_Vec(span.space[j-1],p).Dot(guide)>0.)) return false;
            for (int i:{0,1}) {
                const auto& uv=span.uv[i][j];
                if (!std::isfinite(uv.X()) || !std::isfinite(uv.Y()) ||
                    sides[i].constrain(uv).SquareDistance(uv)!=0.) return false;
            }
        }
        // These local residuals guide subdivision only. Test the full
        // knot range of the actual, assembled curves in finish().
        for (double t:{.5,.2,.8,.35,.65}) {
            const auto p=value(span.space,t);
            std::array<gp_Vec,2> normals;
            for (int i:{0,1}) {
                const auto uv=value(span.uv[i],t);
                gp_Pnt onSurface;
                gp_Vec du,dv;
                sides[i].surface->D1(uv.X(),uv.Y(),onSurface,du,dv);
                if (!(p.Distance(onSurface)<1.e-8*sine)) return false;
                const auto n=du.Crossed(dv);
                if (!(n.SquareMagnitude()>1.e-10*du.SquareMagnitude()*dv.SquareMagnitude() &&
                      n.SquareMagnitude()>1.e-30)) return false;
                normals[i]=n.Normalized();
            }
            const auto tangent=normals[0].Crossed(normals[1]);
            if (!(tangent.Dot(guide)>0. && tangent.SquareMagnitude()>1.e-6)) return false;
            sine=std::min(sine,tangent.Magnitude());
        }
        return true;
    }
    // A source spline may be only C1 at an internal knot. Splitting close
    // to the knot by repeated bisection produces many tiny edges, and at
    // a speed jump may never converge. Instead solve for the crossing.
    bool split(const Station& a,const Station& b,const Span& span,Station& mid) const {
        double best=0., fraction=0., knot=0.;
        int side=0,axis=1;
        for (int i:{0,1}) {
            const auto spline=Handle(Geom_BSplineSurface)::DownCast(sides[i].surface);
            if (!spline) continue;
            for (int c:{1,2}) {
                if (c==1?sides[i].pu:sides[i].pv) continue;
                const double x=a.uv[i].point.Coord(c),y=b.uv[i].point.Coord(c);
                if (x==y) continue;
                const auto& knots=c==1?spline->UKnots():spline->VKnots();
                const double centre=(x+y)/2.;
                const auto it=std::lower_bound(knots.begin(),knots.end(),centre);
                for (auto k=it==knots.begin()?it:it-1;k!=knots.end() && k<=it;++k) {
                    const double t=(*k-x)/(y-x);
                    const double score=std::min(t,1.-t);
                    if (!(score>std::max(best,.005))) continue;
                    best=score; fraction=t; knot=*k; side=i; axis=c;
                }
            }
        }
        if (best==0.) return false;
        const gp_Vec chord(a.space.point,b.space.point);
        for (int i:{0,1}) mid.uv[i].point=sides[i].constrain(value(span.uv[i],fraction));
        auto p=value(span.space,fraction);
        for (int step=0;step<6;++step) {
            if (!solve(p,mid,.25*span.dt)) return false;
            const auto& uv=mid.uv[side];
            const double rate=uv.tangent.Coord(axis);
            if (!(std::abs(rate)>1.e-14)) return false;
            const double shift=(knot-uv.point.Coord(axis))/rate;
            if (std::abs(shift)<1.e-11) {
                const double position=gp_Vec(a.space.point,mid.space.point).Dot(chord)/chord.SquareMagnitude();
                return position>.003 && position<.997;
            }
            if (!(std::abs(shift)<.25*span.dt)) return false;
            p=mid.space.point.Translated(mid.space.tangent*shift);
        }
        return false;
    }

    // C1 internal knots have different one-sided second derivatives. Keep
    // the common point and tangent, but compute curvature from the span
    // that reaches into this interval, not OCCT's default knot side.
    Station inward(Station p,const Station& q) const {
        Frame f[2];
        bool changed=false;
        for (int i:{0,1}) {
            const auto spline=Handle(Geom_BSplineSurface)::DownCast(sides[i].surface);
            if (!spline || spline->IsUPeriodic() || spline->IsVPeriodic() ||
                (spline->IsCNu(2) && spline->IsCNv(2))) continue;
            const auto& pt=p.uv[i].point;
            const auto& to=q.uv[i].point;
            const auto local=[](const TColStd_Array1OfReal& knots,double x,double y) {
                const double inside=std::lerp(x,y,1.e-7);
                auto lo=std::upper_bound(knots.begin(),knots.end(),inside)-knots.begin();
                return std::clamp<int>(lo,1,knots.Length()-1);
            };
            const int u=local(spline->UKnots(),pt.X(),to.X());
            const int v=local(spline->VKnots(),pt.Y(),to.Y());
            if (pt.X()<spline->UKnot(u)-1.e-11 || pt.X()>spline->UKnot(u+1)+1.e-11 ||
                pt.Y()<spline->VKnot(v)-1.e-11 || pt.Y()>spline->VKnot(v+1)+1.e-11) continue;
            if (!changed) {
                for (int j:{0,1}) if (!f[j].evaluate(sides[j],p.uv[j].point)) return p;
                changed=true;
            }
            gp_Pnt point;
            gp_Vec du,dv;
            spline->LocalD2(pt.X(),pt.Y(),u,u+1,v,v+1,point,du,dv,f[i].duu,f[i].dvv,f[i].duv);
        }
        if (changed) {
            const auto n=f[0].normal,m=f[1].normal,cross=n.Crossed(m);
            const auto a=f[0].second(p.uv[0].tangent),b=f[1].second(p.uv[1].tangent);
            p.space.curvature=(m.Crossed(cross)*n.Dot(a)+cross.Crossed(n)*m.Dot(b))/cross.SquareMagnitude();
            p.uv[0].curvature=f[0].map(p.space.curvature-a);
            p.uv[1].curvature=f[1].map(p.space.curvature-b);
        }
        return p;
    }

    bool append(const Station& from,const Station& to,const gp_Pnt& start,const gp_Pnt& end,
                double error,int depth=0) {
        if (depth>14 || spans.size()>=512) return false;
        const auto a=inward(from,to),b=inward(to,from);
        const auto& p=a.space;
        const auto& q=b.space;
        const gp_Vec chord(p.point,q.point);
        const double length=chord.Magnitude();
        if (!(length>Precision::Confusion() && p.tangent.Dot(chord)>0. && q.tangent.Dot(chord)>0.))
            return false;
        const double k=p.curvature.SquareMagnitude()+q.curvature.SquareMagnitude();
        if (!std::isfinite(k)) return false;
        const double dt=length*(1.+std::min(.1,k*length*length/48.));
        const Span span{hermite(p,q,dt),{hermite(a.uv[0],b.uv[0],dt),hermite(a.uv[1],b.uv[1],dt)},dt};
        double sine=std::min(a.sine,b.sine);
        if (follows(span,start,end,error,sine)) {
            minSine=std::min(minSine,sine);
            spans.append(span);
            return true;
        }
        Station mid;
        if (!split(a,b,span,mid)) {
            for (int i:{0,1}) mid.uv[i].point=sides[i].constrain(value(span.uv[i],.5));
            if (!solve(p.point.Translated(chord*.5),mid,.49*length)) return false;
        }
        return append(a,mid,start,end,error,depth+1) && append(mid,b,start,end,error,depth+1);
    }

    // Adjacent spans have the same arc-length tangent at the shared
    // endpoint. Retain C1 knots, including across a curvature jump.
    TopoDS_Edge finish() const {
        const int n=spans.size();
        TColStd_Array1OfReal knots(1,n+1);
        TColStd_Array1OfInteger mult(1,n+1);
        knots(1)=0.; mult(1)=6;
        for (int j=0;j<n;++j) {
            knots(j+2)=knots(j+1)+spans[j].dt;
            mult(j+2)=j==n-1?6:4;
        }
        const auto fill=[&](auto& poles,const auto& pts) {
            poles(1)=pts(spans.first())[0];
            poles(4*n+2)=pts(spans.last())[5];
            for (int j=0;j<n;++j)
                for (int k=1;k<=4;++k) poles(4*j+k+1)=pts(spans[j])[k];
        };
        TColgp_Array1OfPnt p(1,4*n+2);
        fill(p,[](const Span& span)->const auto& {return span.space;});
        Handle(Geom_BSplineCurve) curve=new Geom_BSplineCurve(p,knots,mult,5);
        auto edge=BRepBuilderAPI_MakeEdge(curve).Edge();
        double total=0.;
        for (int i:{0,1}) {
            TColgp_Array1OfPnt2d q(1,4*n+2);
            fill(q,[i](const Span& span)->const auto& {return span.uv[i];});
            Handle(Geom2d_BSplineCurve) uv=new Geom2d_BSplineCurve(q,knots,mult,5);
            const auto& support=sides[i].surface;
            // Check both original carriers over the entire common interval.
            // Reduce the budget at shallow intersections as the inverse normal
            // system amplifies a residual by 1/sin(angle).
            total+=trimDeviation(curve,uv,support,knots(1),knots(n+1));
            if (!(total<Precision::Confusion()*.5*minSine)) return {};
            BRep_Builder().UpdateEdge(edge,uv,support,TopLoc_Location(),Precision::Confusion());
        }
        return edge;
    }

public:
    TopoDS_Edge build(const Handle(Geom_Surface)& first,const Handle(Geom_Surface)& second,
                      const QVector<gp_Pnt>& guide,bool ring,double error,double tolerance) {
        if (guide.size()<2 || guide.size()>256 || !sides[0].init(first) || !sides[1].init(second) ||
            (ring && guide.first().Distance(guide.last())>tolerance)) return {};
        QVector<Station> path;
        int seeds=0;
        for (int j=0;j<guide.size();++j) {
            const auto& target=guide[j];
            Station s;
            if (j) s=path.last();
            if (!j || !solve(target,s,tolerance)) {
                if (++seeds>8) return {};
                for (int i:{0,1}) if (!sides[i].seed(target,s.uv[i].point,tolerance)) return {};
                if (!solve(target,s,tolerance)) return {};
            }
            if (j) for (int i:{0,1}) {
                auto& uv=s.uv[i].point;
                const auto& prev=path.last().uv[i].point;
                for (int c:{1,2}) {
                    const double period=c==1?sides[i].pu:sides[i].pv;
                    if (!period) continue;
                    const double d=std::remainder(uv.Coord(c)-prev.Coord(c),period);
                    if (!(std::abs(d)<period*.5-Precision::PConfusion())) return {};
                    uv.SetCoord(c,prev.Coord(c)+d);
                }
            }
            for (int k=0;k<j;++k)
                if ((k || j+1<guide.size()) &&
                    path[k].space.point.Distance(s.space.point)<=Precision::Confusion()) return {};
            path.append(s);
        }
        if (ring) {
            if (path.first().space.point.Distance(path.last().space.point)>Precision::Confusion() ||
                path.first().space.tangent.Dot(path.last().space.tangent)<1.-1.e-8) return {};
            for (int i:{0,1}) for (int c:{1,2}) {
                const double period=c==1?sides[i].pu:sides[i].pv;
                const double d=path.first().uv[i].point.Coord(c)-path.last().uv[i].point.Coord(c);
                if (!(std::abs(period?std::remainder(d,period):d)<=Precision::PConfusion())) return {};
            }
        }
        const bool reverse=path[0].space.tangent.Dot(gp_Vec(guide[0],guide[1]))<0.;
        for (int i=1;i<path.size();++i) {
            const int j=reverse?path.size()-i:i-1;
            const int k=reverse?j-1:j+1;
            if (guide[j].Distance(guide[k])<=Precision::Confusion() ||
                !append(path[j],path[k],guide[j],guide[k],error+tolerance)) return {};
        }
        auto edge=finish();
        if (reverse && !edge.IsNull()) edge.Reverse();
        return edge;
    }
};
}
