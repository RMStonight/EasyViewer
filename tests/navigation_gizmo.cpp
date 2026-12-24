#include "core/NavigationGizmo.h"
#include <random>
#include <stdexcept>
using namespace rcv;
void require(bool ok) { if (!ok) throw std::runtime_error("navigation invariant"); }
int main() {
    const auto front = frame(Orientation::Front);
    const auto l = gizmoLayout(front,{1000,700});
    require(l.center==QPointF(950,50) && l.node[0]==QPointF(981,50) && l.node[2]==QPointF(950,19));
    require(l.hit(l.center)==4 && l.clickTarget(4)==5);
    require(l.hit({987.5,50})==0 && l.hit({987.51,50})==-1);
    require(!l.contains({990,90}) && l.contains({992,50}));
    for (int i=0;i<6;++i) {
        auto a=gizmoLayout(frame(axes[i]),{1000,700});
        require(a.hit(a.center)==i && a.clickTarget(i)==(i^1));
        for (int hover=-1;hover<6;++hover)
            require(a.labelVisible(i,hover)==(i%2==0 || i==hover));
    }
    auto tilted=gizmoLayout(orbitCamera(front,{.001,0}),{1000,700});
    require(tilted.hit(tilted.center)==4 && tilted.clickTarget(4)==4);
    auto rolled=gizmoLayout({{0,0,1},{1,0,0}},{1000,700});
    require(rolled.aligned<0 && rolled.clickTarget(rolled.hit(rolled.center))==5);
    require(!gizmoLayout(front,{259,500}).valid && !gizmoLayout({},{500,500}).valid);
    require(orbitCamera(front,{150,0}).eye[0]<-.999999);
    require(orbitCamera(front,{0,150}).eye[1]>.999999);
    auto f = front;
    std::mt19937 rng(55);
    std::uniform_real_distribution<double> delta(-170.,170.);
    for (int i=0;i<10007;++i) {
        f = i<7 ? frame(Orientation(i)) : orbitCamera(f,{delta(rng),delta(rng)});
        const auto layout = gizmoLayout(f,{1000,700});
        require(layout.valid && layout==gizmoLayout(f,{1000,700}));
        double u=0,e=0,d=0;
        for (int j=0;j<3;++j) {
            u+=f.up[j]*f.up[j]; e+=f.eye[j]*f.eye[j]; d+=f.up[j]*f.eye[j];
        }
        require(std::abs(u-1)<1.e-9 && std::abs(e-1)<1.e-9 && std::abs(d)<1.e-9);
        for (int j=0;j<6;++j) {
            auto p=layout.node[j]-layout.center;
            require(QPointF::dotProduct(p,p)<=31.*31.+1.e-8);
            int expected=j;
            auto depth=[&](int k){ return f.eye[k/2]*(k%2 ? -1. : 1.); };
            for (int k=0;k<6;++k) {
                auto q=layout.node[j]-layout.node[k];
                if (QPointF::dotProduct(q,q)<=5.5*5.5 && (depth(k)>depth(expected) ||
                    (depth(k)==depth(expected) && k<expected))) expected=k;
            }
            require(layout.hit(layout.node[j])==expected);
        }
    }
}
