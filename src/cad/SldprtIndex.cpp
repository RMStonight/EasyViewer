#include "cad/SldprtIndex.h"

#include "cad/SldprtHistory.h"
#include "cad/StepImport.h"

#include <BRep_Tool.hxx>
#include <Poly_Triangulation.hxx>
#include <TopoDS.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <optional>

namespace rcv::sldprt {
namespace {
using neutral::at;
using neutral::check;
using xt::Node;
using xt::Nodes;

constexpr double scale = 1000.; // saved part space is in metres
constexpr double match = 1.e-5; // mm, independent of display precision
constexpr double period = 2. * std::numbers::pi;

bool precise(double tolerance) {
    // An unset local tolerance uses the root body's validated resolution.
    return std::isnan(tolerance) || (tolerance >= 0. && tolerance <= match / scale);
}

gp_Pnt point(const Node& n, int k) {
    gp_Pnt p(scale * n.number(k), scale * n.number(k + 1), scale * n.number(k + 2));
    check(p.XYZ().SquareModulus() < 1.e20, "point out of range");
    return p;
}

gp_Dir direction(const Node& n, int k) {
    gp_Vec v(n.number(k), n.number(k + 1), n.number(k + 2));
    check(std::abs(v.Magnitude() - 1.) <= 1.e-9, "invalid unit direction");
    return gp_Dir(v);
}

bool positive(const Node& n, int k) {
    check(n.ref(k) == '+' || n.ref(k) == '-', "unknown sense");
    return n.ref(k) == '+';
}

bool parallel(const gp_Dir& a, const gp_Dir& b) {
    return a.XYZ().Crossed(b.XYZ()).SquareModulus() <= 1.e-18;
}

double coneDistance(const Feature& cone, double radius, double height) {
    const double s = std::sin(cone.semiAngle), c = std::cos(cone.semiAngle);
    // Clamp to the apex instead of accepting the extension of the generatrix.
    const double z = height + cone.radius * c / s;
    if (radius * s + z * c < 0.) return std::hypot(radius, z);
    return std::abs((radius - cone.radius) * c - height * s);
}

double distance(const Feature& support, const gp_Pnt& p) {
    const gp_Vec v(support.a, p);
    if (support.kind == Kind::Plane) return std::abs(v.Dot(support.axis));
    if (support.kind == Kind::Sphere) return std::abs(v.Magnitude() - support.radius);
    const double r = v.Crossed(support.axis).Magnitude();
    if (support.kind == Kind::Cone) return coneDistance(support, r, v.Dot(support.axis));
    if (support.kind == Kind::Torus)
        return std::abs(std::hypot(r - support.radius, v.Dot(support.axis)) - support.minorRadius);
    return std::abs(r - support.radius);
}

void compareCarrier(const Body::SavedFace& saved, const Node& n) {
    if (n.type < 50 || n.type > 54) return;
    bool same = true, opposite = true;
    for (int j = 0; j < 3; ++j) {
        if (n.type != 50)
            check(std::abs(saved.origin[j] - n.number(7+j)) <= 1.e-12, "surface origin mismatch");
        if (n.type != 53) {
            same &= std::abs(saved.direction[j] - n.number(10+j)) <= 1.e-12;
            opposite &= std::abs(saved.direction[j] + n.number(10+j)) <= 1.e-12;
        }
    }
    check(same || opposite, "surface direction mismatch");
    if (n.type != 50)
        check(std::abs(saved.radius - n.number(n.type == 53 ? 10 : 13)) <= 1.e-12,
              "reference radius mismatch");
    if (n.type == 52)
        check(std::abs(saved.coneAngle - std::atan2(n.number(14), n.number(15))) <= 1.e-12,
              "cone angle mismatch");
}

std::optional<Feature> carrier(const Node& n, int id) {
    positive(n, 6);
    Feature f;
    f.source = id;
    f.a = point(n, 7);
    f.axis = direction(n, n.type == 53 ? 11 : 10);
    switch (n.type) {
    case 50:
        f.kind = Kind::Plane;
        f.x = direction(n, 13);
        break;
    case 51:
        f.kind = Kind::Cylinder;
        f.radius = n.number(13) * scale;
        f.x = direction(n, 14);
        break;
    case 52: {
        f.kind = Kind::Cone;
        f.radius = n.number(13) * scale;
        // In this schema radius increases along the source axis.
        const double s = n.number(14), c = n.number(15);
        if (!(s > 1.e-9 && c > 1.e-9 && std::abs(std::hypot(s, c) - 1.) <= 1.e-9)) return {};
        f.semiAngle = std::atan2(s, c);
        f.x = direction(n, 16);
        break;
    }
    case 53:
        f.kind = Kind::Sphere;
        f.radius = n.number(10) * scale;
        f.x = direction(n, 14);
        break;
    case 54:
        f.kind = Kind::Torus;
        f.radius = n.number(13) * scale;
        f.minorRadius = n.number(14) * scale;
        if (!(f.minorRadius > match && f.radius - f.minorRadius > match)) return {};
        f.x = direction(n, 15);
        break;
    default:
        return {};
    }
    // A cone's source origin may be its apex.
    if (f.kind != Kind::Plane && !(f.kind == Kind::Cone && f.radius == 0.)
        && !(f.radius > match && f.radius < 1.e10)) return {};
    if (std::abs(f.axis.Dot(f.x)) > 1.e-9) return {};
    return f;
}

// Require a short local chord. Bound azimuth as well as surface normal:
// two samples across a steep cone or the top of a torus can have nearly
// identical normals without being local to each other.
bool localChord(const Feature& f, const gp_Pnt& a, const gp_Pnt& b) {
    auto close = [](const gp_Vec& u, const gp_Vec& v) {
        return u.Dot(v) > std::cos(std::numbers::pi / 6.) * u.Magnitude() * v.Magnitude();
    };
    const gp_Vec p(f.a, a), q(f.a, b);
    if (f.kind == Kind::Sphere) return close(p, q);
    const gp_Vec axis(f.axis);
    const double h = p.Dot(axis), k = q.Dot(axis);
    const auto u = p - axis * h, v = q - axis * k;
    const double r = u.Magnitude(), s = v.Magnitude();
    if (r <= match || s <= match || !close(u, v)) return false;
    if (f.kind != Kind::Torus) return true;
    return close({r - f.radius, h, 0}, {s - f.radius, k, 0})
        && close(p - u * (f.radius / r), q - v * (f.radius / s));
}

// The mesh can disprove a placement, never supply a dimension. The
// importer compacts the single-precision points in order of first use.
struct Witnesses {
    struct Sample { gp_Pnt point; double tolerance; bool onSurface; };
    QVector<Sample> samples;
    const Context& ctx;
    qint64& budget;

    void charge(qint64 amount) const {
        if ((budget >> 16) != ((budget - amount) >> 16)) ctx.check();
        budget -= amount;
        if (budget < 0) throw Failure{ImportError::ResourceLimit, QStringLiteral("原始几何位置核验超出限制。")};
    }

    bool spansArea() const {
        if (samples.size() < 3) return false;
        const auto& a = samples.front();
        const auto b = std::find_if(samples.cbegin(), samples.cend(), [&](const Sample& s) {
            return a.point.Distance(s.point) > std::max(a.tolerance, s.tolerance);
        });
        if (b == samples.cend()) return false;
        const gp_Vec ab(a.point, b->point);
        return std::any_of(samples.cbegin(), samples.cend(), [&](const Sample& s) {
            return ab.Crossed(gp_Vec(a.point, s.point)).Magnitude() >
                   ab.Magnitude() * std::max({s.tolerance, a.tolerance, b->tolerance});
        });
    }

    // Some strips split a straight facet edge. Demand a connected chain of
    // collinear mesh edges ending in two independently verified samples.
    // Only exact coordinate duplicates within THIS face connect strips.
    bool checkSplits(const Feature& support, const Poly_Triangulation& mesh, const Face& face, int base) {
        if (face.end - face.begin > 131072) return false;
        if (samples.size() >= 4096) ctx.check(samples.size() * 384);
        QVector<int> aliases;
        aliases.reserve(samples.size());
        std::map<std::array<double,3>, int> unique;
        for (int i = 0; i < samples.size(); ++i) {
            const auto& p = samples[i].point;
            aliases.append(unique.try_emplace({p.X(), p.Y(), p.Z()}, i).first->second);
        }
        QVector<QVector<int>> links(samples.size());
        for (int i = face.begin; i < face.end; ++i) {
            if (!(i & 8191)) ctx.check();
            const auto t = mesh.Triangle(i + 1);
            for (int j = 1; j <= 3; ++j) {
                const int a = aliases[t.Value(j) - base];
                if (samples[a].onSurface) continue;
                for (int k = 1; k <= 3; ++k) {
                    const int b = aliases[t.Value(k) - base];
                    if (a == b || links[a].contains(b)) continue;
                    if (links[a].size() == 32) return false;
                    links[a].append(b);
                }
            }
        }
        for (int i = 0; i < samples.size(); ++i) {
            const auto& s = samples[i];
            if (s.onSurface || aliases[i] != i) continue;
            QVector<int> ends;
            auto walk = [&](auto&& self, int id, int remaining) -> bool {
                if (samples[id].onSurface) {
                    if (ends.size() == 32) return false;
                    ends.append(id);
                } else if (remaining) {
                    const gp_Vec a(s.point, samples[id].point);
                    charge(links[id].size());
                    for (int next : links[id]) {
                        const gp_Vec b(s.point, samples[next].point);
                        if (a.Dot(b) > a.SquareMagnitude()
                            && a.Crossed(b).Magnitude() <= s.tolerance * b.Magnitude()
                            && !self(self, next, remaining - 1)) return false;
                    }
                }
                return true;
            };
            for (int next : links[i])
                if (!walk(walk, next, 6)) return false;
            bool split = false;
            charge(ends.size() * ends.size());
            for (int j = 1; !split && j < ends.size(); ++j) {
                const auto& p = samples[ends[j]].point;
                const gp_Vec a(s.point, p);
                for (int k = 0; !split && k < j; ++k) {
                    const auto& q = samples[ends[k]].point;
                    const gp_Vec b(s.point, q);
                    split = a.Dot(b) < 0. && a.Crossed(b).Magnitude() <= s.tolerance * p.Distance(q)
                         && localChord(support, p, q);
                }
            }
            if (!split) return false;
        }
        return true;
    }

    bool agrees(const Feature& support, const Poly_Triangulation& mesh, const Face& face) {
        const int base = mesh.Triangle(face.begin + 1).Value(1);
        bool offSurface = false;
        int last = 0;
        for (int i = face.begin; i < face.end; ++i) {
            if (!(i & 8191)) ctx.check();
            const auto triangle = mesh.Triangle(i + 1);
            for (int k = 1; k <= 3; ++k) {
                const int id = triangle.Value(k);
                if (id < base) return false;
                if (id <= last) continue;
                if (id - base != samples.size()) return false;
                last = id;
                const auto p = mesh.Node(id);
                const double eps = match + std::numeric_limits<float>::epsilon() * p.XYZ().Modulus();
                const bool onSurface = distance(support, p) <= eps;
                if (!onSurface && support.kind == Kind::Plane) return false;
                offSurface |= !onSurface;
                if (samples.size() == 65536) return false;
                if (samples.size() == 8192) ctx.check(2 << 20);
                samples.append({p, eps, onSurface});
            }
        }
        if (offSurface) {
            if (!checkSplits(support, mesh, face, base)) return false;
            // A subdivision point is never a witness for a vertex or edge.
            samples.removeIf([](const Sample& s){ return !s.onSurface; });
            return spansArea();
        }
        return true;
    }

    bool contains(const gp_Pnt& p) const {
        charge(samples.size());
        return std::any_of(samples.cbegin(), samples.cend(), [&](const Sample& s) {
            return s.point.SquareDistance(p) <= s.tolerance * s.tolerance;
        });
    }

    // A closed rim needs three distinct witnesses. For an arc, in addition
    // to both original vertices, require a witness inside its directed span.
    bool onCircle(const Feature& f) const {
        charge(samples.size());
        const auto y = f.axis.Crossed(f.x);
        gp_Pnt a, b;
        int count = 0;
        for (const auto& s : samples) {
            const gp_Vec v(f.a, s.point);
            if (std::abs(v.Dot(f.axis)) > s.tolerance ||
                std::abs(v.Magnitude() - f.radius) > s.tolerance) continue;
            if (f.last - f.first < period) {
                const double angle = std::atan2(v.Dot(y), v.Dot(f.x));
                const double u = std::fmod(angle - f.first + 2.*period, period);
                const double delta = s.tolerance / f.radius;
                if (u > delta && u < f.last - f.first - delta) return true;
            } else if (!count) {
                a = s.point;
                ++count;
            } else if (a.Distance(s.point) > s.tolerance) {
                if (count == 2 && b.Distance(s.point) > s.tolerance) return true;
                b = s.point;
                count = 2;
            }
        }
        return false;
    }
};

std::optional<gp_Pnt> vertex(const Nodes& data, int id, const Feature& support, const Witnesses& saved) {
    const auto& v = at(data, id, 18);
    if (v.ref(7) != 1 || !precise(v.values.at(6))) return {};
    const auto& p = at(data, v.ref(5), 29);
    if (p.ref(2) != id) return {};
    const auto result = point(p, 5);
    if (distance(support, result) > match || !saved.contains(result)) return {};
    return result;
}

double wrap(double u) {
    u = std::fmod(u, period);
    if (u < 0.) u += period;
    return u < period ? u : 0.;
}

// Check the entire source circle, not just two coincident trim points.
bool circleOn(const Feature& f, const Feature& support) {
    const gp_Vec d(support.a, f.a);
    if (support.kind == Kind::Sphere) {
        return d.Crossed(f.axis).Magnitude() <= match
            && std::abs(std::hypot(d.Dot(f.axis), f.radius) - support.radius) <= match;
    }
    const double h = d.Dot(support.axis);
    if (!parallel(f.axis, support.axis)) {
        // Meridian of a ring torus. Other oblique sections are unsupported.
        return support.kind == Kind::Torus && std::abs(h) <= match
            && std::abs(d.Magnitude() - support.radius) <= match
            && std::abs(f.radius - support.minorRadius) <= match
            && std::abs(f.axis.Dot(support.axis)) <= 1.e-9 && std::abs(d.Dot(f.axis)) <= match;
    }
    if (support.kind == Kind::Plane) return std::abs(h) <= match;
    if (d.Crossed(support.axis).Magnitude() > match) return false;
    if (support.kind == Kind::Cone) return coneDistance(support, f.radius, h) <= match;
    if (support.kind == Kind::Torus)
        return std::abs(std::hypot(f.radius - support.radius, h) - support.minorRadius) <= match;
    return support.kind == Kind::Cylinder && std::abs(f.radius - support.radius) <= match;
}

// Use explicit EDGE curves only. A curve on one FIN can be a tolerant,
// face-specific approximation. A 133 curve must agree with both its
// parameters on the original basis and its directed topological endpoints.
std::optional<Feature> boundary(const Nodes& data, int id, const Node& fin, const Feature& support,
                                const Witnesses& saved) {
    const int edgeId = fin.ref(6);
    if (!edgeId || !fin.ref(5)) return {};
    const auto& edge = at(data, edgeId, 16);
    if (!edge.ref(6) || edge.ref(9) != 1 || !precise(edge.values.at(2))) return {};
    const auto& mate = at(data, fin.ref(5), 17);
    if (mate.ref(5) != id || mate.ref(7) || fin.ref(7) || mate.ref(6) != edgeId
        || positive(mate, 9) == positive(fin, 9)
        || (edge.ref(3) != id && edge.ref(3) != fin.ref(5))) return {};
    const auto& curve = at(data, edge.ref(6));
    if (curve.ref(2) != edgeId) return {};
    const bool trimmed = curve.type == 133;
    const auto& basis = trimmed ? at(data, curve.ref(7)) : curve;
    if ((trimmed && basis.ref(2) != 1) || (basis.type != 30 && basis.type != 31)) return {};

    const int from = at(data, fin.ref(3), 17).ref(4), to = fin.ref(4);
    if (mate.ref(4) != from || (mate.ref(1) && at(data, mate.ref(3), 17).ref(4) != to)) return {};
    const bool ring = !from && !to;
    const bool forward = positive(fin, 9) == positive(curve, 6);
    gp_Pnt start, end;
    if (ring) {
        if (basis.type != 31 || fin.ref(2) != id || fin.ref(3) != id) return {};
    } else {
        if (!from || !to) return {};
        const auto a = vertex(data, from, support, saved), b = vertex(data, to, support, saved);
        if (!a || !b) return {};
        start = forward ? *a : *b;
        end = forward ? *b : *a;
    }
    double u = 0., v = 0.;
    if (trimmed) {
        const auto a = point(curve, 8), b = point(curve, 11);
        if (!ring && (a.Distance(start) > match || b.Distance(end) > match)) return {};
        start = a;
        end = b;
        u = curve.number(14);
        v = curve.number(15);
        if (std::max(std::abs(u), std::abs(v)) > 1.e8 || positive(basis, 6) != (u < v)) return {};
    }

    Feature f;
    f.source = edgeId;
    f.axis = direction(basis, 10);
    const auto origin = point(basis, 7);
    if (basis.type == 30) {
        if (start.Distance(end) <= match) return {};
        if (support.kind == Kind::Sphere || support.kind == Kind::Torus) return {};
        if (support.kind == Kind::Cone &&
            std::abs(std::abs(f.axis.Dot(support.axis)) - std::cos(support.semiAngle)) > 1.e-9) return {};
        if (support.kind == Kind::Cylinder && !parallel(f.axis, support.axis)) return {};
        if (support.kind == Kind::Plane && std::abs(f.axis.Dot(support.axis)) > 1.e-9) return {};
        // The finite edge belongs to the native line. A vertex within the
        // model resolution may be a little off it and must not tilt it.
        auto endpoint = [&](const gp_Pnt& p, double parameter) {
            const double t = trimmed ? parameter * scale : gp_Vec(origin, p).Dot(f.axis);
            return origin.Translated(gp_Vec(f.axis) * t);
        };
        f.kind = Kind::Line;
        f.a = endpoint(start, u);
        f.b = endpoint(end, v);
        if (f.a.Distance(start) > match || f.b.Distance(end) > match || f.a.Distance(f.b) <= match
            || distance(support, f.a) > match || distance(support, f.b) > match) return {};
        if (support.kind == Kind::Cone
            && distance(support, f.a.Translated(gp_Vec(f.a, f.b) * .5)) > match) return {};
        return f;
    }

    f.kind = Kind::Circle;
    f.a = origin;
    f.x = direction(basis, 13);
    f.radius = basis.number(16) * scale;
    if (!(f.radius > match && f.radius < 1.e10) || std::abs(f.x.Dot(f.axis)) > 1.e-9
        || !circleOn(f, support)) return {};

    const gp_Vec x(f.x), y(f.axis.Crossed(f.x));
    if (!trimmed && !ring) {
        auto angle = [&](const gp_Vec& d) { return wrap(std::atan2(d.Dot(y), d.Dot(x))); };
        u = angle(gp_Vec(origin, start));
        v = angle(gp_Vec(origin, end));
        if (v <= u) v += period;
    }
    if (trimmed || !ring) {
        auto evaluate = [&](double t) {
            return origin.Translated((x * std::cos(t) + y * std::sin(t)) * f.radius);
        };
        if (evaluate(u).Distance(start) > match || evaluate(v).Distance(end) > match) return {};
        const double span = std::abs(v - u);
        if (span <= 1.e-10 || span > period + 1.e-10) return {};
        if (ring || from == to) {
            if (std::abs(span - period) > 1.e-10) return {};
        } else {
            if (start.Distance(end) <= match) return {};
            f.first = wrap(std::min(u, v));
            f.last = f.first + span;
            return f;
        }
    }
    f.last = period;
    return f;
}

struct Builder {
    const Context& ctx;
    Index& out;
    bool legacy;
    int count = 0;
    qint64 comparisons = 128'000'000;

    void append(Face& face, const Feature& f) {
        if (++count > 1'000'000 || face.features.size() >= 16384)
            throw Failure{ImportError::ResourceLimit, QStringLiteral("原始几何索引超出限制。")};
        if (!((count - 1) & 4095)) ctx.check(1 << 20);
        face.features.append(f);
    }

    void populate(Face& face, const Nodes& data, int id, const Node& n,
                  const Poly_Triangulation& mesh, QSet<int>& seen) {
        const auto& source = at(data, id, 14);
        if (!precise(source.values.at(2)) || (!source.ref(5) && n.type != 53)) return;
        positive(source, 8);
        const auto analytic = carrier(n, id);
        if (!analytic) return;
        const auto& support = *analytic;
        Witnesses saved{{}, ctx, comparisons};
        // DL 6000 supplies no redundant carrier fields. In addition to
        // the body/face join, require a non-collinear patch and check
        // all displayed points against the native support.
        if (!saved.agrees(support, mesh, face) || (legacy && !saved.spansArea())) return;
        append(face, support);
        QSet<int> emitted;
        for (int l = source.ref(5); l; l = at(data, l, 15).ref(4)) {
            const auto& loop = at(data, l, 15);
            check(!seen.contains(l) && loop.ref(3) == id, "ambiguous loop");
            seen.insert(l);
            int cursor = loop.ref(2);
            do {
                if (!(seen.size() & 2047)) ctx.check();
                const auto& fin = at(data, cursor, 17);
                check(!seen.contains(cursor) && fin.ref(1) == l &&
                      at(data, fin.ref(2), 17).ref(3) == cursor &&
                      at(data, fin.ref(3), 17).ref(2) == cursor, "ambiguous fin");
                seen.insert(cursor);
                const int v = fin.ref(4);
                if (v && !emitted.contains(v)) {
                    if (const auto p = vertex(data, v, support, saved)) {
                        Feature f;
                        f.source = v;
                        f.a = *p;
                        append(face, f);
                        emitted.insert(v);
                    }
                }
                if (!emitted.contains(fin.ref(6))) {
                    if (const auto f = boundary(data, cursor, fin, support, saved);
                        f && (f->kind != Kind::Circle || saved.onCircle(*f))) {
                        append(face, *f);
                        emitted.insert(f->source);
                    }
                }
                cursor = fin.ref(2);
            } while (cursor != loop.ref(2));
        }
    }

    void body(const Nodes& data, const SavedBody& saved, const Document& doc) {
        const auto& root = at(data, 1, 12);
        check(std::abs(root.number(9) - scale) <= 1.e-9 && root.number(10) > 0.
              && precise(root.number(10)), "unexpected body scale or resolution");
        Handle(Poly_Triangulation) mesh;
        if (saved.node >= 0) {
            const auto& node = doc.nodes.at(saved.node);
            check(!node.shape.IsNull() && node.shape.ShapeType() == TopAbs_FACE, "missing display mesh");
            TopLoc_Location loc;
            mesh = BRep_Tool::Triangulation(TopoDS::Face(node.shape), loc);
            check(!mesh.IsNull() && loc.IsIdentity() && mesh->NbTriangles() == node.displayTriangleCount,
                  "unexpected display placement");
            out.nodes[saved.node].reserve(saved.faces.size());
        }
        QHash<quint32, int> native;
        QSet<int> owners;
        int records = 0;
        for (auto f = data.cbegin(); f != data.cend(); ++f) {
            if (!(++records & 8191)) ctx.check();
            check(f->type != 100, "unexpected local transform");
            if (f->type == 15) {
                const auto& owner = at(data, f->ref(3), 14);
                check(owner.ref(5) || at(data, owner.ref(7)).type != 53, "unlinked spherical trim");
            }
            if (f->type != 14) continue;
            const auto& shell = at(data, f->ref(6), 13);
            const int region = shell.ref(7);
            check((region || shell.ref(2)) && (!shell.ref(2) || shell.ref(2) == 1)
                  && (!region || at(data, region, 19).ref(2) == 1), "conflicting shell ownership");
            check(f->ref(0) && !native.contains(f->ref(0)), "ambiguous face");
            native.insert(f->ref(0), f.key());
            // An analytic surface can belong to several faces. Only the
            // referenced owner or a member of its reciprocal cycle qualifies.
            const auto& n = at(data, f->ref(7));
            if (n.type < 50 || n.type > 54 || n.ref(2) != f.key()) continue;
            owners.insert(f.key());
            if (!f->ref(9) && !f->ref(10)) continue;
            int cursor = f.key();
            do {
                const int next = at(data, cursor, 14).ref(9);
                const auto& other = at(data, next, 14);
                check(other.ref(10) == cursor && other.ref(7) == f->ref(7)
                      && (next == f.key() || !owners.contains(next)), "ambiguous surface owner");
                owners.insert(next);
                if (!(owners.size() & 2047)) ctx.check();
                cursor = next;
            } while (cursor != f.key());
        }
        int end = 0;
        QSet<int> seen;
        const int total = mesh.IsNull() ? 0 : mesh->NbTriangles();
        for (const auto& row : saved.faces) {
            if (!(native.size() & 2047)) ctx.check();
            const int id = native.take(row.id);
            const auto& face = at(data, id, 14);
            constexpr int carriers[] = {50,51,52,53,54,124,56,60,67,68};
            if (legacy) check(row.kind == 0, "unexpected legacy carrier");
            else check(row.kind >= 4001 && row.kind <= 4010, "display carrier");
            const auto& n = at(data, face.ref(7), legacy ? 0 : carriers[row.kind - 4001]);
            if (!legacy) compareCarrier(row, n);
            check(row.firstTriangle == end && end <= row.pastTriangle && row.pastTriangle <= total
                  && row.empty == (end == row.pastTriangle), "invalid face range");
            end = row.pastTriangle;
            if (mesh.IsNull()) continue;
            auto& target = out.nodes[saved.node].emplaceBack(Face{row.firstTriangle, end, {}});
            if (!row.empty && owners.contains(id)) populate(target, data, id, n, *mesh, seen);
        }
        check(end == total && native.empty(), "incomplete face mapping");
    }
};
} // namespace

std::shared_ptr<const Index> buildIndex(const QString& path, const Document& doc, const Context& ctx) try {
    ctx.check();
    check(doc.sldprt && doc.sourceFormat == "SLDPRT" && doc.sourceUnit == "m"
          && doc.internalUnit == "mm", "unexpected document");
    const auto& info = *doc.sldprt;
    check(info.source.canIndex() && info.source.version == info.version && info.source.digest.size() == 32
          && !info.saved.empty() && info.saved.size() == info.stats.bodies, "missing display identity");
    ctx.check(quint64(info.saved.size()) * 128 + quint64(info.stats.faces) * sizeof(Face));
    QHash<quint32, const SavedBody*> displays;
    const bool legacy = info.version == 6000;
    QSet<quint32> groups, tags;
    int node = 1;
    qint64 faces = 0;
    for (const auto& saved : info.saved) {
        check(saved.id && !displays.contains(saved.id), "ambiguous display identity");
        if (legacy) {
            check(!saved.faces.empty(), "missing legacy display group");
            const auto group = saved.faces.front().legacyGroup;
            check(group && !groups.contains(group), "ambiguous legacy group");
            groups.insert(group);
            for (const auto& face : saved.faces) {
                if (!(tags.size() & 8191)) ctx.check();
                check(face.legacyGroup == group && face.id && face.legacyTag && !tags.contains(face.legacyTag),
                      "ambiguous legacy face");
                tags.insert(face.legacyTag);
            }
        }
        if (saved.node != -1) {
            check(saved.node == node, "unexpected node order");
            ++node;
        }
        displays.insert(saved.id, &saved);
        faces += saved.faces.size();
    }
    check(node == doc.nodes.size() && faces == info.stats.faces, "incomplete display mapping");
    const auto streams = readGeometryStreams(path, info.source, ctx);
    neutral::checkConfiguration(streams);
    QByteArray version;
    neutral::inspectHistory(streams.partition, streams.ghost, &version, ctx, streams.layoutVersion);
    auto out = std::make_shared<Index>();
    out->nodes.resize(node);
    Builder builder{ctx, *out, legacy};
    neutral::forEachBody(streams.localBodies, [&](QByteArrayView, QByteArrayView binary) {
        const auto data = neutral::decodeBody(binary, version, ctx, streams.layoutVersion);
        const auto saved = displays.take(neutral::atomId(data, streams.layoutVersion));
        check(saved, "unmatched body");
        builder.body(data, *saved, doc);
    }, ctx, streams.layoutVersion);
    check(displays.empty(), "unmatched display record");
    verifySource(path, info.source, ctx);
    return builder.count ? out : nullptr;
} catch (const std::runtime_error&) {
    ctx.check();
    return {};
}
} // namespace rcv::sldprt
