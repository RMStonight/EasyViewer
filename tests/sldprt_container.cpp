#include "SldprtFixture.h"
#include "cad/SldprtContainer.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <cstdio>
#include <cstring>

namespace {

using rcv::ImportError;
using namespace rcv::sldprt;
using namespace sldtest::fixture;

void require(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

void write(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    require(file.open(QIODevice::WriteOnly | QIODevice::Truncate)
                && file.write(bytes) == bytes.size() && file.flush(), "write fixture");
}

void reject(const char* what, ImportError code, const auto& run) {
    try {
        run();
    } catch (const Failure& error) {
        require(error.code == code && (code == ImportError::Cancelled || !error.message.isEmpty()), what);
        return;
    }
    throw std::runtime_error(what);
}

// Change matching header fields in both places so corrupt test cases reach
// inflation instead of failing the local vs. directory header comparison.
void field(QByteArray& bytes, const QByteArray& name, int offset, quint32 value) {
    const auto token = encoded(name);
    const auto local = bytes.indexOf(token) - 30;
    const auto directory = bytes.lastIndexOf(token) - 46;
    require(local >= 16 && directory > local, "missing synthetic member");
    qToLittleEndian(value, bytes.data() + local + offset);
    qToLittleEndian(value, bytes.data() + directory + offset + 2);
}

void validAndChanged(const QString& path) {
    const auto display = QByteArray(1024 * 1024, 'A') + QByteArrayLiteral("\0tail");
    const auto members = part(display);
    // A plausible same-name header outside the index must not shadow the payload.
    const auto decoy = pack({{members.last().name, "decoy"}});
    const auto data = pack(members, decoy.mid(16, decoy.indexOf("INDX") - 16));
    write(path, data);
    auto src = readContainer(path, {});
    require(src.display == display && src.version == 11000 && src.bytes == data.size()
            && src.digest == QCryptographicHash::hash(data, QCryptographicHash::Sha256), "valid part");
    src.display.clear();
    verifySource(path, src, {});

    auto modified = src;
    ++modified.modifiedMs;
    reject("timestamp", ImportError::InvalidInput, [&] { verifySource(path, modified, {}); });
    auto rewritten = data;
    rewritten[0] ^= 1;
    write(path, rewritten);
    // Ignore timestamp resolution to exercise content checks on every filesystem.
    src.modifiedMs = QFileInfo(path).lastModified().toMSecsSinceEpoch();
    reject("same-size rewrite", ImportError::InvalidInput, [&] { verifySource(path, src, {}); });
    write(path, data + "x");
    reject("file size", ImportError::InvalidInput, [&] { verifySource(path, src, {}); });
}

void malformed(const QString& path) {
    const auto bad = [&](const char* what, const QByteArray& bytes,
                         ImportError code = ImportError::InvalidInput) {
        write(path, bytes);
        reject(what, code, [&] { readContainer(path, {}); });
    };
    const auto members = part("display");
    for (const auto version : {11000, 18000}) {
        auto m = part("display", version);
        m.append(Member{"_MO_VERSION_" + QByteArray::number(version) + "/History", "test"});
        write(path, pack(m));
        const auto src = readContainer(path, {});
        require(src.storage == Storage::Packed && src.version == version &&
                src.modelVersion == version && src.canIndex(), "wrong layout");
        m.append(Member{"Contents/DisplayLists__ZLB", "duplicate"});
        bad("ambiguous display", pack(m));
    }
    bad("unverified storage", pack(part("display", 6000)), ImportError::UnsupportedFormat);
    bad("unverified pair", pack(part("display", 19000)), ImportError::UnsupportedFormat);
    for (const auto& key : {"_DL_VERSION_18000/Extra", "_MO_VERSION_18000/History",
                            "_DL_VERSION_011000/Extra", "_MO_VERSION_+11000/History",
                            "_MO_VERSION_11000x/Extra", "_DL_VERSION_11000"}) {
        bad("ambiguous or malformed version", pack(members + QVector<Member>{{key, "test"}}),
            ImportError::UnsupportedFormat);
    }
    auto mixed = part("display", 18000);
    mixed[4] = members[4];
    bad("mismatched versions", pack(mixed), ImportError::UnsupportedFormat);
    const auto data = pack(members);
    const auto display = members.last().name;
    const auto token = encoded(display);
    const auto local = data.indexOf(token) - 30;
    const auto central = data.lastIndexOf(token) - 46;
    const auto end = data.indexOf("STOP");
    const auto cut = data.indexOf("INDX");
    require(local > 16 && local < cut && cut < central && central < end, "fixture structure");
    bad("renamed STEP", "ISO-10303-21;\nHEADER;\nENDSEC;\n", ImportError::UnsupportedFormat);
    bad("legacy OLE", QByteArray::fromHex("d0cf11e0a1b11ae1") + QByteArray(30, 0), ImportError::UnsupportedFormat);
    bad("truncated directory", data.first(end + 21));
    bad("empty stream", sldtest::container({}), ImportError::EmptyModel);
    auto duplicate = pack(members + QVector<Member>{{display, "duplicate"}});
    bad("duplicate stream", duplicate);
    const auto dupFooter = duplicate.indexOf("STOP");
    qToLittleEndian(quint16(members.size()), duplicate.data() + dupFooter + 8);
    qToLittleEndian(quint16(members.size()), duplicate.data() + dupFooter + 10);
    bad("misdeclared directory count", duplicate);
    auto variant = members;
    variant.last().name = "PreviewPNG";
    bad("image only", pack(variant), ImportError::UnsupportedGeometry);
    variant = members;
    variant[4].name = "_DL_VERSION_11999/DLUpdateStamp";
    bad("unknown display version", pack(variant), ImportError::UnsupportedFormat);
    variant = members;
    variant[4].plain.clear();
    bad("missing stamp data", pack(variant));
    variant = members;
    variant[3].name = "_MO_VERSION_11999/Biography";
    bad("unknown model version", pack(variant), ImportError::UnsupportedFormat);
    variant = members;
    for (auto type : {"moAssembly_c", "moDrawing_c"}) {
        variant[1].plain = QByteArrayLiteral("\xff\xff\1\0") + char(std::strlen(type)) + '\0' + type;
        bad("wrong class", pack(variant), ImportError::UnsupportedFormat);
    }
    variant = members;
    variant[0].plain[25] = 2;
    bad("config count", pack(variant), ImportError::UnsupportedGeometry);
    variant = members;
    variant[2].name = "Contents/Config-1-Partition";
    bad("partition owner", pack(variant), ImportError::UnsupportedGeometry);
    variant = members;
    variant.append(Member{"Contents/../Contents/DisplayLists", "alias"});
    bad("alias", pack(variant));
    variant = members;
    variant.append(Member{"Config-1-FeatureBodies/LocalBodies", "other"});
    bad("other config", pack(variant), ImportError::UnsupportedGeometry);
    variant = members;
    variant.append(Member{QByteArray(1025, 'x'), "long"});
    bad("name length", pack(variant), ImportError::ResourceLimit);

    auto bytes = data;
    bytes[local + 14] ^= 1;
    bad("local mismatch", bytes);
    bytes = data;
    field(bytes, display, 14, 0);
    bad("wrong crc", bytes);
    bytes = data;
    field(bytes, members[1].name, 14, 0);
    bad("metadata crc", bytes);
    bytes = data;
    bytes[local + 30 + token.size()] = char(0xff);
    bad("broken deflate", bytes);
    bytes = data;
    field(bytes, display, 18, quint32(cut - local - 30 - token.size() - 1));
    bad("short input", bytes);
    bytes = data;
    // The stream finishes normally but leaves an unconsumed byte in its range.
    bytes.insert(cut, 'x');
    qToLittleEndian(quint32(cut + 1 - 8), bytes.data() + end + 1 + 16);
    field(bytes, display, 18, quint32(cut - local - 30 - token.size() + 1));
    bad("trailing input", bytes);
    bytes = data;
    field(bytes, display, 22, 6);
    bad("long output", bytes);
    field(bytes, display, 22, 8);
    bad("short output", bytes);
    field(bytes, display, 22, 384 * 1024 * 1024 + 1);
    bad("stream cap", bytes, ImportError::ResourceLimit);
    field(bytes, display, 22, 384 * 1024 * 1024);
    field(bytes, members[2].name, 22, 128 * 1024 * 1024);
    bad("aggregate cap", bytes, ImportError::ResourceLimit);
    bytes = data;
    field(bytes, display, 18, 0xffffffff);
    bad("compressed overflow", bytes);
    bytes = data;
    qToLittleEndian(quint32(8), bytes.data() + central + 42);
    bad("overlap", bytes);
    bytes = data;
    qToLittleEndian(quint32(0xffffffff), bytes.data() + central + 42);
    bad("offset overflow", bytes);
    bytes = data;
    qToLittleEndian(quint16(7), bytes.data() + central + 8);
    bad("protected", bytes, ImportError::UnsupportedFormat);
    bytes = data;
    qToLittleEndian(quint16(0), bytes.data() + central + 10);
    bad("compression method", bytes, ImportError::UnsupportedFormat);
    bytes = data;
    qToLittleEndian(quint16(4097), bytes.data() + end + 8);
    qToLittleEndian(quint16(4097), bytes.data() + end + 10);
    bad("entry cap", bytes, ImportError::ResourceLimit);
}

void cancellationAndLimits(const QString& path) {
    write(path, sldtest::container(QByteArray(3 * 1024 * 1024, 'A')));
    Context ctx;
    ctx.cancelled = [] { return true; };
    reject("pre-cancel", ImportError::Cancelled, [&] { readContainer(path, ctx); });
    ctx = {};
    ctx.fits = [](quint64 extra) { return extra < 2 * 1024 * 1024; };
    reject("memory", ImportError::ResourceLimit, [&] { readContainer(path, ctx); });
    int blocks = 0;
    ctx.fits = [&](quint64 extra) {
        if (extra > 2 * 1024 * 1024) blocks = 1;
        return true;
    };
    ctx.cancelled = [&] { return blocks && ++blocks == 4; };
    reject("mid-inflate", ImportError::Cancelled, [&] { readContainer(path, ctx); });
    reject("nonlocal", ImportError::InvalidInput, [] { readContainer("//server/test.SLDPRT", {}); });
}

void configurationBounds(const QString& path) {
    QByteArray bounds;
    for (double d : {2., 3., 4., -1., -2., -3.})
        bounds.append(reinterpret_cast<const char*>(&d), sizeof(d));
    const auto display = QByteArray(32, 'x') + bounds;
    auto streams = part(display);
    streams[4].plain = "update";
    streams.append(Member{"Contents/Config-0-LWDATA", "upda" + QByteArray(24, '\0') + bounds});
    write(path, pack(streams));
    require(readContainer(path, {}).display == display, "matching lightweight configuration");
    const auto conflict = [&](const char* what) {
        write(path, pack(streams));
        reject(what, ImportError::UnsupportedGeometry, [&] { readContainer(path, {}); });
    };
    auto& lw = streams.last().plain;
    lw[0] ^= 1;
    conflict("lightweight stamp");
    lw[0] ^= 1;
    lw[32] ^= 1;
    conflict("lightweight bounds");
    lw.chop(1);
    conflict("short lightweight data");
}

} // namespace

int main() try {
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    const auto path = dir.filePath(QStringLiteral("合成 零件.SlDpRt"));
    validAndChanged(path);
    malformed(path);
    configurationBounds(path);
    cancellationAndLimits(path);
    return 0;
} catch (const Failure& e) {
    std::fprintf(stderr, "Unexpected container failure: %s\n", qPrintable(e.message));
    return 1;
} catch (const std::exception& e) {
    std::fprintf(stderr, "Container test failure: %s\n", e.what());
    return 1;
}
