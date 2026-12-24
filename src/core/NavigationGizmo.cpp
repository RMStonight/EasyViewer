#include "core/NavigationGizmo.h"

namespace rcv {
namespace {
using Vector = std::array<double,3>;
double dot(Vector a, Vector b) { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; }
Vector cross(Vector a, Vector b) {
    return {a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]};
}
bool normalize(Vector& v) {
    double n = std::sqrt(dot(v,v));
    if (!std::isfinite(n) || n < 1.e-12) return false;
    for (double& x : v) x /= n;
    return true;
}
bool basis(CameraFrame& f, Vector& right) {
    right = cross(f.up, f.eye);
    if (!normalize(f.eye) || !normalize(right)) return false;
    f.up = cross(f.eye, right);
    return normalize(f.up);
}
double norm2(QPointF p) { return QPointF::dotProduct(p,p); }
constexpr double pi = std::numbers::pi;
}

CameraFrame orbitCamera(const CameraFrame& initial, QPointF d) {
    auto f = initial;
    Vector right, axis;
    if (!basis(f, right)) return initial;
    for (int j=0;j<3;++j) axis[j] = -d.y()*right[j] - d.x()*f.up[j];
    const auto a = std::sqrt(dot(axis,axis)) * pi / 300.;
    if (!normalize(axis)) return initial;
    const auto c = std::cos(a), s = std::sin(a);
    auto rotate = [&](Vector v) {
        const auto side = cross(axis,v);
        const auto along = dot(axis,v)*(1.-c);
        for (int j=0;j<3;++j) v[j] = c*v[j]+s*side[j]+along*axis[j];
        return v;
    };
    f = {rotate(f.eye),rotate(f.up)};
    return basis(f,right) ? f : initial;
}

bool GizmoLayout::contains(QPointF p) const {
    return valid && norm2(p-center) <= radius*radius;
}
int GizmoLayout::hit(QPointF p) const {
    if (!contains(p)) return -1;
    double best=hitRadius*hitRadius;
    int nearest=-1;
    for (int i:nearFirst) {
        double d=norm2(p-node[i]);
        if (d<=nodeRadius*nodeRadius) return i;
        if (d<best || (nearest<0 && d==best)) {
            best=d;
            nearest=i;
        }
    }
    return nearest;
}

int GizmoLayout::clickTarget(int visible) const {
    if (!valid || visible<0 || visible>=6) return -1;
    constexpr std::array opposite{1,0,3,2,5,4};
    return visible==axialFront ? opposite[visible] : visible;
}

GizmoLayout gizmoLayout(const CameraFrame& camera, QSize size) {
    GizmoLayout l;
    Vector right;
    auto f=camera;
    if (std::min(size.width(),size.height())<260 || !basis(f,right)) return l;
    l.valid=true;
    l.center={size.width()-50.,50.};
    for (int i:l.nearFirst) {
        const auto target=frame(axes[i]);
        auto delta=l.arm*QPointF(dot(target.eye,right),-dot(target.eye,f.up));
        l.node[i]=l.center+delta;
        l.depth[i]=dot(target.eye,f.eye);
        if (l.depth[i]>1.-5.e-13) {
            if (norm2(delta)<1.e-18) l.axialFront=i;
            if (dot(target.up,f.up)>1.-5.e-13) l.aligned=i;
        }
    }
    std::stable_sort(l.nearFirst.begin(),l.nearFirst.end(),[&](int a,int b){return l.depth[a]>l.depth[b];});
    return l;
}
}
