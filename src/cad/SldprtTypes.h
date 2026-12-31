#pragma once

#include "core/ImportResult.h"
#include "cad/SldprtLayout.h"

#include <QByteArray>
#include <QVector>

#include <array>
#include <functional>
#include <memory>
#include <utility>

namespace rcv::sldprt {

struct Failure {
    ImportError code;
    QString message;
};

struct Context {
    std::function<bool()> cancelled;
    std::function<void(QString)> progress;
    std::function<bool(quint64)> fits;

    void check(quint64 extra = 0) const {
        if (cancelled && cancelled()) throw Failure{ImportError::Cancelled, {}};
        if (fits && !fits(extra)) {
            if (cancelled && cancelled()) throw Failure{ImportError::Cancelled, {}};
            throw Failure{ImportError::ResourceLimit, QStringLiteral("内存不足，已停止读取 SLDPRT。")};
        }
    }
    void report(QString stage) const {
        check();
        if (progress) progress(std::move(stage));
    }
};

struct Payload {
    QByteArray display;
    int version = 0;
    int modelVersion = 0;
    Storage storage = Storage::Packed;
    bool canIndex() const {
        const auto* layout = layoutFor(storage, modelVersion, version);
        return layout && layout->supportsIndex;
    }
    QByteArray digest;
    qint64 bytes = 0, modifiedMs = 0;
};

struct Body {
    int ordinal = 0, faces = 0, emptyFaces = 0;
    quint32 displayId = 0; // Saved display directory key, not an XT node index.
    struct SavedFace {
        quint32 id, kind;
        int begin, end; // Range in vertices, including unused strip points.
        int firstTriangle = 0, pastTriangle = 0; // zero-based, excludes degeneracies
        bool empty;
        std::array<double, 3> direction, origin;
        double radius, coneAngle; // last field is the half-angle (rad) for kind 4003
        // DL 6000 has no duplicate surface description. Its face tag is
        // document-wide, whereas id is the native face ID within a body.
        quint32 legacyTag = 0, legacyGroup = 0;
    };
    QVector<SavedFace> records;
    QVector<std::array<double, 3>> vertices; // part coordinates, metres
    QVector<std::array<int, 3>> triangles; // zero based, excluding zero-area slots
    QVector<std::array<float, 3>> normals;
};
using BodySink = std::function<void(Body&&)>;

struct DisplayStats {
    struct FaceIssue {
        int body, face;
        qint64 degenerate, opposed;
    };
    qint64 bodies = 0, faces = 0, emptyBodies = 0, emptyFaces = 0, mixedBodies = 0;
    qint64 strips = 0, vertices = 0, triangles = 0, degenerate = 0, opposed = 0;
    qint64 omittedFaces = 0, omittedTriangles = 0; // DL 6000 local bounds conflicts
    QVector<FaceIssue> examples; // bounded, one-based source indices
};

struct SavedBody {
    quint32 id;
    int node; // -1 for empty bodies
    QVector<Body::SavedFace> faces;
};
struct Index;
struct Info {
    Payload source; // fingerprint and metadata, no display bytes
    QVector<SavedBody> saved;
    std::shared_ptr<const Index> index;
    qint64 indexNs = 0;
    int measurableFaces = 0;
    DisplayStats stats;
    int version = 0;
    QVector<int> emptyOrdinals, partialOrdinals;
    qint64 containerNs = 0, decodeNs = 0, meshNs = 0, verifyNs = 0;
};

} // namespace rcv::sldprt
