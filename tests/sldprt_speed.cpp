// Native end-to-end benchmark. Only test names, counters and latencies go to stdout.
#include "SldprtReference.h"
#include "app/MainWindow.h"
#include "app/MeasurePanel.h"
#include "cad/SldprtContainer.h"
#include "cad/SldprtIndex.h"
#include "view/Viewport.h"

#include <BRep_Tool.hxx>
#include <Message.hxx>
#include <Message_Messenger.hxx>
#include <TopoDS.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMouseEvent>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <future>
#include <iostream>
#include <numbers>
#include <queue>
#include <utility>

namespace {
using namespace rcv;
using sldprt::Feature;
using sldprt::Kind;
using Mode = MeasureMode;

void report(const QJsonObject& row) {
    std::cout << QJsonDocument(row).toJson(QJsonDocument::Compact).constData() << std::endl;
}
struct Failure { const char* reason; };
void check(bool ok, const char* reason) {
    if (!ok) throw Failure{reason};
}
double ms(qint64 ns) { return ns / 1.e6; }

DocumentPtr open(MainWindow& window, const QString& path, bool keepPreview) {
    auto* v = window.viewport();
    auto* info = window.findChild<QLabel*>("modelInfo");
    DocumentPtr preview;
    QElapsedTimer clock;
    QEventLoop loop;
    QTimer poll;
    poll.setTimerType(Qt::PreciseTimer);
    qint64 installed = -1, drawn = -1, ready = -1;
    int opens = 0;
    QObject::connect(&window, &MainWindow::opened, &loop, [&] {
        ++opens;
        if (installed < 0) installed = clock.nsecsElapsed();
        // The final document releases the saved face directory. Keep the
        // immutable display publication only when exercising revalidation.
        if (keepPreview) preview = v->document();
    });
    QObject::connect(&window, &MainWindow::openFailed, &loop, [&] { loop.exit(1); });
    QObject::connect(v, &Viewport::failed, &loop, [&] { loop.exit(1); });
    QObject::connect(v, &Viewport::frameDrawn, &loop, [&] {
        if (installed >= 0 && drawn < 0 && v->document() && v->document()->sldprt)
            drawn = clock.nsecsElapsed();
    });
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            dialog->reject();
            loop.exit(4);
            return;
        }
        if (installed < 0) return;
        if (ready < 0 && v->document() && v->document()->hasSldprtIndex())
            ready = clock.nsecsElapsed();
        if (ready < 0 && info && !info->text().contains("正在核验原始几何")) loop.exit(3);
        if (ready >= 0 && drawn >= 0) loop.quit();
    });
    QTimer::singleShot(120000, &loop, [&] { loop.exit(2); });
    QTimer::singleShot(0,&loop,[&] {
        poll.start(2);
        clock.start();
        window.replaceFile(path);
    });
    const int status = loop.exec();
    poll.stop();
    const auto time = [](qint64 ns) { return ns < 0 ? QJsonValue() : QJsonValue(ms(ns)); };
    report({{"event","open"}, {"installedMs",time(installed)}, {"firstFrameMs",time(drawn)},
            {"measureReadyMs",time(ready)}, {"indexWorkMs",time(ready >= 0 ? v->document()->sldprt->indexNs : -1)},
            {"openSignals",opens}, {"status",status}});
    check(status == 0 && opens == 1 && drawn >= 0 && ready >= 0 && v->document()->canMeasure()
          && v->document()->fileName == QFileInfo(path).fileName(), "open-or-index");
    return preview;
}

bool fullCircle(const Feature& f) {
    return f.last-f.first >= 2.*std::numbers::pi - 1.e-10;
}

QMap<Kind,int> reportIndex(const sldprt::Info& info) {
    QMap<Kind,int> counts;
    int faces = 0, indexedFaces = 0, full = 0;
    for (const auto& node : info.index->nodes) {
        // Source IDs are body-local. Adjacent faces can cite the same
        // vertex or edge, but coincident geometry in separate bodies counts.
        QSet<int> seen;
        for (const auto& face : node) {
            // Entirely empty bodies have no node. Partly empty bodies
            // still carry zero-length rows to preserve face numbering.
            if (face.begin >= face.end) {
                check(face.begin == face.end && face.features.isEmpty(), "invalid-empty-face");
                continue;
            }
            ++faces;
            if (!face.features.isEmpty()) ++indexedFaces;
            for (const auto& f : face.features) {
                check(f.source > 0, "missing-source-id");
                if (seen.contains(f.source)) continue;
                seen.insert(f.source);
                ++counts[f.kind];
                if (f.kind == Kind::Circle && fullCircle(f)) ++full;
            }
        }
    }
    check(faces + info.stats.emptyFaces == info.stats.faces && indexedFaces == info.measurableFaces,
          "face-count-mismatch");
    report({{"event","index"},{"version",info.version},{"sourceFaces",info.stats.faces},{"emptyFaces",info.stats.emptyFaces},
            {"faces",faces},{"indexedFaces",indexedFaces},
            {"vertices",counts[Kind::Vertex]},{"lines",counts[Kind::Line]},
            {"circles",counts[Kind::Circle]},{"partialArcs",counts[Kind::Circle]-full},{"fullCircles",full},
            {"planes",counts[Kind::Plane]},{"cylinders",counts[Kind::Cylinder]},
            {"cones",counts[Kind::Cone]},{"spheres",counts[Kind::Sphere]},{"tori",counts[Kind::Torus]}});
    return counts;
}

// Only the app's first, read-only publication retains the original saved
// face directory. Make every mutable part private before altering a case.
Document displayCopy(const Document& preview) {
    Document copy = preview;
    copy.nodes.detach();
    auto& info = *copy.sldprt;
    info.source.digest.detach();
    info.saved.detach();
    for (auto& body : info.saved) body.faces.detach();
    return copy;
}

void verifyIndexSource(const QString& path, const DocumentPtr& preview, const DocumentPtr& published) {
    check(preview && preview->sldprt && !preview->hasSldprtIndex() && !preview->sldprt->saved.isEmpty()
          && published && published->hasSldprtIndex() && preview->generation == published->generation
          && preview->sldprt->source.digest == published->sldprt->source.digest, "missing-display-control");
    const auto& saved = preview->sldprt->saved;
    const auto& indexed = published->sldprt->index->nodes;
    int body = -1, face = -1;
    // A positive control must first rebuild the same usable ranges. A
    // budget failure or a missing input can never pass a negative case.
    {
        const auto control = sldprt::buildIndex(path,displayCopy(*preview),{});
        check(control && control->nodes.size() == indexed.size(), "source-control-rejected");
        for (int i = 0; i < saved.size(); ++i) {
            const int node = saved[i].node;
            if (node < 0) continue;
            const auto& a = control->nodes.at(node);
            const auto& b = indexed.at(node);
            check(a.size() == b.size() && a.size() == saved[i].faces.size(), "source-control-mapping");
            for (int j = 0; j < a.size(); ++j) {
                check(a[j].begin == b[j].begin && a[j].end == b[j].end &&
                      a[j].features.size() == b[j].features.size(), "source-control-range");
                if (body < 0 && !a[j].features.isEmpty()) {
                    body = i;
                    face = j;
                }
            }
        }
        check(body >= 0 && face >= 0 && saved[body].faces[face].id, "source-control-no-target");
        report({{"event","sourceControl"},{"accepted",true}});
    }
    const int node = saved[body].node;
    int trials = 0, rejected = 0;
    const auto negative = [&](const char* name, auto mutate, bool digest = false) {
        auto copy = displayCopy(*preview);
        mutate(copy);
        bool refused = false;
        try {
            const auto result = sldprt::buildIndex(path,copy,{});
            refused = !digest && !result;
        } catch (const sldprt::Failure& error) {
            // Source changes use a typed exception. Identity or placement
            // conflicts must instead return an empty index.
            if (!digest || error.code != ImportError::InvalidInput) throw;
            refused = true;
        }
        ++trials;
        if (refused) ++rejected;
        report({{"event","sourceCheck"},{"mode",name},{"rejected",refused}});
    };
    negative("changedDigest",[](Document& doc) {
        auto& digest = doc.sldprt->source.digest;
        digest[0] = char(digest.at(0) ^ 1);
    },true);
    negative("invalidBodyId",[&](Document& doc) { doc.sldprt->saved[body].id = 0; });
    negative("invalidFaceId",[&](Document& doc) { doc.sldprt->saved[body].faces[face].id = 0; });
    negative("invalidFaceRange",[&](Document& doc) { ++doc.sldprt->saved[body].faces[face].firstTriangle; });
    negative("changedPlacement",[&](Document& doc) {
        gp_Trsf shift;
        shift.SetTranslation(gp_Vec(1.,0.,0.));
        // Replace just the occurrence location. Never edit an OCCT mesh
        // or TShape shared with the viewer's document.
        doc.nodes[node].shape = doc.nodes[node].shape.Moved(TopLoc_Location(shift));
    });
    sldprt::verifySource(path,preview->sldprt->source,{});
    report({{"event","sourceSummary"},{"controls",1},{"trials",trials},{"rejected",rejected}});
    check(rejected == trials, "source-check-failed");
}

struct Candidate {
    double score;
    gp_Pnt point;
    const Feature* feature;
    int node;
    bool operator<(const Candidate& other) const { return score > other.score; }
};
using Candidates = QVector<Candidate>;
struct Targets {
    QMap<Kind,Candidates> byKind;
    Candidates full, trimmed, extrema;
};

// Project a world axis into the circle plane to locate the two stationary
// points of this coordinate. Reject proposals outside the original trim.
template<class Emit> void proposeExtrema(const Feature& f, Emit offer) {
    const gp_Vec x(f.x), y(f.axis.Crossed(f.x));
    for (int i = 1; i <= 3; ++i) {
        const double u = x.Coord(i), v = y.Coord(i);
        if (std::hypot(u,v)*f.radius <= 1.e-7) continue;
        const auto peak = std::atan2(v,u);
        for (double t : {peak,peak+std::numbers::pi}) {
            while (t < f.first) t += 2.*std::numbers::pi;
            if (t <= f.last)
                offer(f.a.Translated(f.radius * (std::cos(t)*x + std::sin(t)*y)));
        }
    }
}

// Pick proposals only. Neither the triangle coordinates nor the proposed
// feature can authorize a pick or supply the expected dimension.
Targets targets(Viewport* v, bool extended) {
    const auto doc = v->document();
    const auto& index = *doc->sldprt->index;
    const auto eye = v->camera().eye;
    const gp_XYZ axis(eye[0],eye[1],eye[2]);
    using Heap = std::priority_queue<Candidate>;
    QMap<Kind,Heap> best;
    Heap full, trimmed, extrema;
    const auto offer = [](Heap& list, const Candidate& c) {
        if (list.size() == 1024) {
            if (c.score <= list.top().score) return;
            list.pop();
        }
        list.push(c);
    };
    for (int n = 0; n < index.nodes.size(); ++n) {
        if (!v->isDisplayed(n) || index.nodes[n].isEmpty()) continue;
        TopLoc_Location loc;
        const auto& mesh = BRep_Tool::Triangulation(TopoDS::Face(doc->nodes[n].shape),loc);
        check(!mesh.IsNull() && loc.IsIdentity(), "display-mesh");
        for (const auto& face : index.nodes[n]) {
            if (face.features.isEmpty()) continue;
            check(face.begin >= 0 && face.end <= mesh->NbTriangles(), "face-range");
            double area = 0.;
            gp_Pnt center;
            for (int t = face.begin; t < face.end; ++t) {
                int ia, ib, ic;
                mesh->Triangle(t+1).Get(ia,ib,ic);
                const auto a = mesh->Node(ia).XYZ(), b = mesh->Node(ib).XYZ(), c = mesh->Node(ic).XYZ();
                const double weight = std::abs((b-a).Crossed(c-a).Dot(axis));
                if (weight > area) {
                    area = weight;
                    center = gp_Pnt((a+b+c)/3.);
                }
            }
            if (area <= 0.) continue;
            for (const auto& f : face.features) {
                auto& list = best[f.kind];
                switch (f.kind) {
                case Kind::Cone:
                case Kind::Sphere:
                case Kind::Torus:
                case Kind::Cylinder:
                case Kind::Plane: offer(list,{area,center,&f,n}); break;
                case Kind::Vertex: offer(list,{area,f.a,&f,n}); break;
                case Kind::Line: {
                    const auto span = (f.a.XYZ()-f.b.XYZ()).Crossed(axis).SquareModulus();
                    offer(list,{span,gp_Pnt((f.a.XYZ()+f.b.XYZ())/2.),&f,n});
                    break;
                }
                case Kind::Circle: {
                    const gp_Vec x(f.x), y = gp_Vec(f.axis).Crossed(x);
                    const double span = f.radius * std::min(std::numbers::pi, f.last - f.first);
                    for (double fraction : {.5, .25, .75, .125, .875}) {
                        const auto t = f.first + fraction * (f.last - f.first);
                        const auto p = f.a.Translated(f.radius * (std::cos(t)*x + std::sin(t)*y));
                        offer(list,{span,p,&f,n});
                        if (extended) offer(fullCircle(f) ? full : trimmed,{span,p,&f,n});
                    }
                    if (extended) proposeExtrema(f,[&](const gp_Pnt& p){ offer(extrema,{span,p,&f,n}); });
                    break;
                }
                }
            }
        }
    }
    const auto ordered = [](Heap& list) {
        Candidates points;
        while (!list.empty()) {
            points.append(list.top());
            list.pop();
        }
        std::reverse(points.begin(),points.end());
        return points;
    };
    Targets result;
    for (auto it = best.begin(); it != best.end(); ++it) result.byKind[it.key()] = ordered(it.value());
    result.full = ordered(full);
    result.trimmed = ordered(trimmed);
    result.extrema = ordered(extrema);
    return result;
}

// The dock can resize between modes. Reproject the actual model-space
// position immediately before each press, outside the timed part.
bool useful(Viewport* v, const gp_Pnt& point, QSet<QPoint>& seen) {
    const auto p = v->project(point);
    if (!v->rect().contains(p.toPoint()) || v->navigationLayout().contains(p)
        || seen.contains(p.toPoint())) return false;
    seen.insert(p.toPoint());
    return true;
}

struct Timing { double ui, frame, fromStartUi, fromStartFrame; };

// Register only after input processing. This clock stops at OCCT's first
// subsequent redraw, not at physical display scanout or a synthetic repaint.
double nextFrame(Viewport* v, const QElapsedTimer& timer) {
    QEventLoop loop;
    qint64 frame = -1;
    QObject::connect(v,&Viewport::frameDrawn,&loop,[&] {
        frame = timer.nsecsElapsed();
        loop.quit();
    },Qt::SingleShotConnection);
    QTimer::singleShot(5000,&loop,[&] { loop.exit(1); });
    loop.exec();
    check(frame > 0, "missing-frame");
    return ms(frame);
}

void resetInputs(Viewport* v, MeasurePanel* panel) {
    if (!panel->escape()) return;
    QElapsedTimer timer;
    timer.start();
    nextFrame(v,timer); // Don't coalesce a reset with the next timed click.
    check(!panel->result().ok() && !panel->first().valid() && !panel->second().valid(), "stale-input");
}

// Dispatch real press/release events without QtTest's artificial mouse delay.
Timing click(Viewport* v, MeasurePanel* panel, const gp_Pnt& target, QElapsedTimer& sequence) {
    const bool hadInput = panel->first().valid();
    const auto point = v->project(target);
    const auto global = v->mapToGlobal(point);
    QMouseEvent press(QEvent::MouseButtonPress,point,global,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease,point,global,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    QElapsedTimer timer;
    if (!hadInput) sequence.start();
    const double offset = hadInput ? ms(sequence.nsecsElapsed()) : 0.;
    timer.start();
    QApplication::sendEvent(v,&press);
    QApplication::sendEvent(v,&release);
    const double ui = ms(timer.nsecsElapsed());
    const bool accepted = panel->result().ok() || (!hadInput && panel->first().valid());
    const double frame = accepted ? nextFrame(v,timer) : -1.;
    return {ui,frame,offset+ui,offset+frame};
}

const Feature& source(const Document& doc, const Entity& e) {
    check(sldprt::owns(doc,e), "unbound-input");
    return doc.sldprt->index->nodes.at(e.node).at(e.sldFace).features.at(e.sldFeature);
}

double toSegment(const gp_Pnt& p, const Feature& line) {
    const gp_Vec d(line.a,line.b);
    const auto t = gp_Vec(line.a,p).Dot(d) / d.SquareMagnitude();
    return p.Distance(line.a.Translated(d*std::clamp(t,0.,1.)));
}

double segmentDistance(const Feature& a, const Feature& b) {
    // A minimum on the parameter square is at its boundary or at the
    // common perpendicular if both feet are on the bounded lines.
    double result = std::min({toSegment(a.a,b),toSegment(a.b,b),toSegment(b.a,a),toSegment(b.b,a)});
    const gp_Vec u(a.a,a.b), v(b.a,b.b), w(a.a,b.a), n = u.Crossed(v);
    if (n.SquareMagnitude() > 0.) {
        const double s = w.Crossed(v).Dot(n) / n.SquareMagnitude();
        const double t = w.Crossed(u).Dot(n) / n.SquareMagnitude();
        if (0. <= s && s <= 1. && 0. <= t && t <= 1.)
            result = std::min(result,a.a.Translated(u*s).Distance(b.a.Translated(v*t)));
    }
    return result;
}

gp_Pnt extremum(const Feature& f, const Entity& e) {
    const double t = e.parameter;
    check(e.snap == SnapKind::Extremum && t >= f.first - 1.e-10 && t <= f.last + 1.e-10,
          "extremum-outside-trim");
    const gp_Vec y(f.axis.Crossed(f.x)), x = y.Crossed(gp_Vec(f.axis));
    const auto point = [&](double u) { return f.a.Translated(f.radius*(std::cos(u)*x + std::sin(u)*y)); };
    const auto p = point(t);
    check(fullCircle(f) || (p.Distance(point(f.first)) > 1.e-7 && p.Distance(point(f.last)) > 1.e-7),
          "trim-endpoint-as-extremum");
    const auto tangent = f.radius*(std::cos(t)*y - std::sin(t)*x);
    for (int i = 1; i <= 3; ++i)
        if (f.radius*std::hypot(x.Coord(i),y.Coord(i)) > 1.e-7 && std::abs(tangent.Coord(i)) < 1.e-7)
            return p;
    throw Failure{"not-stationary"};
}

// Recompute independently from the actual bound source parameters, never
// from the exposed TopoDS shape or the renderer. All comparisons precede rounding.
double expected(Mode mode, const Feature& a, const Feature& b) {
    switch (mode) {
    case Mode::ArcLength: return a.radius*(a.last-a.first);
    case Mode::SurfaceInfo:
        if (a.kind == Kind::Cone) return std::abs(a.semiAngle)*180./std::numbers::pi;
        return a.kind == Kind::Torus ? a.minorRadius : a.radius;
    case Mode::AxisDistance: {
        const gp_Vec offset(a.a,b.a), u(a.axis), v(b.axis), normal = u.Crossed(v);
        return normal.Magnitude() <= 1.e-12 ? (offset-u*offset.Dot(u)).Magnitude()
                                            : std::abs(offset.Dot(normal.Normalized()));
    }
    case Mode::Minimum: return segmentDistance(a,b);
    case Mode::Diameter: return a.radius * 2.;
    case Mode::EdgeLength: return a.a.Distance(a.b);
    case Mode::CenterDistance:
    case Mode::VertexDistance: return a.a.Distance(b.a);
    case Mode::PointLine: {
        const gp_Vec line(b.a,b.b);
        return line.Crossed(gp_Vec(b.a,a.a)).Magnitude() / line.Magnitude();
    }
    case Mode::PointPlane:
    case Mode::PlaneDistance: return std::abs(gp_Vec(b.a,a.a).Dot(gp_Vec(b.axis)));
    case Mode::PlaneAngle:
        return std::atan2(gp_Vec(a.axis).Crossed(gp_Vec(b.axis)).Magnitude(),
                          std::abs(a.axis.Dot(b.axis))) * 180. / std::numbers::pi;
    default: throw Failure{"unexpected-mode"};
    }
}

enum class Filter { Any, Full, Trimmed, Extreme };
namespace reference = sldtest::reference;
struct Scenario : reference::Target {
    constexpr Scenario(reference::Target target, Filter f = Filter::Any) : Target(target), filter(f) {}
    constexpr Scenario(const char* name, Mode mode, Kind first, Kind last, Filter f = Filter::Any)
        : Target{name,mode,first,last}, filter(f) {}
    Filter filter = Filter::Any;

    bool accepts(const Feature& f, Kind kind) const {
        return f.kind == kind && (filter != Filter::Full || fullCircle(f)) &&
               (filter != Filter::Trimmed || !fullCircle(f));
    }
    Candidates candidates(const Targets& pool, Kind kind) const {
        if (filter == Filter::Full) return pool.full;
        if (filter == Filter::Trimmed) return pool.trimmed;
        if (filter == Filter::Extreme) return pool.extrema;
        return pool.byKind.value(kind);
    }
};

constexpr Scenario extendedCases[] = {
    {"cylinderInfo",Mode::SurfaceInfo,Kind::Cylinder,Kind::Cylinder},
    {"coneInfo",Mode::SurfaceInfo,Kind::Cone,Kind::Cone},
    {"sphereInfo",Mode::SurfaceInfo,Kind::Sphere,Kind::Sphere},
    {"torusInfo",Mode::SurfaceInfo,Kind::Torus,Kind::Torus},
    {"sphereDiameter",Mode::Diameter,Kind::Sphere,Kind::Sphere},
    reference::axis,
    {reference::arc,Filter::Trimmed},
    {"circleLength",Mode::ArcLength,Kind::Circle,Kind::Circle,Filter::Full},
    reference::minimum,
    {"extremumDistance",Mode::VertexDistance,Kind::Circle,Kind::Circle,Filter::Extreme}
};

bool eligiblePair(const Scenario& test, const Feature& a, const Feature& b) {
    if (test.mode == Mode::PlaneDistance && !a.axis.IsParallel(b.axis,1.e-10)) return false;
    return test.filter == Filter::Extreme || expected(test.mode,a,b) > 1.e-7;
}

// Only a verified absence in the source may skip a basic scenario.
// The projected shortlist can be truncated, so a miss is not evidence.
const char* unavailable(const Scenario& test, const QMap<Kind,int>& counts, const Targets& pool) {
    if (!counts.value(test.first) || !counts.value(test.last)) return "missing-source-kind";
    if (singleInput(test.mode)) return nullptr;
    if (test.first == test.last && counts.value(test.first) < 2) return "only-one-source";
    const auto unique = [&](Kind kind) {
        QMap<std::pair<int,int>,const Feature*> features;
        for (const auto& c : pool.byKind.value(kind))
            features.insert({c.node,c.feature->source},c.feature);
        return features;
    };
    const auto a = unique(test.first);
    const auto b = test.first == test.last ? a : unique(test.last);
    if (a.size() != counts.value(test.first) || b.size() != counts.value(test.last)) return nullptr;
    for (const auto* first : a)
        for (const auto* last : b)
            if (eligiblePair(test,*first,*last)) return nullptr;
    return "no-compatible-nonzero-pair";
}

// firstMs is the first successful click for the chosen target in this
// scenario. Discovery misses are counted in probeClicks, never timed samples.
QJsonObject stats(const QVector<Timing>& times, double Timing::*field) {
    QVector<double> repeats;
    for (int i = 1; i < times.size(); ++i) repeats.append(times[i].*field);
    std::sort(repeats.begin(),repeats.end());
    return {{"firstMs",times.front().*field}, {"repeatP50Ms",repeats[(repeats.size()-1)/2]},
            {"repeatP95Ms",repeats[int(std::ceil(.95 * repeats.size()))-1]}};
}

// Exercise the already measured inputs in other views, including views where
// the original targets are occluded. Do not repick through a hidden surface.
void verifyViews(Viewport* v, MeasurePanel* panel, Orientation initial) {
    const auto doc = v->document();
    const auto a = panel->first(), b = panel->second();
    const auto original = panel->result();
    const auto label = panel->resultText();
    const bool pair = !singleInput(original.mode);
    const auto equal = [&](const Measurement& m) {
        check(m.ok() && original.mode == m.mode && m.category == original.category &&
              m.generation == doc->generation && std::abs(m.value - original.value) < 1.e-7 &&
              m.a.Distance(original.a) < 1.e-7 && m.b.Distance(original.b) < 1.e-7, "view-value-changed");
        for (int i = 0; i < 3; ++i)
            check(std::abs(m.delta[i] - original.delta[i]) < 1.e-7, "view-components-changed");
    };
    auto restore = qScopeGuard([&] { v->setEdges(false); v->setOrientation(initial); });
    const auto exercise = [&](Orientation pose, bool edges) {
        QSignalSpy frames(v,&Viewport::frameDrawn);
        v->setOrientation(pose);
        v->setEdges(edges);
        if (edges) v->zoom(1.12);
        check(QTest::qWaitFor([&] { return !frames.empty(); },5000), "view-not-rendered");
        const auto actual = v->camera();
        for (int i = 0; i < 3; ++i)
            check(std::abs(frame(pose).eye[i] - actual.eye[i]) < 1.e-7, "camera-not-applied");
        check(v->document() == doc && panel->resultText() == label &&
              sldprt::sameSource(a,panel->first()) && (!pair || sldprt::sameSource(b,panel->second())),
              "view-binding-changed");
        equal(panel->result());
        equal(measure(*doc,original.mode,a,b));
    };
    exercise(initial == Orientation::Front ? Orientation::Left : Orientation::Front, true);
    exercise(initial == Orientation::Top ? Orientation::Back : Orientation::Top, false);
    exercise(initial,false);
    restore.dismiss();
}

bool tryView(Viewport* v, MeasurePanel* panel, const Targets& pool, const Scenario& test,
             int samples, int& probes, int limit, int isolated = -1, const char* view = nullptr,
             bool checkViews = false, Orientation pose = Orientation::Iso) {
    const auto doc = v->document();
    const bool pair = !singleInput(test.mode);
    const bool extreme = test.filter == Filter::Extreme;
    const auto candidatesA = test.candidates(pool,test.first);
    const auto candidatesB = test.candidates(pool,test.last);
    QVector<Timing> starts, finishes;
    QElapsedTimer sequence;
    QSet<QPoint> seen;
    const auto validate = [&] {
        const auto& m = panel->result();
        const auto category = test.mode == Mode::Minimum ? "brep" : "analytic";
        check(m.ok() && m.mode == test.mode && m.category == category
              && m.generation == doc->generation && !panel->resultText().isEmpty(), "missing-exact-result");
        const auto& a = source(*doc,panel->first());
        const auto& b = pair ? source(*doc,panel->second()) : a;
        check(test.accepts(a,test.first) && test.accepts(b,test.last), "source-kind-mismatch");
        double reference;
        if (extreme) {
            const auto p = extremum(a,panel->first()), q = extremum(b,panel->second());
            check(m.a.Distance(p) < 1.e-7 && m.b.Distance(q) < 1.e-7, "extremum-witness-mismatch");
            reference = p.Distance(q);
        } else {
            reference = expected(test.mode,a,b);
        }
        check(std::abs(reference - m.value) < 1.e-7, "source-value-mismatch");
        if (pair) {
            auto reversed = m;
            check(reversed.swapInputs() && reversed.value == m.value, "swap-value-changed");
            for (int i = 0; i < 3; ++i) {
                const auto component = m.b.Coord(i+1) - m.a.Coord(i+1);
                check(std::abs(component - m.delta[i]) < 1.e-7 &&
                      std::abs(component + reversed.delta[i]) < 1.e-7, "component-mismatch");
            }
            if (!m.angular())
                check(std::abs(std::hypot(m.delta[0],m.delta[1],m.delta[2]) - reference) < 1.e-7,
                      "component-length-mismatch");
            if (test.mode == Mode::CenterDistance || (test.mode == Mode::VertexDistance && !extreme))
                check(m.a.Distance(a.a) < 1.e-7 && m.b.Distance(b.a) < 1.e-7, "source-point-mismatch");
        }
        if (test.mode == Mode::ArcLength)
            check(std::abs(a.radius-m.radius) < 1.e-7 && std::abs((a.last-a.first)*180./std::numbers::pi-m.sweep) < 1.e-7,
                  "source-arc-mismatch");
        if (test.mode == Mode::SurfaceInfo) {
            const bool angle = a.kind == Kind::Cone;
            check(m.angular() == angle && std::abs((angle ? m.semiAngle : m.radius)-reference) < 1.e-7,
                  "source-surface-mismatch");
            if (a.kind == Kind::Torus)
                check(std::abs(a.radius-m.majorRadius) < 1.e-7, "source-major-radius-mismatch");
        }
        if (test.mode == Mode::Minimum)
            check(toSegment(m.a,a) < 1.e-7 && toSegment(m.b,b) < 1.e-7 &&
                  std::abs(m.a.Distance(m.b)-reference) < 1.e-7, "segment-witness-mismatch");
        if (test.mode == Mode::AxisDistance)
            check(gp_Vec(a.a,m.a).Crossed(gp_Vec(a.axis)).Magnitude() < 1.e-7 &&
                  gp_Vec(b.a,m.b).Crossed(gp_Vec(b.axis)).Magnitude() < 1.e-7 &&
                  std::abs(m.a.Distance(m.b)-reference) < 1.e-7, "axis-witness-mismatch");
        if (test.mode == Mode::Diameter)
            check(std::abs(a.radius-m.radius) < 1.e-7, "source-radius-mismatch");
        if (test.mode == Mode::CenterDistance)
            check(std::abs(2.*a.radius-m.diameterA) < 1.e-7 &&
                  std::abs(2.*b.radius-m.diameterB) < 1.e-7, "source-diameters-mismatch");
        check(finishes.back().frame >= finishes.back().ui &&
              (!pair || starts.back().frame >= starts.back().ui), "missing-frame");
    };
    for (const auto& a : candidatesA) {
        if (probes >= limit) break;
        if (isolated >= 0 && a.node != isolated) continue;
        resetInputs(v,panel);
        if (!useful(v,a.point,seen)) continue;
        int firstProbe = ++probes;
        auto first = click(v,panel,a.point,sequence);
        if (!panel->first().valid()) continue;
        const auto selected = panel->first();
        const auto& picked = source(*doc,selected);
        if (!test.accepts(picked,test.first)) continue;
        gp_Pnt secondPoint;
        if (pair) {
            QSet<QPoint> tried;
            const int pairLimit = view ? std::min(limit,probes+12) : limit;
            for (const auto& b : candidatesB) {
                if (probes >= pairLimit) break;
                if (!eligiblePair(test,picked,*b.feature)) continue;
                if (!useful(v,b.point,tried)) continue;
                ++probes;
                const auto last = click(v,panel,b.point,sequence);
                check(sldprt::sameSource(selected,panel->first()), "first-input-changed");
                if (!panel->result().ok()) {
                    // A miss or rejected B must leave A in place for retry.
                    check(!panel->second().valid(), "invalid-second-input");
                    continue;
                }
                if (!test.accepts(source(*doc,panel->second()),test.last) || panel->result().value <= 1.e-7) {
                    // A different valid snap (e.g. a midpoint) completed the
                    // measurement. A later click would start a new A.
                    if (probes >= pairLimit) break;
                    resetInputs(v,panel);
                    firstProbe = ++probes;
                    first = click(v,panel,a.point,sequence);
                    check(!panel->result().ok() && sldprt::sameSource(selected,panel->first()),
                          "first-input-changed");
                    continue;
                }
                secondPoint = b.point;
                starts.append(first);
                finishes.append(last);
                break;
            }
            if (finishes.isEmpty()) continue;
        } else {
            finishes.append(first);
        }
        validate();
        const double firstValue = panel->result().value;
        const auto second = panel->second();
        // A pair may take multiple probes to find B. Re-click a clean pair
        // for the end-to-end clock so failed probes never inflate it.
        const bool retryPair = view && pair && probes != firstProbe + 1;
        if (retryPair) {
            starts.clear();
            finishes.clear();
        }
        for (int i = retryPair ? 0 : 1; i < samples; ++i) {
            resetInputs(v,panel);
            if (pair) {
                starts.append(click(v,panel,a.point,sequence));
                check(panel->first().valid() && !panel->result().ok(), "missing-first-input");
            }
            finishes.append(click(v,panel,pair ? secondPoint : a.point,sequence));
            validate();
            check(sldprt::sameSource(selected,panel->first()) &&
                  (!pair || sldprt::sameSource(second,panel->second())), "repeat-source-mismatch");
            check(std::abs(firstValue-panel->result().value) < 1.e-7, "repeat-value-mismatch");
        }
        if (checkViews) {
            verifyViews(v,panel,pose);
            report({{"event","viewCheck"},{"mode",test.name},{"frames",3}});
        }
        QJsonObject row{{"event","measure"},{"mode",test.name},{"samples",samples},{"probeClicks",probes},
                        {"result",stats(finishes,&Timing::ui)},{"resultFrame",stats(finishes,&Timing::frame)}};
        if (isolated >= 0) row["view"] = "isolated";
        if (view) {
            row["view"] = view;
            row["startToResult"] = stats(finishes,&Timing::fromStartUi);
            row["startToResultFrame"] = stats(finishes,&Timing::fromStartFrame);
            // Equal sample counts per scenario permit pooled percentiles
            // across modes and processes. No coordinates or model IDs.
            QJsonArray repeats;
            for (int i = 1; i < finishes.size(); ++i) {
                const auto& t = finishes[i];
                repeats.append(QJsonObject{{"resultMs",t.ui},{"frameMs",t.frame},
                    {"startToResultMs",t.fromStartUi},{"startToFrameMs",t.fromStartFrame}});
            }
            row["repeats"] = repeats;
        }
        if (pair) {
            row["firstInput"] = stats(starts,&Timing::ui);
            row["firstInputFrame"] = stats(starts,&Timing::frame);
        }
        report(row);
        return true;
    }
    return false;
}

void run(MainWindow& w, MeasurePanel* panel, const Targets& pool, const Scenario& test,
         int samples, bool extended, bool available, bool checkViews, QJsonArray* sheet) {
    auto* v = w.viewport();
    auto* modes = w.findChild<QComboBox*>("measureMode");
    check(modes && modes->isEnabled() && modes->findData(int(test.mode)) >= 0, "mode-disabled");
    modes->setCurrentIndex(modes->findData(int(test.mode)));
    panel->escape();
    if (test.filter == Filter::Extreme) {
        auto* snap = w.findChild<QComboBox*>("measureSnap");
        check(snap && snap->isEnabled() && snap->findData(int(SnapKind::Extremum)) >= 0, "extremum-disabled");
        snap->setCurrentIndex(snap->findData(int(SnapKind::Extremum)));
        check(panel->pointSource() == SnapKind::Extremum, "extremum-inactive");
    }
    QTest::qWait(40);
    const auto candidates = test.candidates(pool,test.first);
    check(available || !candidates.isEmpty(), "no-indexed-target");
    const bool canIsolate = extended && singleInput(test.mode);
    int probes = 0;
    if (available) {
        const auto save = [&] {
            if (sheet) sheet->append(reference::row(*v->document(),test,panel->first(),panel->second()));
        };
        // Change viewpoint, never visibility. Each orientation has its own
        // bounded budget and projected ranking, including edge-on faces.
        if (tryView(v,panel,pool,test,samples,probes,48,-1,"iso",checkViews)) return save();
        const auto restore = qScopeGuard([&] {
            panel->escape();
            v->setOrientation(Orientation::Iso);
            QTest::qWait(60);
        });
        constexpr struct { Orientation pose; const char* name; } views[] = {
            {Orientation::Front,"front"}, {Orientation::Back,"back"}, {Orientation::Left,"left"},
            {Orientation::Right,"right"}, {Orientation::Top,"top"}, {Orientation::Bottom,"bottom"}
        };
        for (const auto& [pose,name] : views) {
            resetInputs(v,panel);
            v->setOrientation(pose);
            QTest::qWait(40);
            if (tryView(v,panel,targets(v,checkViews),test,samples,probes,probes+24,-1,name,checkViews,pose)) return save();
        }
    } else if (tryView(v,panel,pool,test,samples,probes,canIsolate ? 24 : 192)) return;
    if (canIsolate) {
        // Some small curved faces are buried in an assembly. Isolate the
        // candidate body, then fit and retry actual clicks. Report this
        // separately and restore the full-model view before the next test.
        QSet<int> original, all, attempted;
        for (int i = 0; i < v->document()->nodes.size(); ++i) {
            all.insert(i);
            if (!v->isDisplayed(i)) original.insert(i);
        }
        const auto restore = qScopeGuard([&] {
            panel->escape();
            v->applyDisplay(original,{});
            v->setOrientation(Orientation::Iso);
            QTest::qWait(60);
        });
        for (const auto& candidate : candidates) {
            if (attempted.size() >= 4 || probes >= 192) break;
            if (attempted.contains(candidate.node)) continue;
            attempted.insert(candidate.node);
            resetInputs(v,panel);
            all.remove(candidate.node);
            v->applyDisplay(all,{});
            all.insert(candidate.node);
            for (auto orientation : {Orientation::Iso,Orientation::Front,Orientation::Back,Orientation::Left,
                                     Orientation::Right,Orientation::Top,Orientation::Bottom}) {
                if (probes >= 192) break;
                resetInputs(v,panel);
                v->setOrientation(orientation);
                v->focusNodes({candidate.node});
                QTest::qWait(40);
                if (tryView(v,panel,pool,test,samples,probes,std::min(probes+6,192),candidate.node)) return;
            }
        }
    }
    report({{"event","miss"},{"mode",test.name},{"probeClicks",probes}});
    throw Failure{"no-visible-target"};
}
} // namespace

int main(int argc, char** argv) {
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc,argv);
    app.setQuitOnLastWindowClosed(false);
    Message::DefaultMessenger()->ChangePrinters().Clear();
    try {
        auto args = app.arguments();
        const bool extended = args.removeAll("--extended") > 0;
        const bool available = args.removeAll("--available") > 0;
        check(!(available && extended), "incompatible-scenario-flags");
        const bool checkViews = args.removeAll("--verify-views") > 0;
        check(!checkViews || available, "verify-views-needs-available");
        const bool verifySource = args.removeAll("--verify-source") > 0;
        QString sheetPath;
        QJsonArray sheet;
        if (const auto i = args.indexOf("--reference-template"); i >= 0) {
            sheetPath = args.value(i+1);
            check(available && !sheetPath.isEmpty() && !QFileInfo::exists(sheetPath),
                  "reference-template-needs-available-and-new-file");
            args.remove(i,2);
        }
        int samples = 7;
        if (const auto i = args.indexOf("--samples"); i >= 0) {
            samples = args.value(i+1).toInt();
            check(samples >= 2 && samples <= 100, "samples-range");
            args.remove(i,2);
        }
        check(args.size() == 3 && args[1] == "--model" && QFileInfo(args[2]).isFile()
              && QFileInfo(args[2]).suffix().toLower() == "sldprt", "model-argument");
        MainWindow window;
        window.show();
        check(QTest::qWaitForWindowExposed(&window) &&
              QTest::qWaitFor([&] { return window.viewport()->ready(); }), "native-viewport");
        const auto preview = open(window,args[2],verifySource);
        auto* button = window.findChild<QToolButton*>("measureButton");
        auto* panel = window.findChild<MeasurePanel*>();
        check(button && panel && button->isEnabled(), "measurement-disabled");
        button->click();
        check(QTest::qWaitFor([&] { return panel->active(); }), "measurement-inactive");
        QTest::qWait(100);
        const auto published = window.viewport()->document();
        QMap<Kind,int> counts;
        if (extended || available || verifySource) counts = reportIndex(*published->sldprt);
        const auto pool = targets(window.viewport(),extended || checkViews);
        int measured = 0, skipped = 0, failed = 0;
        const auto scenario = [&](const Scenario& test, bool extra) {
            try {
                if (available) {
                    if (const char* reason = unavailable(test,counts,pool)) {
                        ++skipped;
                        report({{"event","unavailable"},{"mode",test.name},{"reason",reason}});
                        return;
                    }
                }
                run(window,panel,pool,test,samples,extra,available,checkViews,sheetPath.isEmpty() ? nullptr : &sheet);
                ++measured;
            } catch (const Failure& failure) {
                ++failed;
                report({{"event","failed"},{"mode",test.name},{"reason",failure.reason}});
            } catch (...) {
                ++failed;
                report({{"event","failed"},{"mode",test.name},{"reason","exception"}});
            }
        };
        for (const auto& test : reference::basic) scenario(test,false);
        if (extended) for (const auto& test : extendedCases) scenario(test,true);
        if (checkViews) {
            for (const auto& test : extendedCases)
                if (test.mode == Mode::Minimum || test.mode == Mode::AxisDistance || test.filter == Filter::Trimmed)
                    scenario(test,true);
        }
        window.close();
        if (verifySource)
            std::async(std::launch::async,verifyIndexSource,args[2],preview,published).get();
        if (available)
            report({{"event","summary"},{"measured",measured},{"unavailable",skipped},{"failed",failed}});
        check(measured > 0, "no-measured-scenarios");
        if (!sheetPath.isEmpty() && !failed) {
            check(sheet.size() == measured, "missing-reference-rows");
            reference::write(sheetPath,reference::sheet(*published,sheet));
        }
        return failed ? 1 : 0;
    } catch (const Failure& failure) {
        report({{"event","failed"},{"reason",failure.reason}});
    } catch (const sldprt::Failure& error) {
        report({{"event","failed"},{"reason",error.code == ImportError::ResourceLimit
                ? "source-resource-limit" : "source-verification-error"}});
    } catch (...) {
        report({{"event","failed"},{"reason","exception"}});
    }
    return 1;
}
