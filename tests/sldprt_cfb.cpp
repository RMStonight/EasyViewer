#include "SldprtLegacyFixture.h"
#include "cad/SldprtCfb.h"
#include "cad/SldprtNeutral.h"
#include "cad/SldprtContainer.h"

#include <QTemporaryFile>
#include <QtEndian>

#include <zlib.h>

#include <cstdio>
#include <stdexcept>

namespace {
using rcv::ImportError;
using namespace rcv::sldprt;
constexpr quint32 freeId = 0xffffffff, endId = 0xfffffffe;
constexpr auto key = "Contents/DisplayLists__ZLB";

void require(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

void put(QByteArray& b, int i, quint32 v) { qToLittleEndian(v, b.data() + i); }
void put16(QByteArray& b, int i, quint16 v) { qToLittleEndian(v, b.data() + i); }

void name(QByteArray& b, int at, const QByteArray& text) {
    for (int i = 0; i < text.size(); ++i) put16(b, at + i * 2, text.at(i));
    put16(b, at + text.size() * 2, 0);
    put16(b, at + 64, quint16(2 * text.size() + 2));
}

QByteArray compressed(const QByteArray& plain) {
    auto stream = QByteArray::fromHex("231dd571da8148a2a85898b21b89ef99");
    for (const auto& data : {plain.first(701), plain.sliced(701)}) {
        uLongf n = compressBound(data.size());
        QByteArray out(n, Qt::Uninitialized);
        require(compress2(reinterpret_cast<Bytef*>(out.data()), &n,
                          reinterpret_cast<const Bytef*>(data.constData()), data.size(), 6) == Z_OK,
                "fixture compression failed");
        const int i = int(stream.size());
        stream.append(QByteArray(8, 0));
        put(stream, i, quint32(data.size()));
        put(stream, i + 4, quint32(n));
        stream.append(out.first(n));
    }
    return stream + QByteArray(8, 0);
}

// Synthetic CFB with sectors 0..3 for FAT, directory, mini FAT and root.
// Both small and large streams use non-sequential sector numbers.
QByteArray fixture(const QByteArray& payload, int unit = 512) {
    const bool small = payload.size() < 4096;
    const int count = small ? 0 : int((payload.size() + unit - 1) / unit);
    require(!small || payload.size() <= 128, "test payload too long for mini stream");
    QByteArray b((5 + count) * unit, 0);
    b.replace(0, 8, QByteArray::fromHex("d0cf11e0a1b11ae1"));
    put16(b, 24, 62);
    put16(b, 26, unit == 512 ? 3 : 4);
    put16(b, 28, 0xfffe);
    put16(b, 30, unit == 512 ? 9 : 12);
    put16(b, 32, 6);
    put(b, 40, unit == 512 ? 0 : 1);
    put(b, 44, 1);
    put(b, 48, 1);
    put(b, 56, 4096);
    put(b, 60, 2);
    put(b, 64, 1);
    put(b, 68, endId);
    b.replace(80, 432, QByteArray(432, char(0xff)));

    b.replace(unit, unit, QByteArray(unit, char(0xff)));
    put(b, unit, 0xfffffffd);
    for (int i = 1; i <= 3; ++i) put(b, unit + 4 * i, endId);
    const auto entry = [&](int at, const QByteArray& text, char type, quint32 first, quint32 bytes,
                           quint32 child, quint32 left) {
        int i = 2 * unit + 128 * at;
        name(b, i, text);
        b[i + 66] = type;
        b[i + 67] = 1;
        put(b, i + 68, left);
        put(b, i + 72, freeId);
        put(b, i + 76, child);
        put(b, i + 116, first);
        put(b, i + 120, bytes);
    };
    entry(0, "Root Entry", 5, 3, 256, 1, freeId);
    entry(1, "Contents", 1, 0, 0, 3, freeId);
    entry(2, "Meta", 2, 3, 101, freeId, freeId);
    entry(3, "DisplayLists__ZLB", 2, small ? 0 : count + 3, quint32(payload.size()), freeId, 2);
    b.replace(3 * unit, unit, QByteArray(unit, char(0xff)));
    put(b, 3 * unit + 12, 1);
    put(b, 3 * unit + 4, endId);
    b.replace(4 * unit + 192, 64, QByteArray(64, 'a'));
    b.replace(4 * unit + 64, 37, QByteArray(37, 'b'));
    if (small) {
        put(b, 3 * unit, payload.size() > 64 ? 2 : endId);
        auto first = payload.left(64);
        b.replace(4 * unit, first.size(), first);
        if (payload.size() > 64) {
            put(b, 3 * unit + 8, endId);
            b.replace(4 * unit + 128, payload.size() - 64, payload.sliced(64));
        }
    }
    for (int i = 0; i < count; ++i) {
        const int sector = count + 3 - i;
        put(b, unit + 4 * sector, sector == 4 ? endId : sector - 1);
        const auto part = payload.mid(i * unit, unit);
        b.replace((sector + 1) * unit, part.size(), part);
    }
    return b;
}

void inspect(const QByteArray& contents, const auto& check) {
    QTemporaryFile file;
    require(file.open() && file.write(contents) == contents.size() && file.flush(), "fixture I/O");
    check(file);
}

void validatePart(const QByteArray& plain) {
    using namespace sldtest::legacy;
    const auto entries = streams(plain, QByteArray(8200,'x'), "ghost", QByteArray(4000,'y'));
    const auto contents = pack(entries);
    inspect(contents, [&](QFile& f) {
        const auto src = readContainer(f.fileName(), {});
        require(src.storage == Storage::Compound && src.version == 6000 && src.modelVersion == 6000
                && src.canIndex() && src.display == plain, "legacy part import");
        verifySource(f.fileName(), src, {});
        const auto streams = readGeometryStreams(f.fileName(), src, {});
        require(streams.layoutVersion == 6000 && !streams.sameModelHeader &&
                streams.localBodies == entries["Config-0-FeatureBodies/LocalBodies"] &&
                streams.partition == entries["Contents/Config-0-Partition"] && streams.ghost == "ghost" &&
                streams.displayStamp == u32(17), "legacy geometry streams");
        neutral::checkConfiguration(streams);
        auto wrong = src;
        wrong.digest[0] ^= 1;
        try { readGeometryStreams(f.fileName(), wrong, {}); }
        catch (const Failure& e) {
            require(e.code == ImportError::InvalidInput, "different legacy file");
            return;
        }
        throw std::runtime_error("accepted wrong legacy source");
    });

    const auto rejectDisplay = [&](const char* reason, const QByteArray& from, const QByteArray& to, ImportError expected) {
        auto changed = entries;
        const auto value = changed.take(from);
        changed.insert(to,value);
        inspect(pack(changed), [&](QFile& f) {
            try { readContainer(f.fileName(), {}); }
            catch (const Failure& e) {
                require(e.code == expected, reason);
                return;
            }
            throw std::runtime_error(reason);
        });
    };
    rejectDisplay("mixed versions", "Header2", "_MO_VERSION_11000/Test", ImportError::UnsupportedFormat);
    rejectDisplay("other configuration", "Header2", "Contents/Config-1", ImportError::UnsupportedGeometry);
    rejectDisplay("two display streams", "Header2", "Contents/DisplayLists", ImportError::InvalidInput);
    rejectDisplay("missing display data", key, "Contents/Preview", ImportError::UnsupportedGeometry);

    // Invalid geometry metadata must not prevent the original saved mesh opening.
    const auto rejectIndex = [&](const char* reason, auto mutate) {
        auto changed = entries;
        mutate(changed);
        inspect(pack(changed), [&](QFile& f) {
            const auto src = readContainer(f.fileName(), {});
            require(src.display == plain, "lost legacy preview");
            try { readGeometryStreams(f.fileName(), src, {}); }
            catch (const Failure& e) {
                require(e.code == ImportError::UnsupportedGeometry, reason);
                return;
            }
            throw std::runtime_error(reason);
        });
    };
    rejectIndex("missing local bodies", [](auto& e){ e.remove("Config-0-FeatureBodies/LocalBodies"); });
    rejectIndex("missing ghost", [](auto& e){ e.remove("Contents/Config-0-GhostPartition"); });
    rejectIndex("no lightweight stamp", [](auto& e){ e.remove("Contents/Config-0-LWDATA"); });
    rejectIndex("duplicate model header", [](auto& e){ e["Contents/Config-0-ModelHeader"] = e["Header2"]; });
    rejectIndex("alternate encoding", [](auto& e){ e["Config-0-FeatureBodies/LocalBodies__ZLB"] = "other"; });
    rejectIndex("ambiguous display", [](auto& e){ e["Contents/displaylists"] = "other"; });
    rejectIndex("ambiguous bounds", [](auto& e){ e["Contents/Config-0-LWDATA__zlb"] = "other"; });
    rejectIndex("unknown configuration", [](auto& e){ e["Contents/config-1"] = "other"; });
    rejectIndex("unknown version", [](auto& e){ e["_mo_version_6500/Other"] = "other"; });
    rejectIndex("unrecognized header", [](auto& e){ e["Header2"][0] ^= 1; });
    rejectIndex("missing log class", [](auto& e){ e["Header2"].replace("moLogs_c","moLogZ_c"); });
    rejectIndex("short header", [](auto& e){ e["Header2"].chop(1); });
    rejectIndex("extra data", [](auto& e){ e["Header2"] += 'X'; });
    rejectIndex("bad log id", [](auto& e){ e["Header2"].replace(u32(2)+wide("Later"),u32(0)+wide("Later")); });
    rejectIndex("bad handle class", [](auto& e){ e["Header2"].replace(u16(0x8011),u16(0x8010)); });
    rejectIndex("different model update", [](auto& e){ e["Header2"].replace(u32(17),u32(21)); });
    rejectIndex("different save time", [](auto& e){ e["Contents/CMgrHdr2"].back() ^= 1; });
    for (int offset : {0,4,8})
        rejectIndex("different model stamps", [offset](auto& e){ e["ModelStamps"][offset] ^= 1; });
}

// Grow past the header's 109 FAT pointers using one DIFAT sector.
void validateDifat(QByteArray b, const QByteArray& plain, const auto& bad) {
    const int first = int(b.size() / 512 - 1), link = first + 109;
    const int at = (link + 1) * 512;
    b.resize((109 * 128 + 2) * 512, 0);
    b.replace((first + 1) * 512, 110 * 512, QByteArray(110 * 512, char(0xff)));
    put(b, 44, 110);
    put(b, 68, link);
    put(b, 72, 1);
    for (int id = first; id <= link; ++id) {
        const int fatSector = id < 128 ? 0 : first;
        put(b, (fatSector + 1) * 512 + 4 * (id % 128), id == link ? 0xfffffffc : 0xfffffffd);
        if (id < link - 1) put(b, 80 + 4 * (id - first), id);
    }
    put(b, at, link - 1);
    put(b, at + 508, endId);
    inspect(b, [&](QFile& f) { require(Cfb(f, {}).display() == plain, "extended DIFAT"); });
    put(b, at + 508, link);
    bad("DIFAT cycle", b);
    put(b, at + 508, endId);
    put(b, at, first);
    bad("duplicate FAT sector", b);
}

void run() {
    QByteArray data(12345, Qt::Uninitialized);
    quint32 n = 17;
    for (auto& c : data) {
        n = 1664525 * n + 1013904223;
        c = char(n >> 24);
    }
    const auto stream = compressed(data);
    validatePart(data);
    const auto good = fixture(stream);
    for (const auto& contents : {good, fixture(stream, 4096)}) {
        inspect(contents, [&](QFile& file) {
            Cfb cfb(file, {});
            require(cfb.size(key) == stream.size() && cfb.size("missing") == -1
                    && cfb.keys().size() == 2, "stream index");
            require(cfb.read("Contents/Meta") == QByteArray(64, 'a') + QByteArray(37, 'b')
                    && cfb.read("Contents/Meta", 66).endsWith("abb"), "fragmented mini stream");
            require(cfb.read(key, 0).isEmpty() && cfb.read(key, 8301) == stream.first(8301)
                    && cfb.display() == data, "display extraction");
        });
    }
    const auto tiny = QByteArray(8200, 'a');
    inspect(fixture(compressed(tiny)), [&](QFile& f) {
        require(Cfb(f, {}).display() == tiny, "compressed display in mini stream");
    });

    const auto bad = [&](const char* what, const QByteArray& blob,
                         ImportError code = ImportError::InvalidInput, const Context& ctx = {}) {
        try {
            inspect(blob, [&](QFile& f) { Cfb(f, ctx).display(); });
        } catch (const Failure& e) {
            require(e.code == code, what);
            return;
        }
        throw std::runtime_error(what);
    };
    auto alter = [&](int offset, quint32 value) {
        auto a = good;
        put(a, offset, value);
        return a;
    };
    validateDifat(good, data, bad);
    constexpr int root = 1024, storage = root + 128, meta = root + 256, display = root + 384;
    bad("short header", good.first(100), ImportError::UnsupportedFormat);
    bad("partial sector", good.chopped(1));
    bad("header CLSID", alter(8, 1));
    auto padded = fixture(stream, 4096);
    padded[4095] = 1;
    bad("v4 header padding", padded);
    bad("invalid DIFAT count", alter(72, 1));
    bad("invalid FAT index", alter(76, 999));
    bad("FAT marker", alter(512, 3));
    bad("directory loop", alter(516, 1));
    bad("directory alias", alter(storage + 68, 3));
    bad("unreachable entry", alter(display + 68, freeId));
    bad("invalid object type", alter(meta + 66, 8));
    bad("invalid child", alter(meta + 76, 1));
    bad("stream CLSID", alter(meta + 80, 1));
    bad("oversized root", alter(root + 120, 33554432));
    bad("truncated mini stream", alter(root + 120, 64));
    bad("mini stream loop", alter(1536 + 12, 3));
    bad("metadata collision", alter(display + 116, 1));
    bad("unclaimed FAT entry", alter(512 + 4 * 80, 3));
    bad("data loop", alter(512 + 16, 4));
    bad("out of range", alter(display + 116, 999));
    bad("impossible size", alter(display + 124, 1));
    auto alias = good;
    name(alias, meta, "displaylists__zlb");
    bad("case-insensitive duplicate", alias);
    name(alias, meta, "Alias/Meta");
    bad("path separator", alias);
    auto changed = stream;
    changed[0] ^= 1;
    bad("unknown compression tag", fixture(changed), ImportError::UnsupportedFormat);
    changed = stream;
    put(changed, 16, 0xffffffff);
    bad("member too large", fixture(changed), ImportError::ResourceLimit);
    put(changed, 16, 700);
    bad("member length wrong", fixture(changed));
    changed = stream;
    const auto size = qFromLittleEndian<quint32>(stream.constData() + 20);
    changed.insert(24 + size, 'x');
    put(changed, 20, size + 1);
    bad("trailing bytes in member", fixture(changed));
    changed = stream;
    changed[24 + size - 1] ^= 1;
    bad("member checksum", fixture(changed));
    bad("missing terminator", fixture(stream.chopped(8)));
    bad("extra data", fixture(stream + 'x'));
    bad("cancelled", good, ImportError::Cancelled, {[] { return true; }, {}, {}});
    bad("budget", good, ImportError::ResourceLimit, {{}, {}, [](quint64) { return false; }});
}

} // namespace

int main() try {
    run();
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
} catch (const Failure& e) {
    std::fprintf(stderr, "%s\n", qPrintable(e.message));
    return 1;
}
