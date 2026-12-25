#pragma once
#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepLib.hxx>
#include <GCE2d_MakeSegment.hxx>
#include <Extrema_GenLocateExtPS.hxx>
#include <GeomAdaptor_Surface.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_Surface.hxx>
#include <Precision.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Circ.hxx>
#include <QVector>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <utility>

// Reconstruction of a rolling-ball envelope for display. The source
// intersection charts identify branches; they do not define spline poles.
namespace rcv::xt::rolling {
struct Rejected {};
inline void require(bool ok) { if (!ok) throw Rejected{}; }

struct Section {
    gp_Pnt center;
    std::array<gp_Pnt,2> contact;
    gp_Vec tangent;
    double weight;
    gp_Pnt pole() const {
        const gp_Vec sum = gp_Vec(center,contact[0])+gp_Vec(center,contact[1]);
        return center.Translated(sum/(2.*weight*weight));
    }

    gp_Pnt value(double v) const {
        const double a=(1.-v)*(1.-v), b=2.*v*(1.-v)*weight, d=v*v;
        return gp_Pnt((contact[0].XYZ()*a + pole().XYZ()*b + contact[1].XYZ()*d)/(a+b+d));
    }

    double parameter(const gp_Pnt& p) const {
        const double a = contact[0].Distance(p), b = contact[1].Distance(p);
        // Use the same UV endpoint as the adjoining rail, even when
        // solving from the opposite direction leaves a small residual.
        if (a<1.e-5 && a<b) return 0.;
        if (b<1.e-5 && b<a) return 1.;
        const double v = a/(a+b);
        require(value(v).Distance(p)<1.e-5);
        return v;
    }
};

class Envelope {
public:
    using Projection = std::function<std::pair<gp_Pnt,gp_Vec>(const gp_Pnt&)>;

private:
    // A transverse cut can end one rail before the other. Only the
    // *auxiliary* projection of a ball centre may then need the continuation
    // of a ruling. Prove affine variation along every row of a single
    // Bezier span, including weights, before extending those lines locally.
    static Handle(Geom_BSplineSurface) extendedRulings(const GeomAdaptor_Surface& source,
                                                       bool alongU) {
        const auto s=source.BSpline();
        const int n=alongU ? s->NbUPoles() : s->NbVPoles();
        const int m=alongU ? s->NbVPoles() : s->NbUPoles();
        require(n==(alongU ? s->UDegree() : s->VDegree())+1 && m<=4096);
        require((alongU ? s->NbUKnots() : s->NbVKnots())==2 &&
                !(alongU ? s->IsUPeriodic() : s->IsVPeriodic()));
        const auto pole=[&](int i,int j) { return alongU ? s->Pole(i,j) : s->Pole(j,i); };
        const auto weight=[&](int i,int j) { return alongU ? s->Weight(i,j) : s->Weight(j,i); };
        auto result=Handle(Geom_BSplineSurface)::DownCast(s->Copy());
        for (int j=1;j<=m;++j) {
            const gp_Vec ruling(pole(1,j),pole(n,j));
            for (int i=1;i<=n;++i) {
                const double t=(i-1.)/(n-1.);
                require(weight(i,j)==weight(1,j) &&
                        pole(1,j).Translated(ruling*t).Distance(pole(i,j))<1.e-8);
                const auto p=pole(1,j).Translated(ruling*(1.1*t-.05));
                if (alongU) result->SetPole(i,j,p);
                else result->SetPole(j,i,p);
            }
        }
        return result;
    }

    struct Side {
        Handle(Geom_Surface) surface;
        GeomAPI_ProjectPointOnSurf projection;
        GeomAdaptor_Surface adaptor;
        double u=0., v=0.;
        bool seeded=false;
        Projection nested;
        std::array<std::unique_ptr<Side>,2> continued;
        bool positive;

        void init(const Handle(Geom_Surface)& s, bool sign, const Projection& parent) {
            positive = sign;
            nested = parent;
            if (nested) return;
            require(!s.IsNull());
            surface = s;
            adaptor.Load(s);
            double a,b,c,d;
            s->Bounds(a,b,c,d);
            projection.Init(s,a,b,c,d,Precision::Confusion());
        }

        std::pair<gp_Pnt,gp_Vec> project(const gp_Pnt& p, double radius=0.) {
            if (nested) {
                auto [q,n]=nested(p);
                return {q,positive ? n : -n};
            }
            // Consecutive corrector steps track one local branch. A global
            // search per sample is particularly costly on spline supports.
            bool located=false;
            if (seeded && adaptor.GetType()>=GeomAbs_BezierSurface) {
                Extrema_GenLocateExtPS local(adaptor);
                local.Perform(p,u,v);
                if (local.IsDone()) {
                    double x,y;
                    local.Point().Parameter(x,y);
                    if (x>=adaptor.FirstUParameter() && x<=adaptor.LastUParameter() &&
                        y>=adaptor.FirstVParameter() && y<=adaptor.LastVParameter() &&
                        local.SquareDistance()<=p.SquareDistance(surface->Value(u,v))+1.e-10 &&
                        Extrema_GenLocateExtPS::IsMinDist(p,adaptor,x,y)) {
                        u=x;
                        v=y;
                        located=true;
                    }
                }
            }
            if (!located) {
                projection.Perform(p);
                require(projection.NbPoints());
                projection.LowerDistanceParameters(u,v);
                seeded=true;
            }
            gp_Pnt q;
            gp_Vec du,dv;
            surface->D1(u,v,q,du,dv);
            auto normal = du.Normalized().Crossed(dv.Normalized());
            require(normal.Magnitude() > 1.e-8);
            normal=positive ? normal.Normalized() : -normal.Normalized();
            if (radius>0. && adaptor.GetType()==GeomAbs_BSplineSurface &&
                gp_Vec(q,p).Crossed(normal).Magnitude()>1.e-6) {
                const bool uEnd=std::min(u-adaptor.FirstUParameter(),adaptor.LastUParameter()-u)<Precision::PConfusion();
                const bool vEnd=std::min(v-adaptor.FirstVParameter(),adaptor.LastVParameter()-v)<Precision::PConfusion();
                if (uEnd!=vEnd) {
                    auto& next=continued[uEnd ? 0 : 1];
                    if (!next) {
                        auto extension=std::make_unique<Side>();
                        extension->init(extendedRulings(adaptor,uEnd),positive,{});
                        next=std::move(extension);
                    }
                    const auto result=next->project(p);
                    require(result.first.Distance(q)<.1*radius && result.second.Dot(normal)>.99);
                    return result;
                }
            }
            return {q,normal};
        }
    };
    Side sides_[2];
    double r_;
    const std::function<bool()> cancel_;
    int budget_ = 2048;

    // Intersect the two signed offsets with a transverse plane. Its
    // normal follows the local chord, removing the free spine parameter.
    Section solve(gp_Pnt c, const gp_Vec& travel) {
        require(--budget_ >= 0);
        if (budget_%16==0) checkpoint();
        for (int i=0; i<10; ++i) {
            const auto [p,a] = sides_[0].project(c,r_);
            const auto [q,b] = sides_[1].project(c,r_);
            const auto t = a.Crossed(b);
            const double det = t.Dot(travel);
            require(std::abs(det) > 1.e-6);
            const double d = a.Dot(gp_Vec(c,p))+r_, e = b.Dot(gp_Vec(c,q))+r_;
            if (std::max(std::abs(d),std::abs(e)) < Precision::Confusion()) {
                require(p.Translated(a*r_).Distance(c)<1.e-5 && q.Translated(b*r_).Distance(c)<1.e-5);
                const double w = std::sqrt((1.+a.Dot(b))*.5);
                require(w > 1.e-3);
                return {c,{p,q},t.Normalized(),w};
            }
            c.Translate((b.Crossed(travel)*d+travel.Crossed(a)*e)/det);
        }
        throw Rejected{};
    }

    Section contact(const gp_Pnt& p, int side) {
        const auto [point,n] = sides_[side].project(p);
        const auto center = point.Translated(n*r_);
        const auto m = sides_[1-side].project(center).second;
        const auto result = solve(center,n.Crossed(m).Normalized());
        require(result.contact[side].Distance(p) <= 1.e-5);
        return result;
    }

    void refine(const Section& a, const Section& b, QVector<Section>& path,
                QVector<Section>* midpoints, int depth) {
        const gp_Vec chord(a.center,b.center);
        require(chord.Magnitude() > Precision::Confusion() && depth < 12);
        const auto t = chord.Normalized();
        require(t.Dot(a.tangent)*t.Dot(b.tangent)>0.);
        const auto mid = solve(a.center.Translated(chord*.5),t);
        require(t.Dot(a.tangent)*t.Dot(mid.tangent)>0.);
        const auto error = [](const gp_Pnt& a, const gp_Pnt& b, const gp_Pnt& m) {
            return m.Distance(gp_Pnt((a.XYZ()+b.XYZ())*.5));
        };
        // Bound chordal deviation on both contacts, the spine and the
        // control polygon of the circular section. Avoid under-sampling
        // an S-shaped interval with an inflection at its midpoint.
        const double deviation = std::max({
            error(a.center,b.center,mid.center),error(a.pole(),b.pole(),mid.pole()),
            error(a.contact[0],b.contact[0],mid.contact[0]),
            error(a.contact[1],b.contact[1],mid.contact[1]),
            chord.Magnitude()*std::max(a.tangent.Crossed(t).Magnitude(),
                                       b.tangent.Crossed(t).Magnitude())*.25});
        if (deviation > .015 || a.tangent.Dot(b.tangent)<.9 ||
            mid.weight<std::max(a.weight,b.weight)*.75) {
            refine(a,mid,path,midpoints,depth+1);
            refine(mid,b,path,midpoints,depth+1);
        } else {
            path.append(b);
            if (midpoints) midpoints->append(mid);
        }
    }

public:
    Envelope(const Handle(Geom_Surface)& a, const Handle(Geom_Surface)& b,
             bool positiveA, bool positiveB, double radius, const std::function<bool()>& cancel = {},
             const std::array<Projection,2>& parents = {})
        : r_(radius), cancel_(cancel) {
        require(radius > 1.e-5 && radius < 1.e10);
        sides_[0].init(a,positiveA,parents[0]);
        sides_[1].init(b,positiveB,parents[1]);
    }

    void checkpoint() const {
        if (cancel_ && cancel_()) throw std::runtime_error("已取消读取。");
    }

    // A full cross-section on a rolling ball is a circular arc. The
    // transverse direction depends on the ordering of the source surfaces.
    TopoDS_Edge endArc(const gp_Pnt& a, const gp_Pnt& b) {
        for (int side : {0,1}) {
            if (sides_[side].project(a).first.Distance(a)>1.e-5) continue;
            const auto s = contact(a,side);
            require(s.contact[1-side].Distance(b)<1.e-5);
            const gp_Vec x(s.center,a), y(s.center,b);
            gp_Circ arc(gp_Ax2(s.center,x.Crossed(y),x),r_);
            return BRepBuilderAPI_MakeEdge(arc,0.,x.Angle(y)).Edge();
        }
        throw Rejected{};
    }

    // A plane cutting a cylinder obliquely gives an elliptic spine.
    // These trims may be explicit ellipses instead of CHART references.
    // Identify the unique carrier; trace() will check both signed offsets.
    std::pair<int,QVector<gp_Pnt>> ellipticContact(const TopoDS_Edge& edge) {
        BRepAdaptor_Curve c(edge);
        require(c.GetType()==GeomAbs_Ellipse && !sides_[0].nested && !sides_[1].nested);
        const auto left=sides_[0].adaptor.GetType(), right=sides_[1].adaptor.GetType();
        require((left==GeomAbs_Plane && right==GeomAbs_Cylinder) ||
                (left==GeomAbs_Cylinder && right==GeomAbs_Plane));
        const double a=c.FirstParameter(), b=c.LastParameter();
        require(b>a && b-a<=2.*std::numbers::pi+Precision::PConfusion());
        const int steps=std::max(3,int(std::ceil((b-a)*8./std::numbers::pi)));
        QVector<gp_Pnt> span;
        for (int i=0;i<=steps;++i) span.append(c.Value(std::lerp(a,b,double(i)/steps)));
        if (edge.Orientation()==TopAbs_REVERSED) std::reverse(span.begin(),span.end());
        const auto on=[&](int side) {
            return std::all_of(span.cbegin(),span.cend(),[&](const gp_Pnt& p) {
                return sides_[side].project(p).first.Distance(p)<1.e-5;
            });
        };
        const bool first=on(0);
        require(first!=on(1));
        return {first ? 0 : 1,std::move(span)};
    }

    // At the closest spine station the ball radius is perpendicular
    // to the tangent. Solve this scalar constraint along the two offsets.
    Section station(const gp_Pnt& p, Section s) {
        double slope=1.;
        for (int i=0; i<12; ++i) {
            const double distance=gp_Vec(s.center,p).Dot(s.tangent);
            if (std::abs(distance)<1.e-7) return s;
            const auto step=distance/slope;
            const auto next=solve(s.center.Translated(s.tangent*step),s.tangent);
            require(s.tangent.Dot(next.tangent)>.1);
            slope=(distance-gp_Vec(next.center,p).Dot(next.tangent))/step;
            require(slope>1.e-5 && slope<1.e5);
            s=next;
        }
        throw Rejected{};
    }

    // A blend may itself carry a second fillet. Use its chart only to
    // initialize the nearest spine station, then use the original offsets.
    std::pair<gp_Pnt,gp_Vec> project(const gp_Pnt& p, const QVector<gp_Pnt>& guide, bool inward) {
        double best=Precision::Infinite();
        gp_Pnt seed;
        gp_Vec tangent;
        for (int i=1;i<guide.size();++i) {
            const gp_Vec d(guide[i-1],guide[i]);
            if (d.SquareMagnitude()<=Precision::SquareConfusion()) continue;
            const double t=std::clamp(gp_Vec(guide[i-1],p).Dot(d)/d.SquareMagnitude(),0.,1.);
            const auto q=guide[i-1].Translated(d*t);
            if (q.Distance(p)<best) {
                best=q.Distance(p);
                seed=q;
                tangent=d.Normalized();
            }
        }
        require(!Precision::IsInfinite(best));
        const auto s=station(p,solve(seed,tangent));
        const auto n=gp_Vec(s.center,p).Normalized();
        return {s.center.Translated(n*r_),inward ? -n : n};
    }

    QVector<Section> join(const QVector<Section>& stations, QVector<Section>& midpoints) {
        require(stations.size()>=2);
        QVector<Section> path{stations.first()};
        for (int i=1;i<stations.size();++i) refine(stations[i-1],stations[i],path,&midpoints,0);
        return path;
    }

    QVector<Section> trace(const QVector<gp_Pnt>& samples, int side,
                           QVector<Section>* midpoints=nullptr) {
        require((side==0 || side==1) && samples.size()>=2 && samples.size()<=256);
        QVector<Section> path;
        path.append(contact(samples.front(),side));
        for (int i=1;i<samples.size();++i) {
            // Copy the section before growing the vector.
            const auto previous = path.back();
            refine(previous,contact(samples[i],side),path,midpoints,0);
        }
        return path;
    }
};

// Compare the individually traced sides in both directions. Even when
// the two closed rails have different seams they must cover one strip.
inline bool matches(const QVector<Section>& a, const QVector<Section>& b,
                    QVector<double>* positions=nullptr) {
    if (a.size()<2 || b.size()<2) return false;
    for (const auto& s : a) {
        double best=Precision::Infinite(), position=-1.;
        for (int i=1; i<b.size(); ++i) {
            const gp_Vec d(b[i-1].center,b[i].center);
            if (d.SquareMagnitude()<=Precision::SquareConfusion()) return false;
            const double t = std::clamp(gp_Vec(b[i-1].center,s.center).Dot(d)/d.SquareMagnitude(),0.,1.);
            const double distance=b[i-1].center.Translated(d*t).Distance(s.center);
            if (distance>.04 || distance>=best) continue;
            if (s.tangent.Dot(b[i-1].tangent)<.8) continue;
            bool found = true;
            for (int side : {0,1}) {
                const auto& p = b[i-1].contact[side];
                const auto& q = b[i].contact[side];
                if (p.Translated(gp_Vec(p,q)*t).Distance(s.contact[side])>.04) found = false;
            }
            if (found) {
                best=distance;
                position=i-1+t;
                if (!positions) break;
            }
        }
        if (position<0.) return false;
        if (positions) positions->append(position);
    }
    return true;
}

// Interpolate the solved midpoint of each span in homogeneous coordinates.
// The half-turn cosine is the conic weight for a circular spine. This
// reproduces cylinders and tori between stations; on a general spine
// longitudinal interpolation still makes the whole face preview only.
inline Handle(Geom_BSplineSurface) strip(const QVector<Section>& path, const QVector<Section>& midpoints) {
    const int n = int(path.size());
    require(n>=2 && midpoints.size()==n-1);
    TColgp_Array2OfPnt poles(1,2*n-1,1,3);
    TColStd_Array2OfReal weights(1,2*n-1,1,3);
    TColStd_Array1OfReal u(1,n), v(1,2);
    TColStd_Array1OfInteger um(1,n), vm(1,2);
    v(1)=0.; v(2)=1.;
    vm(1)=vm(2)=3;
    for (int i=1;i<=n;++i) {
        const auto& s = path[i-1];
        const int row=2*i-1;
        poles(row,1)=s.contact[0];
        poles(row,2)=s.pole();
        poles(row,3)=s.contact[1];
        weights(row,1)=weights(row,3)=1.;
        weights(row,2)=s.weight;
        u(i)=i==1 ? 0. : u(i-1)+s.center.Distance(path[i-2].center);
        um(i)=i==1 || i==n ? 3 : 2;
        if (i==1) continue;
        const auto& m=midpoints[i-2];
        const auto w=std::sqrt((1.+s.tangent.Dot(path[i-2].tangent))*.5);
        const std::array<gp_Pnt,3> control{m.contact[0],m.pole(),m.contact[1]};
        for (int j=1;j<=3;++j) {
            const double a=weights(row-2,j)*.5, b=weights(row,j)*.5;
            const double c=(1.+w)*(j==2 ? m.weight : 1.);
            const double weight=c-a-b;
            require(weight>1.e-6);
            const auto& p=control[j-1];
            // Relative differences keep local accuracy for distant parts.
            poles(row-1,j)=p.Translated((gp_Vec(poles(row-2,j),p)*a+gp_Vec(poles(row,j),p)*b)/weight);
            weights(row-1,j)=weight;
        }
    }
    return new Geom_BSplineSurface(poles,weights,u,v,um,vm,2,2);
}

inline bool cap(const TopoDS_Edge& edge, const Section& end) {
    BRepAdaptor_Curve c(edge);
    if (c.GetType()!=GeomAbs_Circle) return false;
    const auto circle = c.Circle();
    if (std::abs(circle.Radius()-end.center.Distance(end.contact[0]))>1.e-5 ||
        end.center.Distance(circle.Location())>1.e-5 ||
        std::abs(circle.Axis().Direction().Dot(gp_Dir(end.tangent))) < 1.-1.e-8 ||
        c.LastParameter()-c.FirstParameter()>=std::numbers::pi) return false;
    for (const auto& p : end.contact)
        if (std::min(p.Distance(c.Value(c.FirstParameter())),p.Distance(c.Value(c.LastParameter())))>1.e-5)
            return false;
    return true;
}

inline TopoDS_Face patch(Envelope& envelope, const std::array<QVector<gp_Pnt>,2>& contacts,
                         const QVector<TopoDS_Edge>& sections) {
    QVector<Section> midpoints;
    auto first = envelope.trace(contacts[0],0,&midpoints);
    auto other = envelope.trace(contacts[1],1);
    const bool closed = sections.isEmpty();
    if (closed) {
        for (auto& path : {&first,&other}) {
            require(path->size()>3 && path->first().center.Distance(path->last().center)<1.e-5);
            path->last()=path->first();
        }
    } else {
        require(sections.size()==2);
        require((cap(sections[0],first.first()) && cap(sections[1],first.last())) ||
                (cap(sections[1],first.first()) && cap(sections[0],first.last())));
        require(first.first().center.Distance(other.last().center)<1.e-5 &&
                first.last().center.Distance(other.first().center)<1.e-5);
    }
    const auto sign = [](const QVector<Section>& path) {
        return gp_Vec(path[0].center,path[1].center).Dot(path[0].tangent)>0.;
    };
    QVector<double> positions;
    require(sign(first)!=sign(other) && matches(first,other) && matches(other,first,&positions));
    // The two contacts can have independent seams and irregularly spaced
    // samples. Carry stations from the second chart into the first path
    // instead of reconstructing that boundary only by interpolation.
    QVector<std::pair<double,Section>> knots;
    for (int i=0;i<first.size();++i) knots.append({double(i),first[i]});
    int sample=0;
    for (int i=0;i<other.size() && sample<contacts[1].size();++i) {
        const auto& s=other[i];
        if (s.contact[1].Distance(contacts[1][sample])>1.e-5) continue;
        ++sample;
        const double key=positions[i];
        if (first[int(std::round(key))].center.Distance(s.center)>1.e-5) {
            require(key>0. && key<first.size()-1);
            knots.append({key,s});
        }
    }
    require(sample==contacts[1].size());
    if (knots.size()!=first.size()) {
        std::sort(knots.begin(),knots.end(),[](const auto& a,const auto& b){return a.first<b.first;});
        QVector<Section> merged;
        for (const auto& entry:std::as_const(knots)) {
            if (merged.isEmpty() || entry.second.center.Distance(merged.last().center)>1.e-5)
                merged.append(entry.second);
        }
        midpoints.clear();
        first=envelope.join(merged,midpoints);
    }
    auto surface=strip(first,midpoints);
    require(surface->IsUClosed()==closed);
    return BRepBuilderAPI_MakeFace(surface,1.e-5).Face();
}

// A side can end early where another surface clips the fillet. Preserve
// each trim independently in the arc coordinates of the rolling strip.
struct Trim {
    QVector<gp_Pnt> points;
    int side = -1;
    double error = 0.;
    TopoDS_Edge arc;
    // Signed distance and outward normal of an analytic cutting surface.
    std::function<std::pair<double,gp_Vec>(const gp_Pnt&)> cut={};
};

// A tolerant junction can join a contact rail to a cut whose separate
// trim stops just short. Retain the rail, and only within the declared
// vertex tolerance. Never move a cap or connect two unrelated cuts.
inline void meetRail(Trim& end,Trim& next,const gp_Pnt& vertex,double tolerance) {
    require(!end.points.isEmpty() && !next.points.isEmpty() && std::isfinite(tolerance) &&
            (end.side>=0)!=(next.side>=0) && end.arc.IsNull() && next.arc.IsNull());
    auto& a=end.points.last();
    auto& b=next.points.first();
    require(a.Distance(b)<=std::min(tolerance,.01) &&
            vertex.Distance(a)<=tolerance && vertex.Distance(b)<=tolerance);
    if (end.side>=0) b=a;
    else a=b;
}

// A sparse chart identifies a branch, but its chord error can exceed the
// display deflection. Correct intermediate stations on the reconstructed
// strip towards the analytic cut. Keep both original endpoints, stay in
// the chart corridor, and retain the preview if a root is ambiguous.
inline QVector<gp_Pnt2d> cutPath(const Handle(Geom_BSplineSurface)& surface,const Trim& trim,
                                const gp_Pnt2d& a,const gp_Pnt2d& b,int& budget) {
    if (!trim.cut) return {b};
    const auto at=[&](gp_Pnt2d p){return surface->Value(p.X(),p.Y());};
    const auto start=at(a), finish=at(b);
    const gp_Vec chord(start,finish);
    if (std::abs(trim.cut(start).first)>1.e-5 || std::abs(trim.cut(finish).first)>1.e-5) return {b};
    QVector<gp_Pnt2d> path;
    const auto divide=[&](auto&& self,gp_Pnt2d left,gp_Pnt2d right,int depth)->bool {
        if (budget<=0) return false;
        --budget;
        gp_Pnt2d uv;
        double largest=0.;
        for (double t:{.5,.25,.75}) {
            const gp_Pnt2d sample(left.XY()*(1.-t)+right.XY()*t);
            const double error=std::abs(trim.cut(at(sample)).first);
            if (error>largest) {
                uv=sample;
                largest=error;
            }
        }
        if (largest<.00025) {
            path.append(right);
            return true;
        }
        if (depth>=7) return false;
        const auto from=at(left),to=at(right);
        const gp_Vec local(from,to);
        for (int it=0;it<8;++it) {
            gp_Pnt p;
            gp_Vec du,dv;
            surface->D1(uv.X(),uv.Y(),p,du,dv);
            const auto [d,n]=trim.cut(p);
            if (std::abs(d)<1.e-7) {
                const double t=std::clamp(gp_Vec(start,p).Dot(chord)/chord.SquareMagnitude(),0.,1.);
                if (p.Distance(start.Translated(chord*t))>trim.error+.025) return false;
                const double progress=gp_Vec(from,p).Dot(local);
                if (!(progress>0. && progress<local.SquareMagnitude())) return false;
                return self(self,left,uv,depth+1) && self(self,uv,right,depth+1);
            }
            // The angular and longitudinal parameters have different scales.
            // Hold one fixed to preserve progress along the source interval.
            const double u=n.Dot(du),v=n.Dot(dv);
            const auto step=[&](bool alongU) {
                const double slope=alongU ? u : v;
                if (std::abs(slope)<1.e-6*std::max(1.,(alongU ? du : dv).Magnitude())) return false;
                const double x=(alongU ? uv.X() : uv.Y())-d/slope;
                if (alongU) {
                    if (!(x>=surface->UKnot(1) && x<=surface->UKnot(surface->NbUKnots()))) return false;
                    uv.SetX(x);
                } else {
                    if (!(x>=0. && x<=1.)) return false;
                    uv.SetY(x);
                }
                return true;
            };
            const bool alongU=std::abs(u*(right.Y()-left.Y()))*dv.SquareMagnitude()>=
                              std::abs(v*(right.X()-left.X()))*du.SquareMagnitude();
            if (!step(alongU) && !step(!alongU)) return false;
        }
        return false;
    };
    if (!divide(divide,a,b,0)) return {b};
    return path;
}

inline TopoDS_Face trimmed(Envelope& ball, const QVector<Trim>& trims) {
    require(trims.size()>=3 && trims.size()<=16);
    QVector<Section> columns;
    QVector<QVector<Section>> stations(trims.size());
    gp_Vec direction;
    int coverage=0;
    for (int i=0;i<trims.size();++i) {
        const auto& trim=trims[i];
        require(trim.points.size()>=2 && trim.points.size()<=256);
        require(trim.side>=-1 && trim.side<=1 && !trims[(i+1)%trims.size()].points.isEmpty());
        require(trim.points.last().Distance(trims[(i+1)%trims.size()].points.first())<1.e-5);
        if (trim.side<0) continue;
        coverage|=1<<trim.side;
        auto path=ball.trace(trim.points,trim.side);
        const gp_Vec d(path.first().center,path.last().center);
        if (d.Magnitude()>direction.Magnitude()) direction=trim.side==0 ? d : -d;
        columns.append(path);
        stations[i]=std::move(path);
    }
    require(coverage==3 && direction.Magnitude()>1.e-5);
    direction.Normalize();
    for (int i=0;i<trims.size();++i) {
        const auto& trim=trims[i];
        if (trim.side>=0) continue;
        for (const auto& p:trim.points) {
            const auto closest=std::min_element(columns.cbegin(),columns.cend(),
                [&](const Section& a, const Section& b) { return a.center.SquareDistance(p)<b.center.SquareDistance(p); });
            const auto s=ball.station(p,*closest);
            s.parameter(p);
            if (!trim.arc.IsNull()) require(cap(trim.arc,s));
            stations[i].append(s);
            columns.append(s);
        }
    }
    // Restrict this path to branches monotone along their dominant chord.
    const auto key=[&](const Section& s) { return s.center.XYZ().Dot(direction.XYZ()); };
    std::sort(columns.begin(),columns.end(),[&](const Section& a,const Section& b){return key(a)<key(b);});
    QVector<Section> distinct;
    for (const auto& c : columns) {
        if (!distinct.isEmpty() && c.center.Distance(distinct.last().center)<1.e-5) continue;
        if (!distinct.isEmpty()) require(key(c)-key(distinct.last())>1.e-8);
        require(direction.Dot(c.tangent)*direction.Dot(columns.first().tangent)>1.e-6);
        distinct.append(c);
    }
    QVector<Section> midpoints;
    const auto path=ball.join(distinct,midpoints);
    auto surface=strip(path,midpoints);
    const auto coord=[&](const Section& s,double v) {
        auto it=std::min_element(path.cbegin(),path.cend(),[&](const Section& a,const Section& b) {
            return a.center.SquareDistance(s.center)<b.center.SquareDistance(s.center);
        });
        require(it->center.Distance(s.center)<1.e-5);
        return gp_Pnt2d(surface->UKnot(int(it-path.cbegin())+1),v);
    };
    BRepBuilderAPI_MakeWire wire;
    int budget=2048,cutBudget=8192;
    for (int i=0;i<trims.size();++i) {
        const auto& trim=trims[i];
        const auto& trimPath=stations[i];
        auto uv=[&](int j) {
            const auto& s=trimPath[j];
            return coord(s,trim.side>=0 ? double(trim.side) : s.parameter(trim.points[j]));
        };
        for (int j=1;j<trimPath.size();++j) {
            const auto a=uv(j-1), b=uv(j);
            if (trim.side>=0) require((a.X()<b.X())==(trim.side==0));
            const auto p=surface->Value(a.X(),a.Y()), q=surface->Value(b.X(),b.Y());
            const gp_Vec chord(p,q);
            require(chord.Magnitude()>1.e-6);
            auto previous=a;
            auto add=[&](gp_Pnt2d next) {
                require(--budget>=0);
                if (budget%16==0) ball.checkpoint();
                if (trim.side<0 && trim.arc.IsNull()) {
                    for (double t : {.25,.5,.75,1.}) {
                        const gp_Pnt2d uv(previous.XY()*(1.-t)+next.XY()*t);
                        const auto sample=surface->Value(uv.X(),uv.Y());
                        const double u=std::clamp(gp_Vec(p,sample).Dot(chord)/chord.SquareMagnitude(),0.,1.);
                        require(sample.Distance(p.Translated(chord*u))<=trim.error+.025);
                    }
                }
                const auto segment=GCE2d_MakeSegment(previous,next).Value();
                const auto edge=BRepBuilderAPI_MakeEdge(segment,surface).Edge();
                require(BRepLib::BuildCurve3d(edge,1.e-6));
                wire.Add(edge);
                require(wire.IsDone());
                previous=next;
            };
            // Split at C0 longitudinal knots before lifting the UV trim.
            for (const auto& end:cutPath(surface,trim,a,b,cutBudget)) {
                const auto start=previous;
                const bool forward=start.X()<end.X();
                for (int k=1;k<=surface->NbUKnots();++k) {
                    const double u=surface->UKnot(forward?k:surface->NbUKnots()+1-k);
                    if (u>std::min(start.X(),end.X()) && u<std::max(start.X(),end.X()))
                        add({u,start.Y()+(end.Y()-start.Y())*(u-start.X())/(end.X()-start.X())});
                }
                add(end);
            }
        }
    }
    require(wire.Wire().Closed());
    return BRepBuilderAPI_MakeFace(surface,wire.Wire(),true).Face();
}
}
