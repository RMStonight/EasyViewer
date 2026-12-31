#pragma once
#include "Neutral.h"
#include "cad/SldprtContainer.h"

#include <QJsonObject>
#include <QSet>
#include <array>
#include <cmath>
#include <set>

namespace k0 {
using Point = std::array<double,3>;
using SavedFace = rcv::sldprt::Body::SavedFace;

using rcv::sldprt::neutral::checkConfiguration;

// All inputs here are in native part coordinates (metres). These diagnostic
// comparisons neither estimate dimensions nor grant measurement permissions.
struct Placement {
    int origins = 0, axes = 0, radii = 0, pointMatches = 0, uniquePoints = 0;
    int bodiesWithHit = 0, bodiesWithoutMesh = 0, bodiesNoVertex = 0, bodiesNoHit = 0;
    int incidences = 0, overMicron = 0, overTolerance = 0, overMillimetre = 0;
    int affectedBodies = 0, affectedFaces = 0;
    double maxGap = 0;

    void surface(const SavedFace& saved, const rcv::xt::Node& n) {
        if (n.type < 50 || n.type > 54) return;
        if (n.type != 50) {
            for (int j = 0; j < 3; ++j)
                check(std::abs(saved.origin[j] - n.number(7+j)) <= 1.e-12, "surface origin mismatch");
            ++origins;
        }
        if (n.type != 53) {
            bool same = true, opposite = true;
            for (int j = 0; j < 3; ++j) {
                same &= std::abs(saved.direction[j] - n.number(10+j)) <= 1.e-12;
                opposite &= std::abs(saved.direction[j] + n.number(10+j)) <= 1.e-12;
            }
            check(same || opposite, "surface direction mismatch");
            ++axes;
        }
        if (n.type == 51 || n.type == 52) {
            check(std::abs(saved.radius - n.number(13)) <= 1.e-12, "reference radius mismatch");
            ++radii;
        }
    }

    static double residual(const rcv::xt::Node& p, const rcv::xt::Node& n) {
        const double x = p.number(5)-n.number(7), y = p.number(6)-n.number(8), z = p.number(7)-n.number(9);
        if (n.type == 53) return std::abs(std::hypot(x,y,z) - n.number(10));
        const double a = n.number(10), b = n.number(11), c = n.number(12);
        check(std::abs(std::hypot(a,b,c) - 1.) < 1.e-9, "axis not unit");
        const double h = a*x+b*y+c*z;
        if (n.type == 50) return std::abs(h);
        const double radial = std::hypot(x-a*h,y-b*h,z-c*h) - n.number(13);
        if (n.type == 51) return std::abs(radial);
        if (n.type == 52) return std::abs(radial*n.number(15) - h*n.number(14));
        return std::abs(std::hypot(radial,h) - std::abs(n.number(14)));
    }

    // Indexed by local FACE transmit id, metres. Absence means no measured
    // excess, including faces outside this diagnostic's analytic coverage.
    QHash<int, double> evaluate(const rcv::xt::Nodes& data, const QVector<Point>& displayed) {
        const auto node = [&](int id, int type = 0) -> const rcv::xt::Node& {
            const auto it = data.constFind(id);
            check(it != data.cend() && (!type || it->type == type), "missing incidence");
            return *it;
        };
        using Triple = std::array<float,3>;
        std::set<Triple> points;
        QSet<std::pair<int,int>> visited;
        QHash<int, double> affected;
        for (const auto& n : data) {
            check(n.type != 100, "unexpected local transform");
            if (n.type == 18) {
                const auto& p = node(n.ref(5),29);
                Triple v;
                for (int j = 0; j < 3; ++j) {
                    check(std::abs(p.number(5+j)) < 1.e12, "point out of range");
                    v[j] = float(p.number(5+j));
                }
                points.insert(v);
            }
            if (n.type != 17 || !n.ref(1) || !n.ref(4)) continue;
            const int face = node(n.ref(1),15).ref(3);
            const auto& carrier = node(node(face,14).ref(7));
            if (carrier.type < 50 || carrier.type > 54) continue;
            const auto key = std::pair(n.ref(4),face);
            if (visited.contains(key)) continue;
            visited.insert(key);
            const auto& vertex = node(n.ref(4),18);
            const double gap = residual(node(vertex.ref(5),29), carrier);
            check(std::isfinite(gap), "invalid support residual");
            ++incidences;
            maxGap = std::max(maxGap, gap);
            // 1 micron is just a reporting band. A tolerant vertex can lie
            // well away from the analytic support, even with no mesh present.
            if (gap > 1.e-6) {
                affected.insert(face, std::max(affected.value(face), gap));
                ++overMicron;
                if (!(vertex.values.at(6) >= gap)) ++overTolerance;
                if (gap > .001) ++overMillimetre;
            }
        }
        if (!affected.empty()) ++affectedBodies;
        affectedFaces += int(affected.size());
        uniquePoints += int(points.size());
        if (displayed.isEmpty()) ++bodiesWithoutMesh;
        else if (points.empty()) ++bodiesNoVertex;
        else {
            const auto count = points.size();
            for (const auto& p : displayed) points.erase(Triple{float(p[0]),float(p[1]),float(p[2])});
            if (count == points.size()) ++bodiesNoHit;
            else ++bodiesWithHit;
            pointMatches += int(count - points.size());
        }
        return affected;
    }
    QJsonObject report() const {
        return {{"matchingOrigins",origins},{"parallelAxes",axes},{"matchingRadii",radii},
                {"bodyPointPairs",uniquePoints},{"floatMatches",pointMatches},{"bodiesWithHits",bodiesWithHit},
                {"noMesh",bodiesWithoutMesh},{"meshWithoutSourceVertex",bodiesNoVertex},{"noMatch",bodiesNoHit},
                {"vertexFaceChecks",incidences},{"overOneMicron",overMicron},{"overOneMm",overMillimetre},
                {"overOneMicronBeyondVertexTolerance",overTolerance},{"affectedBodies",affectedBodies},
                {"affectedFaces",affectedFaces},{"maxSupportGapMm",1000. * maxGap}};
    }
};
} // namespace k0
