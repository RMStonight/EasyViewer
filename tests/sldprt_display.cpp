#include "SldprtMeshFixture.h"
#include "cad/SldprtDisplay.h"

#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace rcv;
using namespace sldprt;
using namespace sldtest::mesh_detail;

void check(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

struct Decoded {
    DisplayStats stats;
    QVector<Body> groups;
};

Decoded decode(const QByteArray& bytes, const Context& ctx = {}, int version = 11000, bool collect = false) {
    Decoded out;
    readDisplay(bytes, version, ctx, out.stats, [&](Body&& body) { out.groups.append(std::move(body)); }, collect);
    return out;
}

void rejects(const QByteArray& bytes, ImportError expected = ImportError::InvalidInput,
             const Context& ctx = {}, int version = 11000) {
    try {
        decode(bytes, ctx, version);
    } catch (const Failure& e) {
        check(e.code == expected, "wrong failure category");
        return;
    }
    throw std::runtime_error("invalid display stream accepted");
}

void boxes(bool partial) {
    const auto result = decode(sldtest::mesh(partial));
    const auto& s = result.stats;
    check(s.bodies == (partial ? 3 : 2) && s.faces == (partial ? 14 : 12) &&
          s.emptyBodies == int(partial) && s.mixedBodies == int(partial) &&
          s.emptyFaces == (partial ? 2 : 0), "empty body or face miscounted");
    check(s.strips == 12 && s.triangles == 24 && s.vertices == 48 && !s.degenerate && !s.opposed,
          "box topology");
    for (int n = 0; n < result.groups.size(); ++n) {
        const auto& group = result.groups[n];
        check(group.ordinal == n + 1, "body ordinal");
        if (partial && n == 1) {
            check(group.faces == 1 && group.emptyFaces == 1 && group.vertices.empty() &&
                  group.triangles.empty() && group.normals.empty(), "empty body fabricated");
            continue;
        }
        check(group.vertices.size() == 24 && group.normals.size() == 24 && group.triangles.size() == 12 &&
              group.emptyFaces == int(n == 2), "body ownership");
        check(std::abs(group.vertices.first()[0] - (n ? .010 : -.060)) < 1.e-7, "wrong unit or placement");
    }
}

void strips() {
    // The repeated vertex consumes a parity slot. The second strip starts
    // afresh and contributes a triangle opposite to the stored normal.
    const Point a{0, 0, 0}, b{1, 0, 0}, c{0, 1, 0}, d{1, 1, 0};
    const Face two{{Strip{a, a, c, b, d}, Strip{a, c, b}}};
    const Face flat{{Strip{a, a, a}}};
    const auto result = decode(Writer{}.write({Group{two, flat}}));
    const auto& s = result.stats;
    check(s.strips == 3 && s.vertices == 11 && s.triangles == 5 && s.degenerate == 2 &&
          s.opposed == 1 && s.mixedBodies == 1 && s.emptyFaces == 1, "strip statistics");
    check(s.examples.size() == 2 && s.examples.at(0).body == 1 && s.examples.at(0).face == 1 &&
          s.examples.at(0).opposed == 1 && s.examples.at(1).face == 2 &&
          s.examples.at(1).degenerate == 1, "diagnostic source index");
    const QVector<std::array<int, 3>> expected{{2, 1, 3}, {2, 3, 4}, {5, 6, 7}};
    check(result.groups.first().triangles == expected, "strip winding or shifted indices");

    const auto empty = decode(Writer{}.write({Group{flat, Face{}}}));
    check(empty.groups.first().triangles.isEmpty() && empty.stats.emptyBodies == 1 &&
          empty.stats.emptyFaces == 2 && empty.stats.degenerate == 1, "all-degenerate group");
    const Face reflected{{Strip{a, {-1, 0, 0}, c}}, {0, 0, -1}};
    const auto mirror = decode(Writer{}.write({Group{reflected}}));
    check(!mirror.stats.opposed && mirror.groups.first().vertices.at(1)[0] == -1,
          "mirrored coordinates transformed twice");
    const Point farCorner{8192.0008f, -8192.f, 23.f};
    const auto far = decode(Writer{}.write({box(farCorner, {8193.f, -8191.f, 24.f})}));
    check(far.groups.first().vertices.first()[0] == double(farCorner[0]) && far.stats.triangles == 12,
          "source float rounded again at large translation");
}

void damaged() {
    Writer writer;
    const auto part = box({0, 0, 0}, {1, 2, 3});
    const auto bytes = writer.write({part, part});
    const auto start = writer.firstFace;
    auto corrupt = [&](qsizetype at, quint32 value, ImportError code = ImportError::InvalidInput) {
        QByteArray copy = bytes;
        qToLittleEndian<quint32>(value, copy.data() + at);
        rejects(copy, code);
    };
    corrupt(start, 5'000'001, ImportError::ResourceLimit);
    corrupt(start + 4, 0);
    corrupt(start + 20, 9); // count in strip array
    corrupt(start + 24, 2);
    corrupt(start + 24, 5);
    const auto point = start + 44;
    const auto normal = point + 4 * 12 + 16;
    corrupt(point - 4, 5);
    corrupt(point, std::bit_cast<quint32>(std::numeric_limits<float>::infinity()));
    corrupt(point, std::bit_cast<quint32>(123.f)); // outside saved face bounds
    corrupt(normal - 4, 3);
    corrupt(normal, std::bit_cast<quint32>(std::numeric_limits<float>::quiet_NaN()));
    corrupt(normal, 0); // first face points along -X
    const auto edge = normal + 4 * 12;
    corrupt(edge + 12, 7);
    corrupt(edge + 16 + 24 + 16, 5);
    corrupt(edge + 16 + 24 + 20 + 12, 1234);
    corrupt(writer.firstOwner, 2);
    corrupt(writer.directory, 1); // same id twice
    corrupt(writer.directory + 8, 1); // contradictory status
    corrupt(36, 0); // part envelope excludes valid faces
    corrupt(92, 0, ImportError::UnitUnknown);
    auto wrongClass = bytes;
    qToLittleEndian<quint16>(0x8001, wrongClass.data() + writer.firstBodyTag);
    rejects(wrongClass);
    auto embeddedTag = bytes;
    embeddedTag.replace(edge + 16, 24, bytes.mid(writer.firstBodyTag, 24));
    check(decode(embeddedTag).stats.bodies == 2, "payload mistaken for new record");
    embeddedTag.remove(writer.firstBodyTag, 2);
    rejects(embeddedTag);
    for (auto n : {start, point + 1, normal + 2, writer.firstOwner + 3,
                   writer.directory + 2, bytes.size() - 1}) rejects(bytes.first(n));
    rejects(bytes + "extra data");
}

void versions() {
    const auto unit = box({0, 0, 0}, {1, 1, 1});
    for (const int version : {6000, 11000, 18000}) {
        Writer writer;
        writer.version = version;
        const auto bytes = writer.write({unit, unit});
        DisplayStats stats;
        int groups = 0;
        readDisplay(bytes, version, {}, stats, [&](Body&& b) {
            check(b.displayId == quint32(++groups) && b.triangles.size() == 12 &&
                  b.records.size() == 6, "versioned display");
            if (version == 6000) {
                for (const auto& record : b.records)
                    check(record.kind == 0 && record.legacyGroup == b.displayId+20, "legacy group");
            }
        }, true);
        check(groups == 2 && stats.faces == 12 && stats.triangles == 24, "version coverage");
        auto reject = [&](QByteArray bad, int grammar) {
            try { decode(bad, {}, grammar); }
            catch (const Failure&) { return; }
            throw std::runtime_error("incompatible or damaged layout accepted");
        };
        for (int other : {6000, 11000, 18000})
            if (other != version) reject(bytes, other);
        for (auto where : {writer.firstFace, writer.firstOwner + 1, writer.firstBodyTag,
                           writer.directory, bytes.size()-1}) reject(bytes.first(where), version);
        reject(bytes + 'x', version);
        auto bad = bytes;
        qToLittleEndian<quint32>(777u, bad.data() + writer.firstOwner);
        reject(bad, version);
        bad = bytes;
        qToLittleEndian<quint32>(1u, bad.data() + writer.directory);
        reject(bad, version);
        if (version != 6000) continue;
        // Only a face-local extent conflict can be isolated. This moves one
        // vertex off its saved plane but keeps it inside the part bounds.
        const auto point = writer.firstFace + 44;
        bad = bytes;
        qToLittleEndian(std::bit_cast<quint32>(0.5f), bad.data() + point);
        const auto limited = decode(bad, {}, version, true);
        check(limited.stats.omittedFaces == 1 && limited.stats.omittedTriangles == 2 &&
              limited.stats.emptyFaces == 1 && limited.groups.front().triangles.size() == 10 &&
              limited.groups.front().vertices.size() == 20, "inconsistent legacy face published");
        const auto& saved = limited.groups.front().records;
        check(saved.size() == 6 && saved[0].empty && saved[0].begin == saved[0].end &&
              saved[0].end == saved[1].begin && saved[0].pastTriangle == saved[1].firstTriangle &&
              !saved[1].empty, "isolated face leaked into next selection");
        qToLittleEndian(std::bit_cast<quint32>(2.f), bad.data() + point);
        reject(bad, version);
        qToLittleEndian(std::bit_cast<quint32>(std::numeric_limits<float>::infinity()), bad.data() + point);
        reject(bad, version);
    }
}

void budgets() {
    const auto bytes = sldtest::mesh();
    rejects(bytes, ImportError::ResourceLimit, {{}, {}, [](quint64 n) { return n == 0; }});
    // Abort inside a long strip even when there is only one body/face.
    Face large{{Strip(30'000, Point{})}};
    const auto heavy = Writer{}.write({Group{large}});
    bool allocated = false;
    int checks = 0;
    Context ctx{[&] { return allocated && ++checks > 1; }, {}, [&](quint64 n) {
        if (n > 1'000'000) allocated = true;
        return true;
    }};
    rejects(heavy, ImportError::Cancelled, ctx);
    rejects(heavy, ImportError::ResourceLimit, {{}, {}, [](quint64 n) { return n < 1'000'000; }});
}
} // namespace

int main() try {
    boxes(false);
    boxes(true);
    strips();
    damaged();
    versions();
    budgets();
    rejects({}, ImportError::UnsupportedGeometry, {}, 12000);
    return 0;
} catch (const rcv::sldprt::Failure& e) {
    std::cerr << e.message.toStdString() << '\n';
    return 1;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
