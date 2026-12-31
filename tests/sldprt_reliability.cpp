// Serial cross-document regression. Only anonymous counts and status reach stdout.
#include "cad/Import.h"
#include "cad/Measure.h"
#include "cad/SldprtImport.h"
#include "cad/SldprtIndex.h"
#include "core/ImportPolicy.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

#include <cmath>
#include <iostream>
#include <type_traits>
#include <utility>

namespace {
using namespace rcv;
using sldprt::Kind;

struct Failure { const char* reason; };
void check(bool ok, const char* reason) {
    if (!ok) throw Failure{reason};
}

// Process-local comparison in saved node/face order. Never serialize a path,
// fingerprint, coordinate, measurement, object address or padding byte.
struct Snapshot {
    QCryptographicHash hash{QCryptographicHash::Sha256};
    template<class... T> void add(const T&... values) {
        static_assert(((std::is_arithmetic_v<T> || std::is_enum_v<T>) && ...));
        (hash.addData(QByteArrayView(reinterpret_cast<const char*>(&values), sizeof(T))), ...);
    }
    void display(const Document& doc) {
        const auto& info = *doc.sldprt;
        const auto& s = info.stats;
        add(info.version, info.source.modelVersion, info.source.storage, doc.complete,
            doc.canMeasure(), doc.partialMeasurement, doc.displayTriangleCount, doc.nodes.size(),
            s.faces, s.emptyFaces, s.emptyBodies, s.omittedFaces, s.omittedTriangles);
        // Check display identity even for faces with no measurable feature.
        // The index discards this table once a document is published.
        for (const auto& body : info.saved) {
            add(body.id, body.node, body.faces.size());
            int end = 0, past = 0;
            for (const auto& face : body.faces) {
                check(face.begin == end && face.end >= end && face.firstTriangle == past &&
                      face.pastTriangle >= past && face.empty == (face.pastTriangle == past),
                      "display-face-range");
                end = face.end;
                past = face.pastTriangle;
                add(face.id, face.kind, face.legacyTag, face.legacyGroup, end, past);
            }
        }
        for (const auto& body : doc.nodes) {
            add(body.geometryOmitted, body.displayTriangleCount);
            for (int i = 0; i < 3; ++i) add(body.bounds.min[i], body.bounds.max[i]);
        }
    }
    void feature(const sldprt::Feature& f) {
        add(f.kind, f.source, f.radius, f.first, f.last, f.semiAngle, f.minorRadius);
        for (int i = 1; i <= 3; ++i) add(f.a.Coord(i), f.b.Coord(i), f.axis.Coord(i), f.x.Coord(i));
    }
};

struct Pick {
    Entity entity;
    MeasureMode mode = MeasureMode::EdgeLength;
    void reject(const Document& doc) const {
        check(!sldprt::owns(doc, entity) && !measure(doc, mode, entity).ok(), "foreign-selection");
    }
};

struct Baseline {
    QByteArray source, snapshot;
    Pick previous;
};

struct Counts {
    int matches = 0, exact = 0, preview = 0, wrongSource = 0, stale = 0, foreign = 0;
    qint64 measurements = 0;
};

ImportResult indexPart(const QString& path, const Document& display) {
    ImportPolicy policy(systemMemory, systemPressure, [] { return false; }, [](QString) {});
    auto result = indexSldprt(path, display, policy);
    check(result.code != ImportError::ResourceLimit, "index-resource-limit");
    check(!result.cancelled, "index-cancelled");
    return result;
}

void checkDisplay(const Document& doc, quint64 generation) {
    check(doc.sldprt && doc.sourceFormat == "SLDPRT" && doc.sourceUnit == "m" && doc.internalUnit == "mm"
          && doc.generation == generation && doc.nodes.size() > 1 && doc.displayTriangleCount > 0
          && doc.meshOnly() && !doc.solids && !doc.sldprt->index && !doc.partialMeasurement
          && doc.canMeasure() == doc.complete, "display");
    const auto& source = doc.sldprt->source;
    check(source.version == doc.sldprt->version && !source.digest.isEmpty()
          && sldprt::layoutFor(source.storage, source.modelVersion, source.version), "layout");
    const Entity mesh{generation, 1, doc.nodes.at(1).shape};
    const auto box = measure(doc, MeasureMode::Bounds);
    check(!measure(doc, MeasureMode::Minimum, mesh, mesh).ok() && !measure(doc, MeasureMode::Diameter, mesh).ok()
          && box.ok() == doc.complete && (!box.ok() || box.category == "mesh_approx"), "mesh-permission");
}

// Check every feature and exercise one live pick per available kind per body.
// Single-input measurements also give replayable positive controls for later
// negative tests, with a shape and binding issued by the public entity path.
Pick checkFeatures(const Document& doc, Snapshot& snapshot, Counts& counts) {
    const auto& info = *doc.sldprt;
    const auto& nodes = info.index->nodes;
    check(nodes.size() == doc.nodes.size() && info.saved.isEmpty(), "index-structure");
    snapshot.add(doc.canMeasure(), doc.partialMeasurement, info.measurableFaces);
    Pick witness;
    int measuredFaces = 0;
    for (int i = 0; i < nodes.size(); ++i) {
        QSet<Kind> tested;
        const auto& faces = nodes[i];
        snapshot.add(faces.size());
        for (int j = 0; j < faces.size(); ++j) {
            const auto& face = faces[j];
            snapshot.add(face.begin, face.end, face.features.size());
            if (!face.features.isEmpty()) ++measuredFaces;
            for (int k = 0; k < face.features.size(); ++k) {
                const auto& f = face.features[k];
                check(f.source > 0 && face.begin >= 0 && face.end > face.begin
                      && face.end <= doc.nodes[i].displayTriangleCount, "feature-range");
                snapshot.feature(f);
                if (tested.contains(f.kind)) continue;
                tested.insert(f.kind);
                const auto e = sldprt::entity(doc, i, j, k, SnapKind::Original);
                check(e.valid() && sldprt::owns(doc, e), "pick");
                MeasureMode mode;
                switch (f.kind) {
                case Kind::Vertex: case Kind::Plane: continue;
                case Kind::Line: mode = MeasureMode::EdgeLength; break;
                case Kind::Circle: case Kind::Sphere: case Kind::Cylinder: mode = MeasureMode::Diameter; break;
                case Kind::Cone: case Kind::Torus: mode = MeasureMode::SurfaceInfo; break;
                }
                const auto m = measure(doc, mode, e);
                check(m.ok() && m.category == "analytic" && m.generation == doc.generation
                      && std::isfinite(m.value) && m.value > 0., "measurement");
                snapshot.add(mode, m.value, m.majorRadius);
                ++counts.measurements;
                if (!witness.entity.valid()) witness = {e, mode};
            }
        }
    }
    check(witness.entity.valid() && measuredFaces == info.measurableFaces, "no-positive-control");
    return witness;
}

void print(const QJsonObject& object) {
    std::cout << QJsonDocument(object).toJson(QJsonDocument::Compact).constData() << std::endl;
}

QJsonObject testPart(SessionImporter& importer, const QString& path, quint64 generation, int position,
                     const QString& expect, const QString& version, QVector<Baseline>& history, Counts& counts) {
    const auto preview = importer(path, generation).document;
    check(bool(preview), "open");
    checkDisplay(*preview, generation);
    const auto& source = preview->sldprt->source;
    check(version.isEmpty() || QString::number(source.version) == version, "unexpected-version");
    const bool exact = source.canIndex();
    check(expect.isEmpty() || expect == (exact ? "exact" : "preview"), "unexpected-permission");
    auto& base = history[position];
    if (generation == 1) {
        for (int n = 0; n < position; ++n) check(history[n].source != source.digest, "duplicate-source");
        base.source = source.digest;
    }
    check(source.digest == base.source, "source-changed");
    Snapshot snapshot;
    snapshot.display(*preview);
    const auto before = counts.measurements;
    const auto indexed = indexPart(path, *preview);
    Pick witness;
    if (exact) {
        const auto& doc = indexed.document;
        check(doc && indexed.code == ImportError::None && doc->hasSldprtIndex() && doc->canMeasure()
              && doc->sldprt->source.digest == source.digest && doc->generation == generation
              && doc->partialMeasurement == !doc->complete && doc->complete == preview->complete, "index");
        witness = checkFeatures(*doc, snapshot, counts);
        // Keep size, time, display records and file contents unchanged. A
        // failed open or budget refusal cannot satisfy this negative control.
        Document mismatched = *preview;
        mismatched.sldprt->source.digest[0] ^= 1;
        const auto rejected = indexPart(path, mismatched);
        check(!rejected.document && rejected.code == ImportError::InvalidInput, "wrong-source-index");
        ++counts.wrongSource;
        ++counts.exact;
    } else {
        check(!indexed.document && indexed.code == ImportError::InvalidInput && preview->sldprt->saved.isEmpty()
              && !sldprt::entity(*preview, 1, 0, 0, SnapKind::Original).valid(), "preview-index");
        ++counts.preview;
    }
    const auto& current = exact ? *indexed.document : *preview;
    // Every model deliberately shares the round's generation number. Older
    // selections from other models must fail even when that number matches.
    for (int n = 0; n < position; ++n) {
        const auto& pick = history[n].previous;
        if (!pick.entity.valid()) continue;
        check(pick.entity.generation == generation, "cross-generation-control");
        pick.reject(current);
        ++counts.foreign;
    }
    if (generation == 1) {
        base.snapshot = snapshot.hash.result();
    } else {
        check(base.snapshot == snapshot.hash.result(), "inconsistent-reload");
        if (exact) {
            check(base.previous.entity.valid() && base.previous.entity.generation + 1 == generation, "stale-control");
            base.previous.reject(current);
            ++counts.stale;
        }
        ++counts.matches;
    }
    base.previous = std::move(witness);
    return {{"model", position + 1}, {"version", source.version}, {"indexed", exact},
            {"faces", current.sldprt->measurableFaces}, {"measurements", counts.measurements - before}};
}
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCommandLineParser args;
    args.addOption({"model", "Distinct local SLDPRT, repeat in test order", "file"});
    args.addOption({"rounds", "At least two complete passes", "count", "2"});
    args.addOption({"expect", "Comma-separated exact or preview permission per model", "list"});
    args.addOption({"versions", "Comma-separated display versions in input order", "list"});
    args.addHelpOption();
    int round = 0, model = 0;
    try {
        check(args.parse(app.arguments()) && args.positionalArguments().isEmpty(), "arguments");
        if (args.isSet("help")) args.showHelp();
        const auto paths = args.values("model");
        const auto rounds = args.value("rounds").toInt();
        check(paths.size() >= 2 && rounds >= 2 && args.values("rounds").size() <= 1, "model-or-round-count");
        for (const auto& path : paths)
            check(QFileInfo(path).suffix().compare("sldprt", Qt::CaseInsensitive) == 0, "extension");
        const auto list = [&](const QString& name) {
            if (!args.isSet(name)) return QStringList{};
            const auto entries = args.value(name).split(',');
            check(args.values(name).size() == 1 && entries.size() == paths.size() && !entries.contains(""), "list");
            return entries;
        };
        const auto expected = list("expect"), versions = list("versions");
        SessionImporter importer;
        QVector<Baseline> history(paths.size());
        Counts counts;
        for (int r = 0; r < rounds; ++r) {
            round = r + 1;
            QJsonArray rows;
            for (int i = 0; i < paths.size(); ++i) {
                model = i + 1;
                rows.append(testPart(importer, paths[i], round, i, expected.value(i), versions.value(i), history, counts));
            }
            print({{"round", round}, {"results", rows}});
        }
        print({{"ok", true}, {"rounds", rounds}, {"models", paths.size()}, {"consistentReloads", counts.matches},
               {"indexed", counts.exact}, {"previewRejected", counts.preview}, {"measurements", counts.measurements},
               {"wrongSourceRejected", counts.wrongSource}, {"previousGenerationRejected", counts.stale},
               {"sameGenerationOtherSourceRejected", counts.foreign}});
        return 0;
    } catch (const Failure& e) {
        print({{"ok", false}, {"round", round}, {"model", model}, {"reason", e.reason}});
    } catch (...) {
        print({{"ok", false}, {"round", round}, {"model", model}, {"reason", "unexpected-exception"}});
    }
    return 1;
}
