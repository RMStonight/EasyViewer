#include "cad/SldprtContainer.h"
#include "cad/SldprtCfb.h"
#include "cad/SldprtNeutral.h"

#include "core/LocalPath.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QScopeGuard>
#include <QSet>
#include <QtEndian>

#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <memory>

namespace rcv::sldprt {
namespace {

constexpr qint64 MiB = 1024 * 1024;
constexpr qint64 maxSource = 512 * MiB;
constexpr qint64 maxStream = 384 * MiB;
constexpr qint64 maxExpanded = 512 * MiB;
constexpr qint64 block = 256 * 1024;
constexpr qint64 maxPadding = 64 * 1024;
constexpr int maxEntries = 4096;
constexpr int maxName = 1024;
constexpr qint64 base = 8; // The container's offsets are relative to the end of its preamble.

[[noreturn]] void invalid() {
    throw Failure{ImportError::InvalidInput, QStringLiteral("SLDPRT 目录、数据长度或校验值有误。请核对原文件。")};
}

[[noreturn]] void unsupported() {
    throw Failure{ImportError::UnsupportedFormat,
                  QStringLiteral("此文件不是已验证的 SLDPRT 零件格式或版本。请另存为自包含 STEP。")};
}

[[noreturn]] void configuration() {
    throw Failure{ImportError::UnsupportedGeometry,
                  QStringLiteral("无法确认 SLDPRT 显示数据属于唯一配置。请按单一配置另存 STEP。")};
}

[[noreturn]] void limit() {
    throw Failure{ImportError::ResourceLimit, QStringLiteral("SLDPRT 的文件、目录或解压数据超出读取上限。")};
}

[[noreturn]] void changed() {
    throw Failure{ImportError::InvalidInput, QStringLiteral("SLDPRT 在读取过程中发生变化，请重新打开。")};
}

void openSource(QFile& file, const QString& path) {
    // Check the raw spelling before QFile can normalize a Windows device path.
    if (!isLocalPath(path) || !QFileInfo(path).isFile())
        throw Failure{ImportError::InvalidInput, QStringLiteral("请选择本地 SLDPRT 文件。")};
    file.setFileName(path);
    if (!file.open(QIODevice::ReadOnly))
        throw Failure{ImportError::InvalidInput, QStringLiteral("无法读取本地 SLDPRT，请检查文件及访问权限。")};
}

void checkMetadata(const QFile& file, const Payload& src) {
    const QFileInfo info(file.fileName());
    if (!info.isFile() || info.size() != src.bytes || file.size() != src.bytes
        || info.lastModified().toMSecsSinceEpoch() != src.modifiedMs) changed();
}

QByteArray digest(QFile& file, qint64 bytes, const Context& ctx) {
    ctx.check(block);
    // Reuse the Qt provider on this serial reader. Borrow it exclusively so
    // even a reentrant cancellation callback cannot modify the active hash.
    static thread_local std::unique_ptr<QCryptographicHash> idle;
    auto hash = std::move(idle);
    if (!hash) hash = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
    const auto release = qScopeGuard([&] {
        hash->reset();
        idle = std::move(hash);
    });
    QByteArray chunk(block, Qt::Uninitialized);
    if (!file.seek(0)) invalid();
    while (bytes > 0) {
        ctx.check();
        const auto n = std::min(bytes, block);
        if (file.read(chunk.data(), n) != n) invalid();
        hash->addData(QByteArrayView(chunk.constData(), n));
        bytes -= n;
    }
    return hash->result();
}

QByteArray readAt(QFile& file, qint64 offset, qint64 length) {
    if (!file.seek(offset)) invalid();
    auto bytes = file.read(length);
    if (bytes.size() != length) invalid();
    return bytes;
}

quint16 u16(const char* p) { return qFromLittleEndian<quint16>(p); }
quint32 u32(const char* p) { return qFromLittleEndian<quint32>(p); }

struct Directory {
    qint64 offset = 0, size = 0;
    int count = 0;
};

Directory directory(QFile& file, qint64 bytes, const Context& ctx) {
    // Signatures vary. Padding can contain plausible end records and same-name
    // local headers. Require one single-volume directory ending at its own footer.
    constexpr qint64 footer = 22;
    const auto start = std::max<qint64>(0, bytes - maxPadding - footer);
    ctx.check(bytes - start);
    const auto tail = readAt(file, start, bytes - start);
    Directory found;
    for (qint64 i = 0; i + footer <= tail.size(); ++i) {
        if (i % 4096 == 0) ctx.check();
        const auto* p = tail.constData() + i;
        if (u32(p + 4) || !u16(p + 8) || u16(p + 8) != u16(p + 10) || u16(p + 20)) continue;
        const qint64 offset = base + u32(p + 16);
        const qint64 size = u32(p + 12);
        if (offset < 16 || offset + size != start + i) continue;
        if (found.count) invalid();
        found = {offset, size, u16(p + 8)};
    }
    if (!found.count) invalid();
    if (found.count > maxEntries || found.size > qint64(found.count) * (46 + maxName) + maxPadding)
        limit();
    return found;
}

struct Entry {
    qint64 offset, compressed, expanded;
    quint32 crc;
};
using Index = QMap<QByteArray, Entry>;

Index readIndex(QFile& file, qint64 bytes, const Context& ctx) {
    const auto dir = directory(file, bytes, ctx);
    ctx.check(dir.size * 2 + qint64(dir.count) * 256);
    const auto data = readAt(file, dir.offset, dir.size);
    Index result;
    qint64 pos = 0, total = 0, lastEnd = 16;
    quint32 localTag = 0;
    for (int i = 0; i < dir.count; ++i) {
        ctx.check();
        // The validated layout has ordered, non-overlapping local records,
        // no data descriptors, extra fields, comments, encryption or ZIP64.
        if (dir.size - pos < 46) invalid();
        const auto* p = data.constData() + pos;
        if (u32(p) != u32(data.constData())) invalid();
        if (u16(p + 6) != 20 || u16(p + 8) != 6 || u16(p + 10) != 8
            || u16(p + 30) || u16(p + 32) || u16(p + 34)) unsupported();
        const qint64 length = u16(p + 28);
        if (length > maxName) limit();
        if (!length || length > dir.size - pos - 46) invalid();
        const qint64 local = base + u32(p + 42);
        const Entry entry{local + 30 + length, u32(p + 20), u32(p + 24), u32(p + 16)};
        if (entry.expanded > maxStream || entry.expanded > maxExpanded - total) limit();
        total += entry.expanded;
        if (local < lastEnd || !entry.compressed || entry.offset + entry.compressed > dir.offset)
            invalid();
        const auto header = readAt(file, local, 30 + length);
        const auto* h = header.constData();
        if (i == 0) localTag = u32(h);
        if (u32(h) != localTag || std::memcmp(h + 4, p + 6, 26)
            || std::memcmp(h + 30, p + 46, length)) invalid();
        lastEnd = entry.offset + entry.compressed;
        pos += 46 + length;
        QByteArray name(p + 46, length);
        for (char& c : name) {
            const auto u = quint8(c);
            c = char((u >> 4) | (u << 4));
            if (quint8(c) < 32 || c == '\\') invalid();
        }
        if (name.startsWith('/') || name.endsWith('/') || name.contains("//")) invalid();
        if (result.contains(name)) invalid();
        result.insert(name, entry);
    }
    if (dir.size - pos > maxPadding) limit();
    // A shortened count must not hide another indexed record in the padding.
    if (dir.size - pos >= 46 && u32(data.constData() + pos) == u32(data.constData())) invalid();
    return result;
}

// Inflate a complete stream to validate its framing and CRC. Keep only the
// identity prefix of metadata streams so large configuration trees can be dropped.
QByteArray unpack(QFile& file, const Entry& entry, const Context& ctx, qint64 keep = maxStream) {
    const auto size = std::min(keep, entry.expanded);
    ctx.check(size + 2 * block + 64 * 1024);
    if (!file.seek(entry.offset)) invalid();
    QByteArray saved(size, Qt::Uninitialized);
    QByteArray input(block, Qt::Uninitialized), output(block, Qt::Uninitialized);
    z_stream stream{};
    if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) limit();
    struct End {
        z_stream* stream;
        ~End() { inflateEnd(stream); }
    } end{&stream};
    qint64 left = entry.compressed, written = 0;
    auto crc = crc32(0, Z_NULL, 0);
    while (true) {
        ctx.check();
        if (!stream.avail_in && left) {
            const auto n = std::min(left, block);
            if (file.read(input.data(), n) != n) invalid();
            stream.avail_in = uInt(n);
            stream.next_in = reinterpret_cast<Bytef*>(input.data());
            left -= n;
        }
        stream.next_out = reinterpret_cast<Bytef*>(output.data());
        stream.avail_out = uInt(std::min(block, entry.expanded - written + 1));
        const auto capacity = stream.avail_out;
        const auto status = inflate(&stream, Z_NO_FLUSH);
        if (status == Z_MEM_ERROR) limit();
        if (status != Z_OK && status != Z_STREAM_END) invalid();
        const qint64 n = capacity - stream.avail_out;
        if (n > entry.expanded - written) invalid();
        crc = crc32(crc, reinterpret_cast<const Bytef*>(output.constData()), uInt(n));
        if (written < size)
            std::memcpy(saved.data() + written, output.constData(), std::min(size - written, n));
        written += n;
        if (status == Z_STREAM_END) break;
    }
    if (left || stream.avail_in || written != entry.expanded || crc != entry.crc) invalid();
    return saved;
}

struct Packed {
    QFile& file;
    const Context& ctx;
    Index index;

    QList<QByteArray> keys() const { return index.keys(); }
    qint64 size(const QByteArray& key) const {
        const auto item = index.constFind(key);
        return item == index.cend() ? -1 : item->expanded;
    }
    QByteArray read(const QByteArray& key, qint64 prefix) const {
        const auto item = index.constFind(key);
        if (item == index.cend()) invalid();
        return unpack(file, item.value(), ctx, prefix);
    }
    QByteArray display() const { return read("Contents/DisplayLists", maxStream); }
};

// Multiple records within one version directory are normal. Reject ambiguous
// directories, malformed suffixes and mixed versions before loading any mesh.
void versionKey(const QByteArray& key, const QByteArray& prefix, int& found) {
    if (!key.startsWith(prefix)) return;
    const auto slash = key.indexOf('/', prefix.size());
    if (slash <= prefix.size() || slash - prefix.size() > 8) unsupported();
    const auto digits = key.sliced(prefix.size(), slash - prefix.size());
    const int version = digits.toInt();
    if (version <= 0 || QByteArray::number(version) != digits || (found && version != found))
        unsupported();
    found = version;
}

template<class Reader>
QByteArray partMetadata(const Reader& reader, Payload& src, const Context& ctx) {
    for (const auto& name : reader.keys()) {
        ctx.check();
        versionKey(name, "_MO_VERSION_", src.modelVersion);
        versionKey(name, "_DL_VERSION_", src.version);
        for (const auto& part : name.split('/')) {
            if (part == "." || part == "..") invalid();
            if (part.startsWith("Config-") && part != "Config-0" && !part.startsWith("Config-0-"))
                configuration();
        }
    }
    if (!src.modelVersion || !src.version) unsupported();
    if (!layoutFor(src.storage, src.modelVersion, src.version))
        throw Failure{ImportError::UnsupportedFormat,
            QStringLiteral("暂不支持 SLDPRT 模型版本 %1 与显示版本 %2 的组合。请另存为自包含 STEP。")
                .arg(src.modelVersion).arg(src.version)};
    const auto model = "_MO_VERSION_" + QByteArray::number(src.modelVersion) + "/Biography";
    const auto stamp = "_DL_VERSION_" + QByteArray::number(src.version) + "/DLUpdateStamp";
    if (reader.size(model) < 0 || reader.size(stamp) < 0 || reader.size("Contents/Config-0") < 0)
        unsupported();
    if (reader.size("Contents/CMgrHdr2") < 0 || reader.size("Contents/Config-0-Partition") < 0)
        configuration();
    const auto header = reader.read("Contents/CMgrHdr2", 64);
    if (!header.startsWith(QByteArrayLiteral("\xff\xff\1\0\23\0" "dmConfigMgrHeader_c\1\0"
                                            "\xff\xff\1\0\20\0" "dmConfigHeader_c"))) configuration();
    const auto root = reader.read("Contents/Config-0", 16);
    if (!root.startsWith(QByteArrayLiteral("\xff\xff\1\0\10\0moPart_c"))) unsupported();
    const bool compound = src.storage == Storage::Compound;
    const bool raw = reader.size("Contents/DisplayLists") >= 0;
    const bool zlb = reader.size("Contents/DisplayLists__ZLB") >= 0;
    if (raw && zlb) invalid();
    if (compound ? !zlb : !raw)
        throw Failure{ImportError::UnsupportedGeometry,
                      QStringLiteral("缺少可读的三维显示数据。请保存细分数据或另存 STEP。")};
    if (reader.size(model) == 0 || reader.size(stamp) != 6) invalid();
    reader.read(model, 0);
    const auto update = reader.read(stamp, 4);
    QByteArray bounds;
    if (reader.size("Contents/Config-0-LWDATA") >= 0) {
        const auto prefix = reader.read("Contents/Config-0-LWDATA", 76);
        if (prefix.size() != 76 || !prefix.startsWith(update)) configuration();
        bounds = prefix.sliced(28, 48);
    }
    return bounds;
}

template<class Reader>
void readPart(const Reader& reader, Payload& src, const Context& ctx) {
    const auto bounds = partMetadata(reader, src, ctx);
    ctx.report(QStringLiteral("正在解压 SLDPRT 三维显示数据"));
    src.display = reader.display();
    if (src.display.isEmpty())
        throw Failure{ImportError::EmptyModel, QStringLiteral("SLDPRT 没有可显示的三角形。")};
    if (!bounds.isEmpty() && QByteArrayView(src.display).mid(32, 48) != bounds) configuration();
}

// In the verified compound layout the part has one global Header2, with
// no per-configuration model header. Walk the serialized lists to the
// update record. Names and log text are opaque and never used as keys.
void checkCompoundHeader(QByteArrayView header, const GeometryStreams& streams, const Context& ctx) try {
    const QByteArrayView stamps(streams.modelStamps);
    const QByteArrayView manager(streams.configManager);
    if (stamps.size() != 12 || manager.size() < 4 || !u32(stamps.data() + 4) ||
        streams.displayStamp != stamps.sliced(4, 4))
        configuration();
    neutral::Cursor record(header);
    const auto declaration = [&](QByteArrayView name, quint16 schema = 1) {
        if (record.le16() != 0xffff || record.le16() != schema || record.le16() != name.size() ||
            record.take(name.size()) != name) configuration();
    };
    const auto count = [&] {
        const auto n = record.le16();
        if (n == 0xffff) configuration(); // extended counts not verified
        return n;
    };
    declaration("moHeader_c");
    declaration("su_CStringArray", 0);
    for (int a = 0; a < 2; ++a) {
        if (a && record.le16() != 0x8003) configuration();
        const auto size = count();
        for (int i = 0; i < size; ++i) {
            if (!(i % 1024)) ctx.check();
            record.wide(true);
        }
    }
    declaration("suObList");
    const auto logs = count();
    if (!logs) configuration();
    quint32 previous = 0, handleClass = 12 + logs;
    for (int i = 0; i < logs; ++i) {
        if (!(i % 1024)) ctx.check();
        if (!i) declaration("moLogs_c");
        else if (record.le16() != 0x8008) configuration();
        const auto entries = count();
        if (entries != 1 && entries != 2) configuration();
        handleClass += entries;
        for (int j = 0; j < entries; ++j) {
            if (!i && !j) declaration("moStamp_c");
            else if (record.le16() != 0x800a) configuration();
            record.take(10);
            record.wide(true);
        }
        const auto id = record.le32();
        if (i && id <= previous) configuration();
        previous = id;
        record.wide(true);
    }
    record.take(4);
    if (record.le32() <= previous || record.le16() || record.take(4) != stamps.sliced(4, 4))
        configuration();
    declaration("moExtObject_c");
    declaration("moCStringHandle_c");
    record.wide(true);
    // Each log and each stamp consumes one serialized object index.
    if (handleClass < 0x7fff) {
        if (record.le16() != (0x8000 | handleClass)) configuration();
    } else if (record.le16() != 0x7fff || record.le32() != (0x80000000u | handleClass)) configuration();
    record.wide(true);
    record.take(3);
    if (record.take(4) != stamps.first(4) || record.u8() || record.take(4) != manager.last(4) ||
        record.le32() != 1 || record.le32() != 0 || record.le32() != 0xffffffff) configuration();
    record.wide(true);
    record.take(12);
    if (record.take(4) != stamps.last(4) || record.le32() || record.le32() ||
        record.take(4) != stamps.first(4) || record.size() != 122) configuration();
} catch (const std::runtime_error&) {
    configuration();
}

GeometryStreams compoundGeometry(const Cfb& reader, const Payload& source, const Context& ctx) {
    Payload part;
    part.storage = Storage::Compound;
    if (partMetadata(reader, part, ctx).isEmpty() || part.version != source.version ||
        part.modelVersion != source.modelVersion || part.version != 6000) configuration();

    // CFB names are case-insensitive. A noncanonical configuration or
    // version key must not escape the checks above. Also reject two
    // encodings of the same logical stream, including the display evidence.
    QSet<QByteArray> names;
    for (const auto& name : reader.keys()) {
        ctx.check();
        auto key = name.toLower();
        if ((key.startsWith("_mo_version_") && !name.startsWith("_MO_VERSION_")) ||
            (key.startsWith("_dl_version_") && !name.startsWith("_DL_VERSION_"))) configuration();
        for (const auto& component : name.split('/'))
            if (component.toLower().startsWith("config-") && !component.startsWith("Config-"))
                configuration();
        if (key.endsWith("__zlb")) key.chop(5);
        if (key == "contents/config-0-modelheader" || names.contains(key)) configuration();
        names.insert(key);
    }

    // Geometry streams use ordinary CFB chains. Their individual sections
    // have their own compression frames, consumed by the neutral reader.
    const auto read = [&](const QByteArray& name, qint64 cap) {
        const auto bytes = reader.size(name);
        if (bytes <= 0) configuration();
        if (bytes > cap) limit();
        return reader.read(name);
    };
    GeometryStreams result;
    result.layoutVersion = part.version;
    result.displayStamp = read("_DL_VERSION_6000/DLUpdateStamp", 6).first(4);
    result.modelStamps = read("ModelStamps", 12);
    result.configManager = read("Contents/CMgrHdr2", MiB);
    checkCompoundHeader(read("Header2", 64 * MiB), result, ctx);
    result.partition = read("Contents/Config-0-Partition", maxStream);
    result.ghost = read("Contents/Config-0-GhostPartition", maxStream);
    result.localBodies = read("Config-0-FeatureBodies/LocalBodies", maxStream);
    return result;
}

} // namespace

Payload readContainer(const QString& path, const Context& ctx) {
    ctx.report(QStringLiteral("正在核对 SLDPRT 源文件"));
    QFile file;
    openSource(file, path);
    Payload src;
    src.bytes = file.size();
    src.modifiedMs = QFileInfo(file).lastModified().toMSecsSinceEpoch();
    if (src.bytes > maxSource) limit();
    if (src.bytes < 16) unsupported();
    const auto magic = readAt(file, 0, 8);
    if (magic == QByteArray::fromHex("d0cf11e0a1b11ae1")) src.storage = Storage::Compound;
    else if (u32(magic.constData() + 4) != 0x04000000) unsupported();
    src.digest = digest(file, src.bytes, ctx);
    checkMetadata(file, src);
    ctx.report(QStringLiteral("正在校验 SLDPRT 目录与零件配置"));
    if (src.storage == Storage::Compound) readPart(Cfb(file, ctx), src, ctx);
    else readPart(Packed{file, ctx, readIndex(file, src.bytes, ctx)}, src, ctx);
    checkMetadata(file, src);
    return src;
}

void verifySource(const QString& path, const Payload& src, const Context& ctx) {
    ctx.check();
    QFile file;
    openSource(file, path);
    checkMetadata(file, src);
    if (digest(file, src.bytes, ctx) != src.digest) changed();
    checkMetadata(file, src);
}

GeometryStreams readGeometryStreams(const QString& path, const Payload& src, const Context& ctx) {
    if (!src.canIndex()) unsupported();
    QFile file;
    openSource(file, path);
    checkMetadata(file, src);
    if (src.storage == Storage::Compound) {
        auto evidence = compoundGeometry(Cfb(file, ctx), src, ctx);
        verifySource(path, src, ctx);
        return evidence;
    }
    const auto index = readIndex(file, src.bytes, ctx);
    const auto read = [&](const QByteArray& key) {
        const auto it = index.constFind(key);
        if (it == index.cend()) configuration();
        return unpack(file, it.value(), ctx);
    };
    GeometryStreams evidence;
    evidence.layoutVersion = src.version;
    if (src.version == 18000) {
        const auto stamp = read("_DL_VERSION_18000/DLUpdateStamp");
        if (stamp.size() != 6) configuration();
        evidence.displayStamp = stamp.first(4);
    }
    evidence.configManager = read("Contents/CMgrHdr2");
    evidence.modelStamps = read("ModelStamps");
    const auto header = read("Header2");
    evidence.sameModelHeader = !header.isEmpty() && header == read("Contents/Config-0-ModelHeader");
    evidence.partition = read("Contents/Config-0-Partition");
    if (index.contains("Contents/Config-0-GhostPartition"))
        evidence.ghost = read("Contents/Config-0-GhostPartition");
    evidence.localBodies = read("Config-0-FeatureBodies/LocalBodies");
    verifySource(path, src, ctx);
    return evidence;
}

} // namespace rcv::sldprt
