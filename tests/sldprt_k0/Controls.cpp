// Synthetic neutral sections only. No vendor files or external CAD required.
#include "../xt_sample.h"
#include "../SldprtFixture.h"
#include "../SldprtReference.h"
#include "../SldprtMeshFixture.h"
#include "../SldprtLegacyFixture.h"
#include "History.h"
#include "Placement.h"
#include "Accuracy.h"
#include "Rebuild.h"
#include "cad/XtSchema.h"
#include "cad/SldprtImport.h"
#include "cad/SldprtIndex.h"
#include "core/ImportPolicy.h"

#include <QDateTime>
#include <QFile>
#include <QTemporaryDir>
#include <TopExp_Explorer.hxx>
#include <zlib.h>
#include <algorithm>
#include <bit>
#include <cstdio>
#include <limits>
#include <numbers>
#include <tuple>

namespace {
using namespace rcv;
using k0::check;

void reject(auto action) {
    try { action(); }
    catch (const std::runtime_error&) { return; }
    throw std::runtime_error("invalid input accepted");
}

template<typename T>
QByteArray bytes(T x) { return {reinterpret_cast<const char*>(&x), qsizetype(sizeof(x))}; }
QByteArray le(quint32 x) { return bytes(qToLittleEndian(x)); }
QByteArray be(quint32 x) { return bytes(qToBigEndian(x)); }
QByteArray shortBE(quint16 x) { return bytes(qToBigEndian(x)); }
QByteArray index(int id) {
    return id < 32767 ? shortBE(id + 1) : shortBE(-1 - id % 32767) + shortBE(id / 32767);
}
QByteArray word(QByteArray s) { return char(s.size()) + s; }

QByteArray header(QByteArray kind = {}, bool modern = false) {
    const QByteArray desc = ": TRANSMIT FILE " + kind + "created by modeller version "
        + (modern ? "3601000" : "3000000");
    const QByteArray name = modern ? "SCH_3601000_36001_13006" : "SCH_3000000_30000_13006";
    return QByteArray("PS\0\0", 4) + shortBE(desc.size()) + desc + be(name.size()) + name
        + shortBE(modern ? 231 : 205) + be(0);
}
QByteArray pointer(char op, QByteArray name, int type) {
    return op + word(name) + shortBE(type) + index(0);
}
QByteArray declaration(int type, bool modern = false) {
    if (modern && type == 19)
        return char(9) + QByteArray("CCCCCC") + pointer('I',"frame",230) + 'C' + pointer('A',"owner",12) + 'Z';
    if (modern && type == 80)
        return char(7) + QByteArray("CCCCCDI") + word("legal_owners") + shortBE(0) + index(17) + word("l") + "CZ";
    if (type == 19) return char(8) + QByteArray("CCCCCCC") + pointer('A',"owner",12) + 'Z';
    if (type != 12) return QByteArray(1, char(255));
    const auto insertion = [modern](QByteArray name) {
        return modern ? pointer('I',name,222) : QByteArray{};
    };
    return char(modern ? 36 : 33) + QByteArray("CCC") + insertion("lattice") + "CCC"
        + pointer('I',"mesh",1006) + pointer('I',"polyline",1008)
        + "CCCCCCCD" + pointer('I',"owner",1040) + "CCC" + insertion("boundary_lattice") + "CCC"
        + pointer('I',"boundary_mesh",1006)
        + pointer('I',"boundary_polyline",1008) + "CCC" + pointer('A',"index_map_offset",0) + word("d")
        + pointer('A',"index_map",82) + pointer('A',"node_id_index_map",82)
        + pointer('A',"schema_embedding_map",82) + pointer('A',"child",12)
        + pointer('A',"lowest_node_id",0) + word("d")
        + (modern ? pointer('A',"mesh_offset_data",206) : QByteArray{}) + 'Z';
}

QByteArray legacyHeader(QByteArray kind = {}) {
    const QByteArray desc = ": TRANSMIT FILE " + kind + "created by modeller version 2401000";
    const QByteArray name = "SCH_2401000_20000_13006";
    return QByteArray("PS\0\0", 4) + shortBE(desc.size()) + desc + be(name.size()) + name
        + shortBE(189) + be(0);
}

QByteArray legacyDeclaration(int type) {
    if (type == 70)
        return char(11) + QByteArray("C") + pointer('I',"list_type",0) + word("u")
            + pointer('I',"notransmit",0) + word("l") + "CCCDCCD"
            + pointer('I',"finger_index",0) + word("d") + pointer('I',"finger_block",1012) + "CZ";
    if (type == 74)
        return char(4) + QByteArray("C") + pointer('I',"index_map_offset",0) + word("d") + "CCZ";
    if (type != 12) return QByteArray(1, char(255));
    return char(27) + QByteArray(23,'C') + pointer('A',"index_map_offset",0) + word("d")
        + pointer('A',"index_map",82) + pointer('A',"node_id_index_map",82)
        + pointer('A',"schema_embedding_map",82) + 'Z';
}

QByteArray encodeBodyFor(xt::Nodes graph, int layoutVersion) {
    // Flatten the text control to one root BODY with section-local indices.
    graph[4].values[11] = 0;
    auto remap = [](int i) { return i == 4 ? 1 : i == 20 ? 50000 : i; };
    const bool legacy = layoutVersion == 6000, modern = layoutVersion == 18000;
    QByteArray data = legacy ? legacyHeader() : header({}, modern);
    QSet<int> seen;
    auto ids = graph.keys();
    std::sort(ids.begin(), ids.end());
    for (int i : ids) {
        if (i < 4) continue;
        auto& node = graph[i];
        const int type = node.type;
        data += shortBE(type);
        if (!seen.contains(type)) data += legacy ? legacyDeclaration(type) : declaration(type, modern);
        seen.insert(type);
        const auto layout = xt::wire::record(type, xt::wire::Schema::V30000);
        QByteArray fields(layout.fields.data(), layout.fields.size());
        if (legacy && type == 12) {
            for (int pos : {32, 31, 23, 22, 7, 6}) {
                fields.remove(pos, 1);
                node.values.remove(pos);
            }
        } else if (legacy && type == 19) {
            fields.remove(7, 1);
            node.values.remove(7);
        } else if (modern && type == 12) {
            for (int pos : {3, 20, 35}) {
                fields.insert(pos, 'p');
                node.values.insert(pos, 0.);
            }
        } else if (modern && type == 19) {
            fields.insert(6, 'p');
            node.values.insert(6, 0.);
        } else if (modern && type == 80) {
            fields.insert(26, "lll");
            node.values.insert(26, 3, 0.);
        }
        if (layout.array) {
            int fixed = 0;
            for (char code : fields) fixed += xt::wire::width(code);
            const auto n = node.values.size() - fixed;
            check(n >= 0 && xt::wire::width(layout.array) == 1, "control array");
            data += be(n);
            fields += QByteArray(n, layout.array);
        }
        data += index(remap(i));
        int field = 0;
        for (const auto code : fields) {
            for (int j = 0; j < xt::wire::width(code); ++j) {
                const double n = node.values.at(field++);
                switch (code) {
                case 'p': data += index(remap(int(n))); break;
                case 'd': data += be(int(n)); break;
                case 'c': case 'u': case 'l': data += char(n); break;
                case 'v': case 'f':
                    data += bytes(qToBigEndian(std::bit_cast<quint64>(std::isnan(n) ? -3.14158e13 : n)));
                    break;
                default: throw std::runtime_error("unexpected control field");
                }
            }
        }
        check(field == node.values.size(), "control layout");
    }
    return data + shortBE(1) + index(0);
}

QByteArray encodeBody(xt::Nodes graph, bool modern = false) {
    return encodeBodyFor(std::move(graph), modern ? 18000 : 11000);
}

QByteArray encodeLegacyBody(xt::Nodes graph) {
    return encodeBodyFor(std::move(graph), 6000);
}

QByteArray triangle(double scale, double xMetres, int pointRef = 23) {
    auto graph = xt::decode(xtSample());
    graph[20].values[5] = pointRef;
    for (auto& node : graph) {
        if (node.type != 29 && node.type != 30 && node.type != 50) continue;
        const int offset = node.type == 29 ? 5 : 7;
        for (int j = 0; j < 3; ++j) node.values[offset+j] *= scale;
        node.values[offset] += xMetres;
    }
    return encodeBody(graph);
}

QByteArray section(QByteArray data) {
    auto stream = QByteArray::fromHex("231dd571da8148a2a85898b21b89ef99");
    for (auto block : {data.first(data.size()/2), data.sliced(data.size()/2)}) {
        uLongf size = compressBound(block.size());
        QByteArray out(qsizetype(size), '\0');
        check(compress2(reinterpret_cast<Bytef*>(out.data()), &size,
                        reinterpret_cast<const Bytef*>(block.constData()), block.size(), 1) == Z_OK, "compress");
        stream += le(block.size()) + le(size) + out.first(size);
    }
    stream += QByteArray(8, '\0');
    return le(stream.size()) + stream;
}

QByteArray entry(char name, QByteArray packed, bool modern = false) {
    return QByteArray("\xff\xfe\xff\x01", 4) + name + QByteArray(5, '\0') + char(modern)
        + (modern ? QByteArray(8, '\0') : QByteArray{}) + le(packed.size()+1) + '\0' + packed;
}

Document isolated(const xt::Part& part) {
    Document doc;
    doc.generation = 5;
    doc.sourceUnit = "m";
    doc.sourceFormat = "K0 isolated face";
    doc.complete = false;
    doc.partialMeasurement = true;
    Occurrence leaf;
    leaf.shape = part.shape;
    leaf.geometryOmitted = true;
    leaf.measurementGeometry = std::make_shared<TopTools_MapOfShape>(part.original);
    doc.nodes.append(leaf);
    return doc;
}

void verify(QByteArrayView transmit, double scale, double xMm) {
    const auto nodes = k0::decodeBody(transmit, "3000000");
    const std::function<bool()> stop;
    xt::Geometry graph(nodes, 1000., stop);
    check(graph.get(50000,18).ref(5) == 23 && std::isnan(graph.get(7).values.at(2)), "pointer or unset");
    check(graph.point(graph.get(22,29),5).Distance(gp_Pnt(xMm,0,0)) < 1.e-9, "placement");
    k0::Placement placement;
    const auto gaps = placement.evaluate(nodes, {{xMm/1000.,0.,0.}});
    check(placement.incidences == 3 && placement.pointMatches == 1 && gaps.isEmpty(), "incidences");
    QSet<int> seen;
    k0::Rebuild test;
    test.inspect(nodes, graph, 7, false, seen);
    check(test.verified == 1 && !test.approximate && !test.omitted, "triangle reconstruction");
    const auto part = graph.build({7}, {});
    auto doc = isolated(part);
    QVector<double> lengths;
    Entity edge;
    for (TopTools_MapOfShape::Iterator it(part.original); it.More(); it.Next()) {
        if (it.Key().ShapeType() != TopAbs_EDGE) continue;
        edge = {doc.generation, 0, it.Key()};
        const auto value = measure(doc, MeasureMode::EdgeLength, edge);
        check(value.ok(), "edge unavailable");
        lengths.append(value.value);
    }
    std::sort(lengths.begin(), lengths.end());
    check(lengths.size() == 3, "edge count");
    for (int i = 0; i < 3; ++i)
        check(std::abs(lengths[i] - scale * (30 + 10*i)) < 1.e-7, "incorrect length");
    ++doc.generation;
    check(!measure(doc, MeasureMode::EdgeLength, edge).ok(), "stale selection");
    edge.generation = doc.generation;
    doc.sourceFormat = "SLDPRT";
    check(!measure(doc, MeasureMode::EdgeLength, edge).ok(), "preview cannot opt into local measurement");
    doc.partialMeasurement = false;
    check(!measure(doc, MeasureMode::EdgeLength, edge).ok(), "partial preview permission");
}

void cylinderControl() {
    // Adapt the two circular rims in xt_import to a translated 40 x 10 mm
    // cylinder wall with no source vertices.
    auto a = xt::decode(xtSample());
    for (int i : {12,15,18,19,20,21,22,23,24,27}) a.remove(i);
    a[4].values[21] = a[4].values[26] = 0;
    a[11].values[5] = 0;
    a[8] = {15,{8,0,13,7,33}};
    a[33] = {15,{33,0,14,7,0}};
    a[9] = {51,{9,0,7,0,0,0,'+',.1,.2,.3,0,0,1,.02,1,0,0}};
    a[13] = {17,{0,8,13,13,0,16,10,0,0,'+'}};
    a[14] = {17,{0,33,14,14,0,17,11,0,0,'-'}};
    a[16] = {17,{0,0,0,0,0,13,10,0,0,'-'}};
    a[17] = {17,{0,0,0,0,0,14,11,0,0,'+'}};
    a[25] = {31,{25,0,10,26,0,0,'+',.1,.2,.3,0,0,1,1,0,0,.02}};
    a[26] = {31,{26,0,11,0,25,0,'+',.1,.2,.31,0,0,1,1,0,0,.02}};
    const auto nodes = k0::decodeBody(encodeBody(a), "3000000");
    const std::function<bool()> stop;
    const xt::Geometry graph(nodes, 1000., stop);
    k0::Rebuild test;
    QSet<int> seen;
    test.inspect(nodes, graph, 7, false, seen);
    check(test.verified == 1, "cylinder reconstruction");
    check(test.cylinderMatch == 1, "cylinder source");
    check(test.circleMatch == 2, "rim provenance");
    check(test.pairMatch == 1, "rim pair");
    const auto part = graph.build({7},{});
    const auto doc = isolated(part);
    QVector<Entity> rims;
    for (TopTools_MapOfShape::Iterator it(part.original); it.More(); it.Next()) {
        const Entity pick{doc.generation, 0, it.Key()};
        const auto m = measure(doc, MeasureMode::Diameter, pick);
        check(m.ok() && std::abs(m.value - 40.) < 1.e-7, "diameter");
        if (it.Key().ShapeType() == TopAbs_EDGE) rims.append(pick);
    }
    check(rims.size() == 2, "rim count");
    const auto m = measure(doc, MeasureMode::CenterDistance, rims[0], rims[1]);
    check(m.ok() && std::abs(m.value - 10.) < 1.e-7, "rim center distance");

    // Rotate only the upper rim's parameter origin. OCCT may split a rim
    // when joining the seams. No generated edge may acquire permission.
    a[26].values[13] = 0;
    a[26].values[14] = 1;
    const auto rotated = k0::decodeBody(encodeBody(a), "3000000");
    const xt::Geometry shifted(rotated, 1000., stop);
    const auto band = shifted.build({7},{});
    const auto other = isolated(band);
    check(band.surfaces == 1 && !band.approximate, "shifted seam");
    int allowed = 0, blocked = 0;
    for (TopExp_Explorer it(band.shape,TopAbs_EDGE); it.More(); it.Next()) {
        const Entity pick{other.generation, 0, it.Current()};
        const auto length = measure(other, MeasureMode::EdgeLength, pick);
        const auto diameter = measure(other, MeasureMode::Diameter, pick);
        if (band.original.Contains(it.Current())) {
            const BRepAdaptor_Curve curve(TopoDS::Edge(it.Current()));
            check(!length.ok() && diameter.ok() && std::abs(diameter.value-40.) < 1.e-7 &&
                  std::abs(curve.LastParameter()-curve.FirstParameter()-2.*std::acos(-1.)) < 1.e-8,
                  "partial rim selected");
            ++allowed;
        } else {
            check(!length.ok() && !diameter.ok(), "generated edge permission");
            ++blocked;
        }
    }
    check(blocked && allowed <= 2, "missing seam");
    std::printf("Rotated seam with %d complete rim uses and %d excluded edge uses\n", allowed, blocked);
}

void controls() {
    const auto a = triangle(1.,0.);
    const auto b = triangle(2.,-.125);
    const auto one = entry('A',section(a)), two = entry('B',section(b));
    const auto both = le(2) + one + two;
    int count = 0;
    k0::forEachBody(both, [&](QByteArrayView name, QByteArrayView data) {
        check(name.size() == 2 && name.front() == 'A' + count, "entry order");
        if (++count == 1) verify(data, 1., 0.);
        else verify(data, 2., -125.);
    });
    check(count == 2, "control count");
    k0::forEachBody(le(1) + entry('A',section(b)), [](auto, auto data) { verify(data, 2., -125.); });

    const auto read = [](QByteArrayView data) { k0::decodeBody(data, "3000000"); };
    reject([&] { read(a.chopped(1)); });
    reject([&] { read(a + 'x'); });
    reject([&] { read(QByteArray(a).replace("30000_13006","28101_13006")); });
    reject([&] { read(QByteArray(a).replace("lowest_node_id","lowest_node_ix")); });
    reject([&] { read(triangle(1.,std::numeric_limits<double>::infinity())); });
    reject([&] { read(triangle(1.,0.,999)); });
    reject([&] { read(triangle(1.,0.,7)); });
    reject([&] { k0::decodeBody(a,"3000001"); });
    reject([&] { read(a.chopped(4) + shortBE(29) + index(22) + a.last(4)); });
    for (auto bad : {shortBE(0), shortBE(32768), shortBE(65535) + shortBE(0)})
        reject([&] { k0::Cursor(bad).index(); });
    auto damaged = section(a);
    damaged[4] = 0;
    auto huge = section(a);
    huge.replace(20,4,le(0xffffffff));
    auto corrupt = section(a);
    corrupt[28] = 0;
    for (auto bad : {both.chopped(1), both + 'x', le(2)+one, le(1)+entry('A',damaged),
                     le(1)+entry('A',huge), le(1)+entry('A',corrupt)})
        reject([&] { k0::forEachBody(bad, [](auto, auto) {}); });
}

QByteArray historyControl() {
    const auto layout = char(17) + QByteArray("CCCCCCC") + pointer('I',"mesh",1006)
        + pointer('I',"polyline",1008) + "CC" + pointer('I',"attdef_list",74) + "CC"
        + pointer('A',"index_map_offset",0) + word("d") + pointer('A',"index_map",82)
        + pointer('A',"schema_embedding_map",82) + 'Z';
    const auto end = shortBE(1) + index(0);
    const auto base = header("(partition) ") + shortBE(101) + layout + index(1) + index(0).repeated(9)
        + '\0' + index(0).repeated(2) + be(7) + be(5) + be(0) + index(0).repeated(2) + end;
    const auto root = header("(deltas) ") + shortBE(3) + char(255) + index(2) + index(3) + be(7);
    auto stage = [&](int previous) {
        return shortBE(4) + char(255) + index(3) + index(0) + index(previous) + index(0).repeated(2)
            + be(0).repeated(4) + '\0' + be(5) + end;
    };
    auto result = k0::inspectHistory(section(base) + section(root + stage(0)), {});
    check(result["stageCountIncludingTerminal"].toInt() == 1, "terminal history");
    reject([&] { k0::inspectHistory(section(base) + section(root + stage(3)), {}); });
    reject([&] { k0::inspectHistory(section(base) + section(root + stage(0)), section(base)); });
    reject([&] { k0::inspectHistory(section(base + 'x') + section(root + stage(0)), {}); });
    // Reference order matters, even when all changes leave WORLD untouched.
    auto step = shortBE(4) + char(255) + index(3) + index(4) + index(0).repeated(3)
        + be(0).repeated(3) + be(11) + '\0' + be(5) + end + index(0) + be(0) + end;
    auto terminal = shortBE(4) + index(4) + stage(3).sliced(5);
    auto linked = k0::inspectHistory(section(base) + section(root + step + terminal), {});
    check(linked["stageCountIncludingTerminal"].toInt() == 2, "two history stages");
    terminal.replace(6, 2, index(0));
    reject([&] { k0::inspectHistory(section(base) + section(root + step + terminal), {}); });
    return section(base) + section(root + stage(0));
}

sldprt::GeometryStreams configurationControl() {
    auto klass = [](QByteArray name) {
        return QByteArray::fromHex("ffff0100") + bytes(qToLittleEndian(quint16(name.size()))) + name;
    };
    rcv::sldprt::GeometryStreams streams;
    streams.sameModelHeader = true;
    const auto empty = QByteArray::fromHex("fffeff00");
    streams.configManager = klass("dmConfigMgrHeader_c") + QByteArray::fromHex("0100")
        + klass("dmConfigHeader_c") + le(1) + QByteArray::fromHex("fffeff014100")
        + le(0) + le(11) + empty + le(0).repeated(2) + empty + empty + le(0).repeated(4);
    streams.modelStamps = le(1) + le(11);
    k0::checkConfiguration(streams);
    streams.sameModelHeader = false;
    reject([&] { k0::checkConfiguration(streams); });
    streams.sameModelHeader = true;
    const auto valid = streams;
    streams.modelStamps = le(1) + le(12);
    reject([&] { k0::checkConfiguration(streams); });
    return valid;
}

#include "History36001.h"

// Extend the triangle with a genuine trimmed circular edge and two explicit
// root attributes. The display has only two triangles, whose chord lengths
// cannot supply the diameter or angular span.
xt::Nodes identifiedBody() {
    auto graph = xt::decode(xtSample());
    constexpr double pi = std::numbers::pi;
    graph[25] = {133,{25,0,10,26,0,0,'+',28, 0,0,0, .03,0,0, pi,2*pi}};
    graph[28] = {31,{28,0,4,0,0,0,'+', .015,0,0, 0,0,1, 1,0,0, .015}};
    auto attribute = [&](int key, const QByteArray& name) {
        QVector<double> chars;
        for (char c : name) chars.append(c);
        graph[key] = {79, chars};
        graph[key + 1] = {80, QVector<double>(26)};
        graph[key + 1].values[1] = key;
        graph[key + 2] = {81,{double(key+2),double(key+1),4,0,0,0,0,0,double(key+3)}};
        graph[key + 3] = {82,{1}};
    };
    attribute(40, "ATOM_ID_2001");
    attribute(50, "BODY_IN_LIGHTWEIGHT_PERM");
    return graph;
}

#include "LegacyControls.h"

void wire36001Controls() {
    const auto graph = identifiedBody();
    const auto body = encodeBody(graph, true);
    const auto decode = [](QByteArrayView b) { return k0::decodeBody(b, "3601000", {}, 18000); };
    const auto parsed = decode(body);
    check(parsed.value(1).values.size() == 33 && parsed.value(5).values.size() == 8 &&
          parsed.value(41).values.size() == 26, "modern normalized fields");
    reject([&] { k0::decodeBody(body, "3601000"); });
    reject([&] { k0::decodeBody(encodeBody(graph), "3000000", {}, 18000); });
    reject([&] { k0::decodeBody(QByteArray(body).replace("3601000", "3701000"), "3701000", {}, 18000); });
    reject([&] { decode(QByteArray(body).replace("36001_13006", "30000_13006")); });
    reject([&] { decode(QByteArray(body).replace("legal_owners", "legal_ownerx")); });
    reject([&] { decode(QByteArray(body).replace("boundary_lattice", "boundary_latticx")); });
    reject([&] { decode(QByteArray(body).replace("frame", "framx")); });
    reject([&] { decode(body.chopped(1)); });
    const auto start = [&](int type, int id) {
        const auto prefix = shortBE(type) + declaration(type, true) + (type == 80 ? be(0) : QByteArray{}) + index(id);
        const auto offset = body.indexOf(prefix);
        check(offset >= 0, "synthetic field location");
        return offset + prefix.size();
    };
    const auto root = start(12, 1);
    // Each new reference points to an existing ID, so it cannot be rejected
    // merely because the topology validator found an unresolved link.
    for (auto pos : {root + 8, root + 51, start(19, 5) + 14, body.indexOf(shortBE(19) + declaration(19, true)) - 2}) {
        check(body.mid(pos, 2) == index(0), "empty modern reference");
        reject([&] { decode(QByteArray(body).replace(pos, 2, index(1))); });
    }
    const auto flags = start(80, 41) + 18;
    for (int i = 14; i <= 16; ++i)
        reject([&] { decode(QByteArray(body).replace(flags + i, 1, QByteArray(1, char(2)))); });

    const auto entryBytes = le(1) + entry('A', section(body), true);
    const auto visit = [](QByteArrayView bytes) { k0::forEachBody(bytes, [](auto, auto) {}, {}, 18000); };
    visit(entryBytes);
    reject([&] { k0::forEachBody(entryBytes, [](auto, auto) {}); });
    reject([&] { visit(le(1) + entry('A', section(body))); });
    for (int i : {14, 15, 19})
        reject([&] { visit(QByteArray(entryBytes).replace(i, 1, QByteArray(1, char(2)))); });
}

void sharedPlaneControls(const QString& path, const auto& open, QByteArray& display) {
    using namespace sldtest::mesh_detail;
    const Strip strip{{.015f,-.015f,0}, {.03f,0,0}, {0,0,0}, {0,.04f,0}};
    auto other = strip;
    for (auto& v : other) v[0] += .05f;
    Writer writer;
    display = writer.write({Group{Face{{strip}}, Face{{other}}}});
    auto identify = [&](qsizetype pos, quint32 face) {
        check(pos > 28, "display plane record");
        qToLittleEndian(face, display.data() + pos - 28);
        qToLittleEndian(std::bit_cast<quint64>(1.), display.data() + pos - 8);
    };
    identify(writer.firstOwner - 16 - 64 - 4, 7);
    identify(display.indexOf(le(4001), writer.firstOwner), 107);
    // Copy the face and its boundary, keeping only the plane and the owner
    // shell in common. Translate the second trim within the same plane.
    auto g = identifiedBody();
    for (int id = 7; id <= 28; ++id) {
        if (id == 9) continue;
        auto n = g.value(id);
        int k = 0;
        for (char field : xt::wire::record(n.type, xt::wire::Schema::V30000).fields) {
            if ((field == 'p' || (field == 'd' && !k)) && n.values[k] >= 7 && n.values[k] != 9)
                n.values[k] += 100;
            k += xt::wire::width(field);
        }
        if (n.type == 29) n.values[5] += .05;
        if (n.type == 30 || n.type == 31) n.values[7] += .05;
        if (n.type == 133) { n.values[8] += .05; n.values[11] += .05; }
        g.insert(id + 100, n);
    }
    g[7].values[4] = g[7].values[12] = 107;
    g[107].values[3] = g[107].values[11] = 7;
    auto read = [&]{ return sldprt::buildIndex(path, *open(g), {}); };
    const auto detached = read();
    check(detached && detached->nodes[1][1].features.isEmpty(), "unproved shared-plane link");
    g[7].values[9] = g[7].values[10] = 107;
    g[107].values[9] = g[107].values[10] = 7;
    const auto linked = read();
    check(linked && linked->nodes[1][0].features.size() == 7 && linked->nodes[1][1].features.size() == 7
          && linked->nodes[1][1].features.first().source == 107, "independent shared-plane trims");
    g[107].values[10] = 0;
    check(!read(), "one-way shared-plane link");
}

ImportResult publish(const QString& path, const Document& base) {
    ImportPolicy policy([] { return MemorySample{16ull<<30, 10ull<<30, 128ull<<20}; },
                        [] { return Pressure::Normal; }, [] { return false; }, [](QString){});
    return indexSldprt(path, base, policy);
}

void curvedControls(const QString& path, const auto& open, QByteArray& display) {
    using namespace sldtest::mesh_detail;
    using sldprt::Kind;
    using sldprt::buildIndex;
    const Point left{0,0,0}, right{.03f,0,0}, mid{.015f,-.015f,0};
    auto mesh = [&](const Face& face, quint32 type, double z, double radius, double angle = 0.) {
        Writer writer;
        display = writer.write({Group{face}});
        const auto surface = writer.firstOwner - 16 - 64 - 4;
        auto real = [&](int offset, double value) {
            qToLittleEndian(std::bit_cast<quint64>(value), display.data() + surface + offset);
        };
        qToLittleEndian<quint32>(7, display.data() + surface - 28);
        real(-8, 1.);
        qToLittleEndian(type, display.data() + surface);
        real(4, .015);
        real(20, z);
        real(52, radius);
        real(60, angle);
    };
    auto read = [&](const xt::Nodes& g) {
        return buildIndex(path, *open(g), {});
    };
    auto features = [&](const xt::Nodes& g, Kind kind) {
        const auto index = read(g);
        check(index && !index->nodes[1][0].features.isEmpty(), "missing analytic surface");
        const auto result = index->nodes[1][0].features;
        check(result.front().kind == kind, "unexpected analytic surface");
        return result;
    };
    auto count = [](const auto& items, Kind kind) {
        return std::count_if(items.begin(), items.end(), [&](const auto& f){ return f.kind == kind; });
    };
    auto triangle = [](double x, double z) {
        auto g = identifiedBody();
        g[24] = {29,{24,0,21,0,23,x,0,z}};
        return g;
    };

    // A reference radius of zero denotes the apex. Both generator edges and
    // the circular trim must survive a metre-to-millimetre conversion.
    const double c = std::sqrt(.5), half = std::numbers::pi / 4.;
    const Face coneFace{{Strip{mid,right,left,{.015f,0,-.015f}}}};
    mesh(coneFace, 4003, -.015, 0., half);
    auto cone = triangle(.015, -.015);
    cone[9] = {52,{9,0,7,0,0,0,'+',.015,0,-.015,0,0,1,0,c,c,1,0,0}};
    cone[26] = {30,{26,0,11,27,25,0,'+',.03,0,0,-c,0,-c}};
    cone[27] = {30,{27,0,12,0,26,0,'+',.015,0,-.015,-c,0,c}};
    const auto cf = features(cone, Kind::Cone);
    check(cf.front().radius == 0. && std::abs(cf.front().semiAngle - half) < 1.e-12
          && count(cf,Kind::Vertex) == 3 && count(cf,Kind::Line) == 2 && count(cf,Kind::Circle) == 1,
          "cone apex, generators and trim");
    auto invalid = cone;
    invalid[9].values[14] = invalid[9].values[15] = .5;
    check(!read(invalid), "non-unit cone angle");
    invalid = cone;
    invalid[9].values[12] = -1;
    check(!read(invalid), "opposite cone nappe");
    mesh(coneFace, 4003, -.015, 0., half + .01);
    check(!read(cone), "display cone angle mismatch");

    // The original spherical diameter differs from that of its circular
    // boundary. A chord between on-sphere vertices is not a line edge.
    const Face sphereFace{{Strip{mid,right,left,{.015f,0,.005f}}}};
    mesh(sphereFace, 4004, -.020, .025);
    auto sphere = triangle(.015, .005);
    sphere[9] = {53,{9,0,7,0,0,0,'+',.015,0,-.020,.025,0,0,1,1,0,0}};
    const auto sf = features(sphere, Kind::Sphere);
    check(sf.front().radius == 25. && count(sf,Kind::Circle) == 1 && count(sf,Kind::Line) == 0,
          "sphere and section circle");
    mesh(sphereFace, 4004, -.020, .015);
    check(!read(sphere), "display sphere radius mismatch");
    mesh(sphereFace, 4004, -.020, .025);
    sphere[7].values[5] = 0;
    check(!read(sphere), "unlinked loop is not a whole sphere");
    // A complete sphere can legitimately lack a loop. Exercise the same
    // index publication and diameter measurement as the application.
    for (int id = 8; id <= 28; ++id) if (id != 9) sphere.remove(id);
    for (int k : {20,21,25,26}) sphere[4].values[k] = 0;
    const Point east{.04f,0,-.02f}, west{-.01f,0,-.02f}, north{.015f,.025f,-.02f},
                south{.015f,-.025f,-.02f}, up{.015f,0,.005f}, down{.015f,0,-.045f};
    mesh(Face{{Strip{east,up,north,west,down,south,east},
               Strip{north,down,east}, Strip{south,up,west}, Strip{east,up,south}}}, 4004, -.020, .025);
    const auto published = publish(path, *open(sphere));
    check(published.document && published.document->hasSldprtIndex(), "untrimmed sphere");
    const auto ball = sldprt::entity(*published.document, 1, 0, 0, SnapKind::Original);
    const auto diameter = measure(*published.document, MeasureMode::Diameter, ball);
    check(diameter.ok() && std::abs(diameter.value - 50.) < 1.e-8, "source spherical diameter");

    // Torus parallel and meridian are independent analytic circles.
    const Point top{.027f,0,.003f};
    const Face torusFace{{Strip{mid,right,left,top}, Strip{right,{.0288f,0,.0024f},top}}};
    mesh(torusFace, 4005, 0., .012);
    auto torus = triangle(.027, .003);
    torus[9] = {54,{9,0,7,0,0,0,'+',.015,0,0,0,0,1,.012,.003,1,0,0}};
    torus[26] = {31,{26,0,11,27,25,0,'+',.027,0,0,0,-1,0,1,0,0,.003}};
    const auto tf = features(torus, Kind::Torus);
    check(tf.front().radius == 12. && tf.front().minorRadius == 3.
          && count(tf,Kind::Circle) == 2 && count(tf,Kind::Line) == 0, "torus and circular sections");
    invalid = torus;
    invalid[9].values[14] = .004;
    check(!read(invalid), "torus tube does not match mesh");
    invalid[9].values[13] = .007;
    invalid[9].values[14] = .008;
    mesh(torusFace, 4005, 0., .007);
    check(!read(invalid), "self-intersecting torus");

    // A saved strip can split a local chord into several straight pieces.
    // Join duplicates only on this face. Neither an off-line sample, a
    // disconnected endpoint nor a diameter can explain a placement error.
    auto cylinder = triangle(.03, .015);
    cylinder[9] = {51,{9,0,7,0,0,0,'+',.015,0,0,0,0,1,.015,1,0,0}};
    cylinder[26] = {30,{26,0,11,27,25,0,'+',.03,0,0,0,0,1}};
    const Point high{.03f,0,.015f}, near{.015f + .015f * 12/13, -.015f * 5/13, 0};
    auto interpolate = [&](float t) -> Point {
        return {right[0] + (near[0] - right[0])*t, near[1]*t, 0};
    };
    const auto a = interpolate(.25f), b = interpolate(.75f);
    Face split{{Strip{right,high,a},Strip{a,high,b,near},Strip{near,high,mid,left}}};
    mesh(split, 4002, 0., .015);
    const auto cy = features(cylinder, Kind::Cylinder);
    check(cy.front().radius == 15. && count(cy,Kind::Vertex) == 3 && count(cy,Kind::Circle) == 1,
          "verified split chord");
    split.strips[1][2][2] = .0001f;
    mesh(split, 4002, 0., .015);
    check(!read(cylinder), "non-collinear subdivision");
    mesh(Face{{Strip{right,high,mid},Strip{a,high,near},Strip{near,high,mid,left}}}, 4002, 0., .015);
    check(!read(cylinder), "disconnected subdivision");
    mesh(Face{{Strip{right,high,{.015f,0,0},left},Strip{mid,right,left}}}, 4002, 0., .015);
    check(!read(cylinder), "diameter is not a local subdivision");
}

QVector<sldtest::fixture::Member> planeMembers(const QByteArray& history, const sldprt::GeometryStreams& cfg,
                                              const sldtest::mesh_detail::Strip& strip) {
    using namespace sldtest::mesh_detail;
    Writer writer;
    const bool modern = cfg.layoutVersion == 18000;
    writer.version = cfg.layoutVersion;
    auto display = writer.write({Group{Face{{strip}}}});
    // Face identity, then a plane normal. Writer emits a fixed 64-byte
    // parameter block and an empty edge directory before the owner.
    const auto identity = writer.firstOwner - 16 - 64 - 4 - 24 - 4;
    qToLittleEndian<quint32>(7, display.data() + identity);
    if (modern) qToLittleEndian<quint32>(7, display.data() + writer.firstRepeatedId);
    qToLittleEndian(std::bit_cast<quint64>(1.), display.data() + identity + 4 + 16);
    auto members = sldtest::fixture::part(display, cfg.layoutVersion);
    members[0].plain = cfg.configManager;
    members[2].plain = history;
    if (modern) members[4].plain.replace(0, 4, cfg.displayStamp);
    using sldtest::fixture::Member;
    members.append(Member{"ModelStamps", cfg.modelStamps});
    members.append(Member{"Header2", "same"});
    members.append(Member{"Contents/Config-0-ModelHeader", "same"});
    members.append(Member{"Config-0-FeatureBodies/LocalBodies", {}});
    return members;
}

#include "EditControls.h"
#include "LegacyIndex.h"

// The fixture has a 30 mm semicircle. No computed dimension is copied to
// the reference column. Test the persisted sheet and reject stale values.
void referenceControls(const QString& path, const Document& doc, const Entity& circle) {
    namespace ref = sldtest::reference;
    auto row = ref::row(doc,ref::arc,circle);
    const auto blank = ref::sheet(doc,{row});
    ref::write(path,blank);
    reject([&] { ref::write(path,blank); });
    check(ref::read(path) == blank, "reference template changed on disk");
    reject([&] { ref::verify(doc,blank); });
    row["tolerance"] = 1.e-8;
    row["expected"] = 15.*std::numbers::pi;
    auto filled = ref::sheet(doc,{row});
    ref::write(path+".filled",filled);
    check(ref::verify(doc,ref::read(path+".filled")) == 1, "synthetic reference rejected");
    reject([&] { ref::verify(doc,ref::sheet(doc,{row,row})); });
    filled["sha256"] = "different";
    reject([&] { ref::verify(doc,filled); });
    auto changed = [&](const QString& key, QJsonValue value) {
        auto other = row;
        other[key] = value;
        reject([&] { ref::verify(doc,ref::sheet(doc,{other})); });
    };
    changed("expected", 47.);
    changed("tolerance", 0.);
    changed("unit", "deg");
    auto input = row.value("inputs").toArray().first().toObject();
    input["source"] = -1;
    changed("inputs", QJsonArray{input});
    input["node"] = -1;
    changed("inputs", QJsonArray{input});
}

void indexControl(const QByteArray& history, const sldprt::GeometryStreams& cfg) {
    using sldprt::buildIndex;
    const bool modern = cfg.layoutVersion == 18000;
    auto members = planeMembers(history, cfg, {{.015f,-.015f,0}, {.03f,0,0}, {0,0,0}, {0,.04f,0}});
    const auto display = members[5].plain;
    QTemporaryDir dir;
    check(dir.isValid(), "temporary directory");
    const auto path = dir.filePath("control.SLDPRT");
    auto open = [&](const xt::Nodes& graph) {
        members.last().plain = le(1) + entry('A',section(encodeBody(graph, modern)), modern);
        const auto data = sldtest::fixture::pack(members);
        QFile file(path);
        check(file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size(),
              "write identified control");
        file.close();
        auto result = importSldprt(path, 91);
        if (!result.document) throw std::runtime_error(
            QStringLiteral("display %1: %2").arg(cfg.layoutVersion).arg(result.error).toStdString());
        check(!result.document->hasSldprtIndex(), "display snapshot");
        return result.document;
    };
    const auto original = identifiedBody();
    const auto displayDoc = open(original);
    const auto indexed = publish(path, *displayDoc);
    check(indexed.document && indexed.document->hasSldprtIndex() && !displayDoc->hasSldprtIndex(),
          "serial index publication");
    const auto& doc = *indexed.document;
    const auto verifySource = [&](const xt::Nodes& nodes) {
        const std::function<bool()> stop;
        const xt::Geometry graph(nodes,1000.,stop);
        k0::Accuracy audit;
        audit.beginBody(doc,graph);
        audit.inspect(doc,graph,7,1,0,displayDoc->sldprt->saved.at(0).faces.at(0));
        const auto report = audit.report(doc);
        check(report["uses"].toInt() == 7 && report["measurements"].toInt() > 0, "missing source checks");
    };
    const auto records = k0::decodeBody(encodeBody(original,modern), modern ? "3601000" : "3000000",
                                        {}, cfg.layoutVersion);
    verifySource(records);
    auto different = records;
    different[28].values[16] += 1.e-6;
    reject([&] { verifySource(different); });
    different = records;
    different[19].values[6] = 1.e-5;
    reject([&] { verifySource(different); });
    const auto& face = doc.sldprt->index->nodes.at(1).at(0);
    check(face.begin == 0 && face.end == 2 && face.features.size() == 7, "indexed plane and boundaries");
    for (int i = 0; i < face.features.size(); ++i) {
        const auto& f = face.features[i];
        const auto e = sldprt::entity(doc,1,0,i,SnapKind::Original);
        check(sldprt::owns(doc,e) && !sldprt::owns(*displayDoc,e), "original binding");
        if (f.source == 10) {
            referenceControls(dir.filePath("reference.json"),doc,e);
            const auto dia = measure(doc,MeasureMode::Diameter,e);
            check(dia.ok() && std::abs(dia.value - 30.) < 1.e-8 &&
                  std::abs(f.last - f.first - std::numbers::pi) < 1.e-12, "trimmed circle");
        } else if (f.source == 11 || f.source == 12) {
            const auto length = measure(doc,MeasureMode::EdgeLength,e);
            check(length.ok() && std::abs(length.value - (f.source == 11 ? 50. : 40.)) < 1.e-8,
                  "finite source line");
        }
    }
    auto interrupted = [&](sldprt::Context ctx, ImportError code) {
        try { buildIndex(path, *displayDoc, ctx); }
        catch (const sldprt::Failure& e) { check(e.code == code, "interruption classification"); return; }
        throw std::runtime_error("interrupted index accepted");
    };
    int calls = 0;
    interrupted({[&]{return ++calls > 5;}, {}, {}}, ImportError::Cancelled);
    interrupted({{}, {}, [](quint64 extra){return !extra;}}, ImportError::ResourceLimit);
    for (auto [id, field, value] : {std::tuple{43,0,2.}, {53,0,0.}, {7,0,99.},
                                   {4,9,1.}, {9,9,.001}, {8,4,8.}}) {
        auto graph = original;
        graph[id].values[field] = value;
        check(!buildIndex(path,*open(graph),{}), "invalid body, face, placement, unit or loop");
    }
    auto ambiguous = original;
    ambiguous[60] = original.value(42);
    check(!buildIndex(path,*open(ambiguous),{}), "duplicate identity");
    for (auto [id, field, value] : {std::tuple{25,15,5.}, {10,2,.00001}, {19,6,.00001},
                                   {28,16,.012}, {16,4,21.}}) {
        auto graph = original;
        graph[id].values[field] = value;
        const auto partial = buildIndex(path,*open(graph),{});
        check(partial && !partial->nodes[1][0].features.empty(), "unaffected surface");
        for (const auto& f : partial->nodes[1][0].features)
            check(f.source != 10, "unverified trim or tolerant edge accepted");
    }
    auto noFlag = original;
    for (int i = 50; i <= 53; ++i) noFlag.remove(i);
    const auto unflagged = publish(path, *open(noFlag));
    check(bool(unflagged.document) == modern, "inclusion flag policy");
    if (modern) {
        check(unflagged.document->hasSldprtIndex(), "modern membership");
        members[4].plain.replace(0, 4, le(12));
        check(!buildIndex(path, *open(noFlag), {}), "wrong active display stamp");
        members[4].plain.replace(0, 4, cfg.displayStamp);
        noFlag.remove(42);
        check(!buildIndex(path, *open(noFlag), {}), "missing identity");
    } else {
        sharedPlaneControls(path, open, members[5].plain);
        curvedControls(path, open, members[5].plain);
    }
    members[5].plain = display;
    members[2].plain = history + 'x';
    check(!buildIndex(path,*open(original),{}), "unknown history");
    members[2].plain = history;
    members[0].plain = cfg.configManager + 'x';
    check(!buildIndex(path,*open(original),{}), "extra configuration data");
    interrupted({}, ImportError::InvalidInput);
    editControls(path, history, cfg);
}
} // namespace

int main() {
    try {
        controls();
        cylinderControl();
        wire36001Controls();
        legacyWireControls();
        legacyIndexControls();
        indexControl(historyControl(), configurationControl());
        indexControl(history36001Control(), configuration36001Control());
        std::puts("Neutral controls, placement, measurement, history and rejection tests passed");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
    } catch (...) {
        std::fputs("Unexpected control failure\n", stderr);
    }
    return 1;
}
