#include "cad/SldprtDisplay.h"

#include <QBitArray>
#include <QtEndian>

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace rcv::sldprt {
namespace {

constexpr quint32 maxFaces = 500'000;
constexpr quint32 maxVertices = 15'000'000;
using Point = std::array<double, 3>;
struct Bounds {
    Point low{}, high{};
};

[[noreturn]] void invalid() {
    throw Failure{ImportError::InvalidInput, QStringLiteral("SLDPRT 显示记录的边界、归属或网格数据不一致。")};
}

[[noreturn]] void unsupported() {
    throw Failure{ImportError::UnsupportedGeometry,
                  QStringLiteral("尚未验证此 SLDPRT 显示版本或布局，请另存为自包含 STEP。")};
}

[[noreturn]] void limit() {
    throw Failure{ImportError::ResourceLimit, QStringLiteral("SLDPRT 显示数据超过读取限额。")};
}

// All spans are checked before narrowing or advancing. No searches for
// signatures: class names and object tags can also occur inside payloads.
struct Stream {
    QByteArrayView remaining;

    QByteArrayView take(quint64 bytes) {
        if (bytes > quint64(remaining.size())) invalid();
        const auto result = remaining.first(qsizetype(bytes));
        remaining = remaining.sliced(qsizetype(bytes));
        return result;
    }
    quint16 word() { return qFromLittleEndian<quint16>(take(2).data()); }
    quint32 number() { return qFromLittleEndian<quint32>(take(4).data()); }
    float scalar() { return std::bit_cast<float>(number()); }
    double real() { return std::bit_cast<double>(qFromLittleEndian<quint64>(take(8).data())); }
    void expect(quint32 n) {
        if (number() != n) invalid();
    }
    quint32 flag() {
        const quint32 value = number();
        if (value > 1) invalid();
        return value;
    }
    Point position() {
        Point p;
        for (double& n : p) {
            n = real();
            if (!std::isfinite(n) || std::abs(n) >= 1.e12) invalid();
        }
        return p;
    }
    Bounds bounds() {
        const Point high = position(), low = position();
        for (int i = 0; i < 3; ++i)
            if (low[i] > high[i]) invalid();
        return {low, high};
    }
    // MFC wide string. Only the encoded length is needed; names, textures
    // and external paths are never interpreted or opened.
    void text() {
        if (take(3) != QByteArrayView("\xff\xfe\xff", 3)) invalid();
        quint32 count = quint8(take(1).front());
        if (count == 0xff) {
            count = word();
            if (count == 0xffff) count = number();
        }
        if (count > 65'535) limit();
        take(2ull * count);
    }
    quint32 arraySize(quint32 width, quint32 grow) {
        expect(width);
        expect(grow);
        expect(2);
        return number();
    }
    Stream array(quint32 width, quint32 grow, quint32 count) {
        if (arraySize(width, grow) != count) invalid();
        return {take(quint64(width) * count)};
    }
};

// MFC stores both class definitions and instances in a single sequential
// object table. Class references have the high bit set; large indices use
// the extended tag. Only appearance references can alias earlier objects.
class Archive : public Stream {
    const int version_;
    quint32 next_ = 1;
    QBitArray materials_;
    quint32 visualClass_ = 0;
    quint32 propertyClass_ = 0;

    quint32 instance() {
        if (next_ >= quint32(materials_.size())) limit();
        return next_++;
    }
    quint32 tag() {
        const quint16 ref = word();
        if (ref == 0x7fff) return number();
        if (ref == 0xffff) invalid();
        return (ref & 0x8000) ? 0x80000000u | (ref & 0x7fffu) : ref;
    }
    void visualData() {
        materials_.setBit(instance());
        take(12);
        text();
        text();
        take(48);
        if (flag()) {
            take(104);
            text();
            take(42);
        } else {
            take(20);
        }
        for (int gap : {16, 81, 12, 76}) {
            text();
            take(gap);
        }
        // The newer appearance record has four more counted strings.
        if (version_ == 18000) {
            text();
            take(4);
            text();
            text();
            text();
            take(92);
        }
        text();
        take(8);
        text();
        take(8);
        text();
        take(version_ == 6000 ? 12 : version_ == 11000 ? 20 : 24);
    }
    void visual() {
        const quint32 ref = tag();
        if (version_ == 18000 && !ref) return; // No per-face override.
        if (ref == visualClass_) visualData();
        else if (ref >= next_ || !materials_.testBit(ref)) invalid();
    }

public:
    Bounds part;
    const Layout& layout;

    Archive(QByteArrayView data, const Context& ctx, const Layout& profile)
        : Stream{data}, version_(profile.display), layout(profile) {
        constexpr int maxObjects = maxFaces * 3 + 4 * 65536;
        ctx.check(maxObjects / 8 + 1024);
        materials_.resize(maxObjects);
    }
    quint32 declareClass(QByteArrayView name) {
        if (word() != 0xffff || word() != 1 || word() != name.size() || take(name.size()) != name)
            unsupported();
        return 0x80000000u | instance();
    }
    void object(quint32 type, bool first) {
        if (!first && tag() != type) invalid();
        instance();
    }
    void appearances() {
        if (version_ == 18000) {
            expect(1);
            expect(0xffffffffu);
            visual();
            return;
        }
        expect(2);
        expect(1);
        visual();
        expect(2);
        visual();
    }

    // DL 6000 and 11000 share the scene cube and material reference.
    void sceneDirectoryTail() {
        expect(0);
        expect(2);
        expect(0);
        expect(0);
        expect(0);
        expect(1);
        object(declareClass("moNodeName_c"), true);
        text();
        if (version_ == 6000) take(28);
        else {
            take(16);
            text();
            take(12);
        }
        object(declareClass("pwSceneData_c"), true);
        text();
        text();
        text();
        take(16);
        expect(6);
        take(4);
        for (int n = 0; n < 6; ++n) {
            text();
            text();
            take(n == 5 ? 112 : 20);
        }
        text();
        take(64);
        text();
        take(version_ == 6000 ? 136 : 140);
        visual();
        if (version_ == 11000) {
            take(852);
            expect(0);
            expect(3);
            expect(0);
            return;
        }
        flag();
        take(72);
        for (quint32 n = 1; n < 6; ++n) {
            expect(n);
            flag();
            take(86);
        }
        take(80);
        expect(8);
        flag();
        take(136);
        for (int n = 0; n < 6; ++n) flag();
    }
    // Parse counted font, style and light lists to derive the body class
    // index. Never infer an object offset from a class-name search.
    void environment() {
        if (number() != 1 || number() != 1) unsupported();
        take(24);
        part = bounds();
        take(8);
        if (real() != 1000.)
            throw Failure{ImportError::UnitUnknown, QStringLiteral("无法确认 SLDPRT 显示坐标的尺度，请另存为 STEP。")};
        object(declareClass("uiUserModelEnv_c"), true);
        for (int gap : {168, 104, 80, version_ == 6000 ? 12 : 16}) {
            text();
            take(gap);
        }
        object(declareClass("uiLineFontMgr_c"), true);
        const int fonts = word();
        if (fonts > 4096) limit();
        quint32 fontClass = 0;
        for (int f = 0; f < fonts; ++f) {
            text();
            if (!f) fontClass = declareClass("uiLFConfig_c");
            object(fontClass, !f);
            text();
            take(8);
        }
        if (version_ == 6000) {
            take(178);
            text();
            take(62);
        } else {
            take(version_ == 18000 ? 50 : 42);
            const quint32 styles = number();
            if (styles > 4096) limit();
            for (quint32 f = 0; f < styles; ++f) {
                text();
                take(16);
                text();
                if (flag()) take(72);
                take(64);
                text();
                take(4);
            }
            take(152);
            text();
            if (version_ == 18000) {
                take(416);
                text();
                take(48);
            } else {
                take(66);
            }
        }
        const int lights = word();
        if (lights < 1 || lights > 256) unsupported();
        quint32 directionClass = 0;
        for (int l = 0; l < lights; ++l) {
            if (!l) object(declareClass("moAmbientLight_c"), true);
            else {
                if (l == 1) directionClass = declareClass("moDirectionLight_c");
                object(directionClass, l == 1);
            }
            take(44);
            text();
            text();
            take(l ? 72 : 40);
        }
        visualClass_ = declareClass("moVisualProperties_c");
        visualData();
    }

    quint32 faceOwner(quint32 vertices, Body::SavedFace* record) {
        // Three auxiliary vertex attributes, then optional chart coordinates.
        if (version_ != 18000) {
            const quint32 pairs = arraySize(8, 100);
            if (pairs && pairs != vertices && pairs != 2 * vertices) invalid();
            take(8ull * pairs);
        }
        expect(1);
        for (int n = 0; n < 2; ++n) {
            const quint32 count = arraySize(12, 100);
            if (count && count != vertices) invalid();
            take(12ull * count);
        }
        if (flag()) {
            array(4, 100, vertices);
            array(4, 100, vertices);
        }
        if (version_ == 6000) {
            // The directory key identifies the body. Only the last field
            // of the status record identifies a FACE within that body.
            expect(0);
            appearances();
            const auto tag = number();
            const auto group = number();
            const auto face = faceStatus();
            if (record) {
                record->id = face;
                record->legacyTag = tag;
                record->legacyGroup = group;
            }
            return group;
        }
        if (number() || number() || number()) unsupported();
        const quint32 id = number();
        Stream direction{take(24)};
        const quint32 surface = number();
        if (surface < 4001 || surface > 4010) unsupported();
        Stream parameters{take(64)};
        if (record) {
            record->id = id;
            record->kind = surface;
            for (auto& value : record->direction) value = direction.real();
            for (auto& value : record->origin) value = parameters.real();
            parameters.take(24);
            record->radius = parameters.real();
            record->coneAngle = parameters.real();
        }
        const quint32 edges = number();
        take(8ull * edges);
        take(8);
        flag();
        const quint32 owner = number();
        if (version_ == 18000) {
            expect(0);
            text();
            if (word()) unsupported();
            const auto segments = number();
            take(28ull * segments + 16);
            take(4);
            appearances();
            take(8);
            if (flag()) {
                expect(0xffffffffu);
                const auto kind = number();
                if (kind != 0 && kind != 2) unsupported();
            }
            expect(id);
            expect(0);
            text();
            expect(0);
            expect(0);
            return owner;
        }
        appearances();
        take(8);
        faceStatus();
        return owner;
    }

    quint32 faceStatus() {
        expect(2);
        expect(1);
        const quint32 status = flag();
        expect(2);
        expect(status);
        return number();
    }

    using Entry = std::pair<quint32, quint32>;
    Entry bodyEnd() {
        const quint32 status = flag();
        const quint32 id = number();
        expect(0);
        const bool single = version_ == 18000;
        expect(single ? 1 : 2);
        expect(single ? 0xffffffffu : 1);
        for (int i = 0; i < (single ? 1 : 2); ++i) {
            if (i) expect(2);
            const bool first = !propertyClass_;
            if (first) propertyClass_ = declareClass("uoBodyPropInfo_c");
            object(propertyClass_, first);
            if (single) visual();
            else if (word() != 0) unsupported();
            expect(1);
            expect(6);
            flag();
            flag();
        }
        expect(0);
        if (version_ != 6000) {
            text();
            expect(0);
        }
        return {id, status};
    }

    void modernDirectoryTail() {
        expect(0);
        expect(1);
        expect(0);
        expect(0);
        text();
        take(84);
        expect(0);
        expect(4);
        expect(3);
        for (quint32 i = 2; i <= 4; ++i) {
            text();
            expect(i);
            take(220);
        }
        text();
        expect(5);
        take(25);
        expect(3);
        expect(0);
        expect(0);
        expect(1);
        expect(0);
    }

    void directory(QVector<Entry>& bodies) {
        appearances();
        take(4);
        expect(quint32(bodies.size()));
        Stream ids{take(4ull * bodies.size())};
        std::sort(bodies.begin(), bodies.end());
        for (qsizetype n = 1; n < bodies.size(); ++n)
            if (bodies[n-1].first == bodies[n].first) invalid();
        // The directory is in a different order. Consume each id once.
        for (qsizetype n = 0; n < bodies.size(); ++n) {
            const auto id = ids.number();
            const auto it = std::lower_bound(bodies.begin(), bodies.end(), id,
                [](const Entry& entry, quint32 key) { return entry.first < key; });
            if (it == bodies.end() || it->first != id || it->second == 2) invalid();
            const auto state = flag();
            if (version_ == 18000) {
                // Only the saved, active single-state profile is verified.
                if (it->second != 1 || state != 0) unsupported();
            } else if (it->second != state) invalid();
            it->second = 2;
        }
        if (version_ == 18000) modernDirectoryTail();
        else sceneDirectoryTail();
        if (!remaining.empty()) invalid();
    }
};

Bounds boundsRecord(Archive& in) {
    in.expect(0);
    in.expect(0);
    in.expect(1);
    const Point centre = in.position();
    const Bounds box = in.bounds();
    double radius2 = 0;
    for (int i = 0; i < 3; ++i) {
        // The verified layout stores both records in the same part frame.
        if (box.low[i] < in.part.low[i] - 1.e-6 || box.high[i] > in.part.high[i] + 1.e-6 ||
            std::abs(centre[i] - (box.high[i] + box.low[i]) / 2) > 1.e-8)
            invalid();
        const double d = box.high[i] - centre[i];
        radius2 += d * d;
    }
    const double radius = in.real();
    if (!std::isfinite(radius) || std::abs(radius - std::sqrt(radius2)) > 1.e-8) invalid();
    in.take(36);
    in.expect(in.layout.display == 18000 ? 0 : 1);
    return box;
}

void triangle(Body& body, int a, int b, int c, DisplayStats& stats) {
    const auto& p = body.vertices.at(a);
    const auto& q = body.vertices.at(b);
    const auto& r = body.vertices.at(c);
    Point normal;
    double dot = 0;
    for (int i = 0; i < 3; ++i) {
        const int j = (i + 1) % 3, k = (i + 2) % 3;
        normal[i] = (q[j] - p[j]) * (r[k] - p[k]) - (q[k] - p[k]) * (r[j] - p[j]);
        dot += normal[i] * (double(body.normals.at(a)[i]) + body.normals.at(b)[i] + body.normals.at(c)[i]);
    }
    if (normal == Point{}) {
        ++stats.degenerate;
        return;
    }
    if (dot < 0) ++stats.opposed;
    body.triangles.append({a, b, c});
}

quint32 face(Archive& in, Body& body, const Context& ctx, DisplayStats& stats, bool collectFaces) {
    const quint32 triangles = in.number(), strips = in.number();
    const auto maxTriangles = in.layout.triangles;
    if (triangles > maxTriangles - stats.triangles || strips > maxTriangles) limit();
    if (strips > triangles || (!strips && triangles)) invalid();
    const quint32 vertices = triangles + 2 * strips, edges = 2 * (vertices - strips);
    if (vertices > maxVertices - stats.vertices) limit();

    if (in.layout.display == 18000) {
        in.expect(1);
        in.expect(0);
        in.expect(0);
        in.take(4);
        for (int i = 0; i < 4; ++i) in.expect(0);
    }
    Stream lengths = in.array(4, 8, strips);
    Stream points = in.array(12, 100, vertices);
    Stream normals = in.array(12, 100, vertices);
    in.array(4, 8, edges);
    Stream edgeLengths = in.array(4, 8, strips);
    in.array(1, 8, edges);
    const Bounds box = boundsRecord(in);
    Body::SavedFace record{};
    const quint32 owner = in.faceOwner(vertices, collectFaces ? &record : nullptr);
    stats.strips += strips;
    stats.vertices += vertices;
    stats.triangles += triangles;

    const int base = int(body.vertices.size());
    const auto before = body.triangles.size();
    const qsizetype nv = base + vertices, nt = before + triangles;
    if (nv > body.vertices.capacity() || nv > body.normals.capacity() || nt > body.triangles.capacity()) {
        // Geometric growth keeps large, many-face bodies linear. Budget for
        // transient copies before any vector allocation.
        const qsizetype newVertices = std::min<qsizetype>(maxVertices, std::max<qsizetype>(nv, base * 2));
        const qsizetype newTriangles = std::min<qsizetype>(maxTriangles, std::max(nt, before * 2));
        ctx.check(quint64(newVertices) * 36 + quint64(newTriangles) * 12 + 1024);
        body.vertices.reserve(newVertices);
        body.normals.reserve(newVertices);
        body.triangles.reserve(newTriangles);
    }
    bool omit = false;
    for (quint32 v = 0; v < vertices; ++v) {
        if (v && !(v % 8192)) ctx.check();
        Point point;
        std::array<float, 3> normal;
        double norm2 = 0;
        for (int i = 0; i < 3; ++i) {
            const double x = points.scalar();
            const double tolerance = 1.e-6 + std::abs(x) * std::numeric_limits<float>::epsilon();
            if (!std::isfinite(x)) invalid();
            if (x < box.low[i] - tolerance || x > box.high[i] + tolerance) {
                // A legacy display face can disagree with its own saved
                // extent. Never publish those coordinates. The enclosing
                // part bounds and the complete strip grammar must still hold.
                if (in.layout.display != 6000 || x < in.part.low[i] - tolerance ||
                    x > in.part.high[i] + tolerance) invalid();
                omit = true;
            }
            point[i] = x;
            normal[i] = normals.scalar();
            norm2 += double(normal[i]) * normal[i];
        }
        if (!std::isfinite(norm2) || std::abs(norm2 - 1) > 0.001) invalid();
        body.vertices.append(point);
        body.normals.append(normal);
    }
    int offset = base;
    for (quint32 s = 0; s < strips; ++s) {
        if (s && !(s % 2048)) ctx.check();
        const quint32 count = lengths.number();
        if (count < 3 || count > nv - offset || edgeLengths.number() != 2 * (count - 1)) invalid();
        // Strip parity restarts at every boundary and advances even when
        // the previous slot has zero area. Keep the saved winding intact.
        for (int j = 2; j < int(count); ++j) {
            const int c = offset + j;
            if (!(c % 8192)) ctx.check();
            if (!omit) triangle(body, c - 2 + (j & 1), c - 1 - (j & 1), c, stats);
        }
        offset += int(count);
    }
    if (offset != nv) invalid();
    if (omit) {
        body.vertices.resize(base);
        body.normals.resize(base);
        ++stats.omittedFaces;
        stats.omittedTriangles += triangles;
    }
    if (collectFaces) {
        record.begin = base;
        record.end = int(body.vertices.size());
        record.firstTriangle = int(before);
        record.pastTriangle = int(body.triangles.size());
        record.empty = before == body.triangles.size();
        body.records.append(record);
    }
    if (before == body.triangles.size()) {
        ++body.emptyFaces;
        ++stats.emptyFaces;
    }
    return owner;
}

} // namespace

void readDisplay(QByteArrayView bytes, int version, const Context& ctx,
                 DisplayStats& stats, const BodySink& sink, bool collectFaces) {
    ctx.check();
    stats = {};
    const auto* layout = displayLayout(version);
    if (!layout) unsupported();
    if (bytes.size() > layout->displayBytes) limit();
    collectFaces = collectFaces && layout->supportsIndex;
    Archive in(bytes, ctx, *layout);
    in.environment();
    const int count = in.word();
    if (count == 0xffff) unsupported();
    if (!count)
        throw Failure{ImportError::EmptyModel, QStringLiteral("SLDPRT 没有保存三维显示体，请保存细分数据或另存为 STEP。")};
    ctx.check(quint64(count) * sizeof(Archive::Entry));
    QVector<Archive::Entry> directory;
    directory.reserve(count);
    const auto bodyClass = in.declareClass("uoTempBodyTessData_c");
    quint32 faceClass = 0;
    for (int n = 0; n < count; ++n) {
        ctx.check();
        in.object(bodyClass, n == 0);
        Body body;
        body.ordinal = n + 1;
        body.faces = in.word();
        if (!body.faces || body.faces == 0xffff) unsupported();
        if (body.faces > maxFaces - stats.faces) limit();
        if (collectFaces) {
            ctx.check(quint64(body.faces) * sizeof(Body::SavedFace));
            body.records.reserve(body.faces);
        }
        stats.faces += body.faces;
        const auto before = stats.triangles - stats.degenerate - stats.omittedTriangles;
        quint32 owner = 0;
        for (int f = 0; f < body.faces; ++f) {
            if (!(f % 128)) ctx.check();
            const bool first = !faceClass;
            if (first) faceClass = in.declareClass("uoTempFaceTessData_c");
            in.object(faceClass, first);
            const auto beforeDegenerate = stats.degenerate, beforeOpposed = stats.opposed;
            const auto id = face(in, body, ctx, stats, collectFaces);
            if ((stats.degenerate != beforeDegenerate || stats.opposed != beforeOpposed) &&
                stats.examples.size() < 16)
                stats.examples.append({body.ordinal, f + 1, stats.degenerate - beforeDegenerate,
                                       stats.opposed - beforeOpposed});
            if (f && owner != id) invalid();
            owner = id;
        }
        const auto entry = in.bodyEnd();
        const auto emitted = stats.triangles - stats.degenerate - stats.omittedTriangles - before;
        if ((version != 6000 && entry.first != owner) || emitted != body.triangles.size()) invalid();
        directory.append(entry);
        body.displayId = entry.first;
        ++stats.bodies;
        if (body.triangles.empty()) ++stats.emptyBodies;
        else if (body.emptyFaces) ++stats.mixedBodies;
        sink(std::move(body));
    }
    ctx.check();
    in.directory(directory);
    ctx.check();
}

} // namespace rcv::sldprt
