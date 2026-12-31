#include "cad/SldprtNeutral.h"
#include "cad/SldprtHistory.h"
#include "cad/XtSchema.h"

#include <zlib.h>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <optional>

namespace rcv::sldprt::neutral {
using namespace rcv::xt;

const xt::Node& at(const xt::Nodes& data, int ref, int type) {
    const auto pos = data.constFind(ref);
    check(pos != data.cend() && (!type || pos->type == type), "unexpected node reference");
    return pos.value();
}

// Inspect only attributes directly owned by the section's root BODY.
// 36001 can omit the legacy inclusion flag. Membership still requires the
// active configuration stamp and an exhaustive display/body/face bijection.
int atomId(const xt::Nodes& data, int layoutVersion) {
    std::optional<int> id, included;
    for (const auto& a : data) {
        if (a.type != 81 || a.ref(2) != 1) continue;
        const auto& def = at(data, a.ref(1), 80);
        const auto& chars = at(data, def.ref(1), 79).values;
        if (chars.size() > 64) continue;
        QByteArray key;
        for (const double c : chars) {
            check(c >= 0 && c <= 255 && std::trunc(c) == c, "invalid attribute name");
            key.append(char(int(c)));
        }
        if (key != "ATOM_ID_2001" && key != "BODY_IN_LIGHTWEIGHT_PERM") continue;
        check(a.values.size() == 9 && !a.ref(7), "attribute shape");
        const auto& scalar = at(data, a.ref(8), 82);
        check(scalar.values.size() == 1, "integer attribute");
        auto& value = key == "ATOM_ID_2001" ? id : included;
        check(!value, "ambiguous attribute");
        value = scalar.ref(0);
    }
    check((layoutVersion == 6000 || layoutVersion == 11000 || layoutVersion == 18000) && id && *id > 0 &&
          (included ? *included == 1 : layoutVersion == 18000), "unconfirmed active body");
    return *id;
}

void checkConfiguration(const rcv::sldprt::GeometryStreams& streams) {
    const bool modern = streams.layoutVersion == 18000;
    const bool legacy = streams.layoutVersion == 6000;
    check(legacy || modern || streams.layoutVersion == 11000, "unsupported configuration layout");
    // CFB has one configuration and no duplicate model header. Its
    // container reader checks the alternate header and lightweight stamp.
    check(streams.sameModelHeader == !legacy, "configuration header mismatch");
    Cursor in(streams.configManager), stamps(streams.modelStamps);
    auto archiveClass = [&](QByteArrayView name) {
        check(in.le16() == 65535 && in.le16() == 1 && in.le16() == name.size() &&
              in.take(name.size()) == name, "configuration class");
    };
    archiveClass("dmConfigMgrHeader_c");
    check(in.le16() == 1, "multiple configurations");
    archiveClass("dmConfigHeader_c");
    check(in.le32() == 1, "inactive configuration");
    in.wide();
    stamps.le32();
    const auto active = stamps.le32();
    check(!in.le32() && in.le32() == active, "configuration stamp");
    if (modern || legacy) {
        // The saved display and active model configuration must belong to
        // the same update. No geometry is selected by a name or ordinal.
        Cursor display(streams.displayStamp);
        check(stamps.size() == 4 && active && display.le32() == active && display.empty(),
              "display configuration stamp");
    }
    in.wide(true);
    in.take(8);
    in.wide(true);
    in.wide(true);
    check(in.size() == (legacy ? 8 : modern ? 24 : 16), "unknown configuration trailer");
}

int Cursor::index() {
    const int r = std::bit_cast<qint16>(be16());
    check(r && r != -32768, "invalid pointer");
    if (r > 0) return r - 1;
    const int q = be16();
    check(q > 0 && q <= 32767, "invalid extended pointer");
    return 32767 * q - r - 1;
}

double Cursor::real() {
    const double n = std::bit_cast<double>(qFromBigEndian<quint64>(take(8).data()));
    check(std::isfinite(n), "non-finite number");
    return n == -3.14158e13 ? std::numeric_limits<double>::quiet_NaN() : n;
}

std::string_view Cursor::word() {
    const auto s = take(u8());
    return {s.data(), size_t(s.size())};
}

QByteArrayView Cursor::wide(bool allowEmpty) {
    check(take(3) == QByteArrayView("\xff\xfe\xff", 3), "missing wide name");
    quint32 length = u8();
    if (length == 255) {
        length = le16();
        if (length == 65535) length = le32();
    }
    check((allowEmpty || length) && length <= 65535, "invalid wide string length");
    return take(2 * length);
}

QByteArray inflateSection(Cursor& source, qint64& total, const Context& ctx) {
    constexpr qint64 MiB = 1024 * 1024;
    static const auto tag = QByteArray::fromHex("231dd571da8148a2a85898b21b89ef99");
    Cursor in(source.take(source.le32()));
    check(in.take(16) == tag, "unsupported compression framing");
    QByteArray out;
    int chunks = 0;
    while (in.size() > 8) {
        const qint64 plain = in.le32(), packed = in.le32();
        check(plain && packed && ++chunks <= 16384 && plain <= 64 * MiB - out.size()
              && total >= 0 && total <= 512 * MiB - plain, "section budget");
        const auto data = in.take(packed);
        const auto base = out.size();
        ctx.check(base + plain);
        out.resize(base + plain);
        total += plain;
        uLongf output = uLongf(plain);
        uLong input = uLong(packed);
        check(uncompress2(reinterpret_cast<Bytef*>(out.data() + base), &output,
                          reinterpret_cast<const Bytef*>(data.data()), &input) == Z_OK
              && input == uLong(packed) && output == uLongf(plain), "invalid zlib member");
    }
    check(chunks && in.size() == 8 && !in.le32() && !in.le32(), "missing section end");
    return out;
}

QByteArray header(Cursor& in, QByteArrayView kind, int layoutVersion) {
    const bool legacy = layoutVersion == 6000;
    check(legacy || layoutVersion == 11000 || layoutVersion == 18000, "unsupported geometry layout");
    check(in.take(4) == QByteArrayView("PS\0\0", 4), "neutral flag");
    QByteArray prefix = ": TRANSMIT FILE ";
    if (!kind.empty()) prefix += "(" + kind.toByteArray() + ") ";
    prefix += "created by modeller version ";
    const auto desc = in.take(in.be16());
    check(desc.startsWith(prefix), "unexpected transmit kind");
    const auto version = desc.sliced(prefix.size());
    check(!version.isEmpty() && version.size() <= 16, "missing modeller version");
    for (auto digit : version) check(digit >= '0' && digit <= '9', "invalid modeller version");
    const auto name = in.take(in.be32());
    const bool modern = layoutVersion == 18000;
    if (legacy) check(version.size() == 7 && version.startsWith("24"), "unsupported legacy modeller family");
    if (modern) check(version.size() == 7 && version.startsWith("36"), "unsupported modeller family");
    const auto suffix = legacy ? "_20000_13006" : modern ? "_36001_13006" : "_30000_13006";
    check(name == "SCH_" + version.toByteArray() + suffix, "unsupported schema");
    check(in.be16() == (legacy ? 189 : modern ? 231 : 205) && in.be32() == 0, "type or user field size");
    return version.toByteArray();
}

namespace {
void field(Cursor& in, QVector<double>& values, char code) {
    constexpr double unset = std::numeric_limits<double>::quiet_NaN();
    switch (code) {
    case 'p': values.append(in.index()); break;
    case 'c': case 'u': values.append(in.u8()); break;
    case 'l': {
        const int flag = in.u8();
        check(flag <= 1, "logical value");
        values.append(flag);
        break;
    }
    case 'd': case 'n': {
        const auto n = code == 'd' ? std::bit_cast<qint32>(in.be32()) : std::bit_cast<qint16>(in.be16());
        values.append(n == -32764 ? unset : double(n));
        break;
    }
    case 'w': values.append(in.be16()); break;
    case 'f': case 'i': case 'v': case 'h':
        for (int j = 0; j < wire::width(code); ++j) values.append(in.real());
        break;
    default: throw std::runtime_error("unknown field");
    }
}

// In SCH_20000 only BODY carries edits among the records that differ
// from the 30000 profile. The four appended fields belong to index maps.
void declaration20000(Cursor& in, int type) {
    if (type != 12) {
        check(in.u8() == 255, "unexpected legacy field declaration");
        return;
    }
    check(in.u8() == 27 && in.take(23) == "CCCCCCCCCCCCCCCCCCCCCCC", "legacy BODY fields");
    auto append = [&](std::string_view name, int target) {
        check(in.u8() == 'A' && in.word() == name && in.be16() == target && !in.index(),
              "legacy BODY map declaration");
    };
    append("index_map_offset",0);
    check(in.word() == "d", "legacy BODY offset type");
    append("index_map",82);
    append("node_id_index_map",82);
    append("schema_embedding_map",82);
    check(in.u8() == 'Z', "legacy BODY terminator");
}

// SCH_36001 changes three supported LocalBodies records. Verify the complete
// edit sequence before reading any fields. Other records must carry the same
// declaration as the supported 30000 profile, including its typed pointers.
bool changedRecord(int type) { return type == 12 || type == 19 || type == 80; }

void declaration36001(Cursor& in, int type) {
    auto codes = [&](QByteArrayView expected) {
        check(in.take(expected.size()) == expected, "schema edits");
    };
    auto field = [&](char operation, std::string_view name, int target, int extent = 0) {
        check(in.u8() == operation && in.word() == name && in.be16() == target &&
              in.index() == extent, "schema field declaration");
    };
    if (type == 12) {
        check(in.u8() == 36, "BODY fields");
        codes("CCC");
        field('I', "lattice", 222);
        codes("CCC");
        field('I', "mesh", 1006);
        field('I', "polyline", 1008);
        codes("CCCCCCCD");
        field('I', "owner", 1040);
        codes("CCC");
        field('I', "boundary_lattice", 222);
        codes("CCC");
        field('I', "boundary_mesh", 1006);
        field('I', "boundary_polyline", 1008);
        codes("CCC");
        field('A', "index_map_offset", 0);
        check(in.word() == "d", "BODY offset type");
        field('A', "index_map", 82);
        field('A', "node_id_index_map", 82);
        field('A', "schema_embedding_map", 82);
        field('A', "child", 12);
        field('A', "lowest_node_id", 0);
        check(in.word() == "d", "BODY ID type");
        field('A', "mesh_offset_data", 206);
    } else if (type == 19) {
        check(in.u8() == 9, "REGION fields");
        codes("CCCCCC");
        field('I', "frame", 230);
        codes("C");
        field('A', "owner", 12);
    } else {
        check(type == 80 && in.u8() == 7, "attribute definition fields");
        codes("CCCCCD");
        field('I', "legal_owners", 0, 17);
        check(in.word() == "l", "attribute owner flags");
        codes("C");
    }
    codes("Z");
}

constexpr auto schema = wire::Schema::V30000;
wire::Record profile(int type, bool ghost, int layoutVersion = 11000) {
    if (layoutVersion == 6000) {
        if (ghost && type == 101) return {"ppppppplppdddpp"};
        if (type == 12) return {"dpppppp" "ffpppupuu" "ppppppp" "dppp"};
        if (type == 19) return {"dpppppc"};
        if (type == 38) return {"dpppppcppppp"};
        if (type == 41) return {"c", 'h'};
        if (type == 86) return {"", 'v'};
        if (type == 163) return {"vvcfffff"};
        if (type == 184) return {"vvvcffff"};
    }
    if (ghost && type == 101) return {"ppppppppplppdddpp"};
    if (layoutVersion == 18000) {
        if (type == 12) return {"dppppppppp" "ffpppupuu" "pppppppppp" "dppppdp"};
        if (type == 19) return {"dppppppcp"};
        if (type == 80) return {"ppduuuuuuuup" "lllllllllllllllll", 'u'};
    }
    return wire::record(type, schema);
}

// Keep all existing ownership links. Insert nulls only at the positions
// of fields absent in 20000 so the common topology validator and geometry
// reader see the same offsets as in 30000.
void normalize20000(Node& node) {
    auto& v = node.values;
    switch (node.type) {
    case 101: v.insert(7, 2, 0.); break; // WORLD mesh and polyline
    case 12:
        v.insert(6, 2, 0.);  // mesh and polyline
        v.insert(22, 2, 0.); // boundary mesh and polyline
        v.append(0.);        // child
        v.append(std::numeric_limits<double>::quiet_NaN()); // lowest node ID unspecified
        break;
    case 19: v.append(0.); break;       // additional REGION owner
    case 38: v.append(0.); break;       // intersection data
    case 41: v.insert(1, 0.); break;    // term_use
    }
}

// The legacy writer can attach extra numeric data to attributes and
// spline descriptors. None of these leaf records defines a selectable
// primitive. Verify their incoming references before using the common
// graph validator. Preserve the native tags in the resulting graph.
bool legacyLeaf(int type) {
    return type == 86 || type == 87 || type == 163 || type == 184;
}

void validateLeaves(const Nodes& nodes, const QVector<int>& leaves, const Context& ctx) {
    QSet<int> owned;
    int visited = 0;
    for (const auto& node : nodes) {
        if (!(++visited & 2047)) ctx.check();
        if (legacyLeaf(node.type)) continue;
        const auto spec = wire::record(node.type, schema);
        auto reference = [&](int i) {
            if (!(i & 8191) && i) ctx.check();
            const auto id = node.ref(i);
            if (!id) return;
            const auto target = nodes.constFind(id);
            if (target == nodes.cend() || !legacyLeaf(target->type)) return;
            if (target->type == 86 || target->type == 87) {
                check(node.type == 81 && i >= 7, "unexpected triple attribute owner");
                const auto& def = at(nodes, node.ref(1), 80);
                // The 14 logical owner flags end at 25. Only accept
                // the observed class 5 triples for the new 86 profile.
                if (target->type == 86) check(def.ref(26 + i - 7) == 5, "triple attribute definition");
            } else {
                check((target->type == 163 && node.type == 125 && i == 21) ||
                      (target->type == 184 && node.type == 135 && i == 1), "unexpected legacy attachment");
            }
            owned.insert(id);
        };
        int i = 0;
        for (char code : spec.fields) {
            if (code == 'p') reference(i);
            i += wire::width(code);
        }
        if (spec.array == 'p')
            for (; i < node.values.size(); ++i) reference(i);
    }
    check(owned.size() == leaves.size(), "unattached legacy record");
    for (int id : leaves) {
        const auto& n = at(nodes,id);
        if (n.type == 86 || n.type == 87) {
            check(!n.values.empty() && n.values.size() % 3 == 0, "invalid legacy triple array");
            for (qsizetype i = 0; i < n.values.size(); ++i) {
                if (!(i & 8191)) ctx.check();
                check(std::isfinite(n.values[i]), "unset legacy triple field");
            }
        } else {
            const int sign = n.ref(n.type == 163 ? 6 : 9);
            check(sign == '+' || sign == '-', "invalid legacy direction flag");
        }
    }
}

// Restore the common graph offsets only after checking that no new spatial
// dependency is present. The extended legal-owner mask contains metadata,
// never pointers. Its logical values were checked during field decoding.
void normalize36001(Node& node) {
    auto& v = node.values;
    if (node.type == 12) {
        check(!node.ref(3) && !node.ref(20) && !node.ref(35), "unsupported lattice or mesh offset");
        v.remove(35);
        v.remove(20);
        v.remove(3);
    } else if (node.type == 19) {
        check(!node.ref(6), "unsupported region frame");
        v.remove(6);
    } else if (node.type == 80) {
        v.remove(26, 3);
    }
}

Nodes readRecords(Cursor& in, bool ghost, const Context& ctx, int layoutVersion) {
    const bool modern = layoutVersion == 18000, legacy = layoutVersion == 6000;
    // Type 204 remains the last supported node. The newer schema declares
    // further types, but any actual record of one of them must be rejected.
    std::array<bool, 205> declared{};
    Nodes nodes;
    qint64 available = 8'000'000;
    for (;;) {
        if (!(nodes.size() & 2047)) ctx.check(nodes.empty() ? 0 : 1 << 20);
        const int type = in.be16();
        if (type == 1) {
            check(in.index() == 0 && in.empty(), "invalid end");
            break;
        }
        check(type > 1 && type < int(declared.size()) && (!legacy || type <= 189), "unsupported node type");
        check(nodes.size() < 500'000, "node limit");
        const auto spec = profile(type, ghost, layoutVersion);
        if (ghost) check(nodes.size() < 12, "ghost record limit");
        if (type == 101) {
            check(!declared[type] && nodes.empty(), "unexpected WORLD");
            history::declaration(in,layoutVersion);
            declared[type] = true;
        } else if (!declared[type] && legacy &&
                   (type == 12 || type == 19 || type == 38 || type == 41 || legacyLeaf(type))) {
            declaration20000(in,type);
            declared[type] = true;
        } else if (!declared[type] && modern && changedRecord(type)) {
            declaration36001(in, type);
            declared[type] = true;
        } else if (!declared[type]) {
            wire::declaration(type, schema, in.u8(), [&] {
                const auto token = in.u8();
                // Type 204 ends with a binary logical, not a text flag.
                if (type == 204) check(token == 1, "variable transmit flag");
                return type == 204 ? 'T' : char(token);
            }, [&] { return in.word(); },
            [&](int cls, int extent) { return in.be16() == cls && in.index() == extent; });
            declared[type] = true;
        }
        const qint64 count = spec.array ? in.be32() : 0;
        const int id = in.index();
        check(id && !nodes.contains(id), "duplicate or zero index");
        qint64 size = count * wire::width(spec.array);
        for (char c : spec.fields) size += wire::width(c);
        check(count <= 2'000'000 && size <= available && size <= in.size(), "field limit");
        if (size > 8192) ctx.check(quint64(size) * sizeof(double));
        available -= size;
        Node node{type, {}};
        node.values.reserve(size);
        for (char c : spec.fields) field(in, node.values, c);
        for (qint64 j = 0; j < count; ++j) {
            if (j && !(j & 8191)) ctx.check();
            field(in, node.values, spec.array);
        }
        if (legacy) normalize20000(node);
        if (modern) normalize36001(node);
        nodes.insert(id, std::move(node));
    }
    return nodes;
}
} // namespace

// Exclude only a positively identified point-only reference partition. A
// sheet, wire, dangling reference or different profile needs further study.
void verifyPointGhost(Cursor& in, const Context& ctx, int layoutVersion) {
    check(layoutVersion == 6000 || layoutVersion == 11000, "unsupported ghost layout");
    const auto nodes = readRecords(in, true, ctx, layoutVersion);
    QHash<int, int> ids;
    for (auto it = nodes.cbegin(); it != nodes.cend(); ++it) {
        const int type = it->type;
        switch (type) {
        case 101: case 12: case 13: case 19: case 18: case 29:
        case 70: case 74: case 79: case 80: case 81: case 82: break;
        default: throw std::runtime_error("unverified ghost geometry");
        }
        check(!ids.contains(type), "ambiguous ghost");
        ids.insert(type, it.key());
        const auto spec = profile(type, true);
        auto reference = [&](int k) {
            const int id = it->ref(k);
            check(!id || nodes.contains(id), "dangling ghost reference");
        };
        int k = 0;
        for (char c : spec.fields) {
            if (c == 'p') reference(k);
            k += wire::width(c);
        }
        if (spec.array == 'p')
            for (; k < it->values.size(); ++k) reference(k);
    }
    const auto one = [&](int type) -> const Node& {
        const auto it = nodes.constFind(ids.value(type));
        check(it != nodes.cend(), "missing ghost node");
        return it.value();
    };
    check(ids.value(101) == 1 && one(101).ref(2) == ids.value(12) && one(12).ref(15) == 1 &&
          one(12).ref(18) == ids.value(13) && one(13).ref(2) == ids.value(12) &&
          one(13).ref(6) == ids.value(18) && one(18).ref(5) == ids.value(29) &&
          one(29).ref(2) == ids.value(18), "ghost point ownership");
    QByteArray key;
    for (const double c : one(79).values) key.append(char(int(c)));
    const auto& attribute = one(81);
    check(attribute.ref(2) == ids.value(12) && attribute.ref(1) == ids.value(80) &&
          one(80).ref(1) == ids.value(79) && key == "GHOST_REF_BODY_ID_2001" &&
          !attribute.ref(7) && attribute.ref(8) == ids.value(82) && one(82).values.size() == 1,
          "ghost reference tag");
}

Nodes decodeBody(QByteArrayView transmit, QByteArrayView expectedVersion, const Context& ctx,
                 int layoutVersion) {
    Cursor in(transmit);
    check(header(in, {}, layoutVersion) == expectedVersion, "different modeller versions");
    auto nodes = readRecords(in, false, ctx, layoutVersion);
    const auto root = nodes.constFind(1);
    check(root != nodes.cend() && root->type == 12, "missing root body");
    int count = 0;
    QVector<int> leaves;
    for (auto it = nodes.cbegin(); it != nodes.cend(); ++it) {
        if (!(++count & 8191)) ctx.check();
        check(it->type != 10 && it->type != 11 && (it->type != 12 || it.key() == 1), "unexpected body structure");
        if (layoutVersion == 6000 && legacyLeaf(it->type)) leaves.append(it.key());
    }
    if (leaves.empty()) {
        wire::validate(nodes, schema, ctx.cancelled);
    } else {
        validateLeaves(nodes, leaves, ctx);
        // Represent checked, pointer-free numeric attachments as opaque
        // scalar arrays only for the duration of common link validation.
        QVector<int> tags;
        for (int id : leaves) tags.append(std::exchange(nodes[id].type,83));
        wire::validate(nodes, schema, ctx.cancelled);
        for (qsizetype i = 0; i < leaves.size(); ++i) nodes[leaves[i]].type = tags[i];
    }
    return nodes;
}

void forEachBody(QByteArrayView bytes, const Consumer& process, const Context& ctx, int layoutVersion) {
    const bool modern = layoutVersion == 18000;
    check(layoutVersion == 6000 || layoutVersion == 11000 || modern, "unsupported local body layout");
    Cursor source(bytes);
    const quint32 count = source.le32();
    check(count && count < 65535, "body count");
    qint64 total = 0;
    for (quint32 i = 0; i < count; ++i) {
        ctx.check();
        const auto name = source.wide();
        check(!source.le32() && source.u8() == int(modern), "body flags");
        if (modern) check(!source.le32() && !source.le32(), "unsupported body extension");
        Cursor entry(source.take(source.le32()));
        check(!entry.u8(), "body entry kind");
        const QByteArray transmit = inflateSection(entry, total, ctx);
        check(entry.empty(), "unexpected extra body section");
        process(name, transmit);
    }
    check(source.empty(), "trailing local body data");
}
} // namespace rcv::sldprt::neutral
