#include "cad/SldprtCfb.h"

#include <QBitArray>
#include <QSet>
#include <QtEndian>

#include <zlib.h>

#include <algorithm>
#include <array>
#include <utility>

namespace rcv::sldprt {
namespace {

constexpr qint64 MiB = 1024 * 1024;
constexpr qint64 maxDisplay = [] {
    qint64 bytes = 0;
    for (const auto& l : layouts)
        if (l.storage == Storage::Compound) bytes = std::max(bytes, l.displayBytes);
    return bytes;
}();
constexpr quint32 maxEntries = 4096;
constexpr quint32 miniBlock = 64;
constexpr quint32 cutoff = 4096;
constexpr quint32 freeId = 0xffffffffu, endId = 0xfffffffeu;
constexpr quint32 fatId = 0xfffffffdu, difatId = 0xfffffffcu;
using Table = QVector<quint32>;

[[noreturn]] void invalid() {
    throw Failure{ImportError::InvalidInput,
                  QStringLiteral("SLDPRT 复合文档的目录、扇区链或压缩数据有误。")};
}

[[noreturn]] void limit() {
    throw Failure{ImportError::ResourceLimit,
                  QStringLiteral("SLDPRT 复合文档或解压后的显示数据超出读取上限。")};
}

[[noreturn]] void unsupported() {
    throw Failure{ImportError::UnsupportedFormat,
                  QStringLiteral("尚未验证此 SLDPRT 复合文档布局。请另存为自包含 STEP。")};
}

quint16 u16(const char* p) { return qFromLittleEndian<quint16>(p); }
quint32 u32(const char* p) { return qFromLittleEndian<quint32>(p); }
quint32 blocks(qint64 bytes, quint32 unit) { return quint32((bytes + unit - 1) / unit); }
bool reservedZero(const char* p, qsizetype n) {
    return std::all_of(p, p + n, [](char c) { return c == 0; });
}

void readAt(QFile& file, qint64 offset, char* out, qint64 bytes) {
    if (!file.seek(offset) || file.read(out, bytes) != bytes) invalid();
}

// MS-CFB 2.2-2.5. File allocation table (FAT) and double-indirect FAT
// sectors are disjoint from every data chain, including the directory.
struct Sectors {
    QFile& file;
    const Context& ctx;
    quint32 unit, count;

    quint32 offset(quint32 id) const {
        if (id >= count) invalid();
        return (id + 1) * unit;
    }
    QByteArray load(const Table& ids) const {
        QByteArray data(qint64(ids.size()) * unit, Qt::Uninitialized);
        for (qsizetype i = 0; i < ids.size(); ++i) {
            if (!(i % 256)) ctx.check();
            readAt(file, offset(ids[i]), data.data() + i * unit, unit);
        }
        return data;
    }
    Table words(const Table& ids) const {
        if (ids.isEmpty()) return {};
        const auto bytes = load(ids);
        Table result(bytes.size() / 4);
        qFromLittleEndian<quint32>(bytes.constData(), result.size(), result.data());
        return result;
    }
    Table allocation(const char* h) const {
        const auto per = unit / 4;
        const auto length = u32(h + 44);
        const auto extra = u32(h + 72);
        if (length != blocks(count, per)
            || extra != (length <= 109 ? 0 : blocks(length - 109, per - 1))) invalid();
        Table ids, links;
        auto consume = [&](const char* p, quint32 n) {
            for (quint32 i = 0; i < n; ++i) {
                const auto id = u32(p + i * 4);
                if (ids.size() < length) {
                    if (id >= count) invalid();
                    ids.append(id);
                } else if (id != freeId) invalid();
            }
        };
        consume(h + 76, 109);
        auto next = u32(h + 68);
        for (quint32 i = 0; i < extra; ++i) {
            links.append(next);
            const auto link = load({next});
            consume(link.constData(), per - 1);
            next = u32(link.constData() + unit - 4);
        }
        if (next != endId || ids.size() != length) invalid();
        auto fat = words(ids);
        for (auto id : ids)
            if (std::exchange(fat[id], freeId) != fatId) invalid();
        for (auto id : links)
            if (std::exchange(fat[id], freeId) != difatId) invalid();
        for (qsizetype i = count; i < fat.size(); ++i)
            if (fat[i] != freeId) invalid();
        fat.resize(count);
        return fat;
    }
    // Consume each sector exactly once. A loop, alias, metadata collision,
    // truncated chain or invalid terminator cannot yield a usable stream.
    Table chain(Table& fat, quint32 head, quint32 max) const {
        Table ids;
        while (head != endId) {
            if (head >= fat.size() || ids.size() >= max) invalid();
            if (!(ids.size() % 8192)) ctx.check();
            ids.append(head);
            head = std::exchange(fat[head], freeId);
        }
        return ids;
    }
    Table exact(Table& fat, quint32 head, quint32 length) const {
        auto ids = chain(fat, head, length);
        if (ids.size() != length) invalid();
        return ids;
    }
};

QString nameOf(const char* p) {
    const auto bytes = u16(p + 64);
    if (bytes < 4 || bytes > 64 || bytes % 2 || u16(p + bytes - 2)) invalid();
    QString name;
    for (int i = 0; i < bytes - 2; i += 2) {
        const QChar c(u16(p + i));
        if (c.isNull() || c == '/' || c == '\\' || c == ':' || c == '!') invalid();
        name.append(c);
    }
    if (!name.isValidUtf16() || name == "." || name == "..") invalid();
    return name;
}

} // namespace

Cfb::Cfb(QFile& file, const Context& ctx) : file_(file), ctx_(ctx) {
    ctx.check();
    const auto bytes = file.size();
    if (bytes < 512) unsupported();
    if (bytes > 512 * MiB) limit();
    std::array<char, 512> header;
    char* h = header.data();
    readAt(file, 0, h, header.size());
    if (QByteArrayView(h, 8) != QByteArrayView("\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1", 8)) unsupported();
    const auto version = u16(h + 26);
    if (!((version == 3 && u16(h + 30) == 9) || (version == 4 && u16(h + 30) == 12))
        || u16(h + 28) != 0xfffe || u16(h + 32) != 6 || u32(h + 56) != cutoff) unsupported();
    const quint32 unit = 1u << u16(h + 30);
    if (bytes < 3 * unit || bytes % unit || (version == 3 && u32(h + 40))
        || !reservedZero(h + 8, 16) || !reservedZero(h + 34, 6)) invalid();
    if (version == 4) {
        std::array<char, 4096 - 512> pad;
        readAt(file, 512, pad.data(), pad.size());
        if (!reservedZero(pad.data(), pad.size())) invalid();
    }
    const Sectors disk{file, ctx, unit, quint32(bytes / unit - 1)};
    ctx.check(3 * qint64(disk.count) * 4 + 2 * MiB);
    auto fat = disk.allocation(h);
    const auto dirIds = disk.chain(fat, u32(h + 48), maxEntries * 128 / unit);
    if (dirIds.isEmpty() || (version == 4 && dirIds.size() != u32(h + 40))) invalid();
    const auto directory = disk.load(dirIds);
    const auto* root = directory.constData();
    if (root[66] != 5 || nameOf(root) != "Root Entry"
        || u32(root + 68) != freeId || u32(root + 72) != freeId) invalid();
    auto length = [&](const char* p) {
        const auto n = qFromLittleEndian<quint64>(p + 120);
        if (n > quint64(bytes)) invalid();
        return qint64(n);
    };
    const auto miniBytes = length(root);
    if (miniBytes > maxEntries * cutoff) limit();
    if (miniBytes % miniBlock) invalid();
    const auto rootIds = disk.exact(fat, u32(root + 116), blocks(miniBytes, unit));
    const auto miniCount = quint32(miniBytes / miniBlock);
    const auto miniSectors = u32(h + 64);
    if (miniSectors != blocks(qint64(miniCount) * 4, unit)) invalid();
    ctx.check(qint64(miniCount) * 8 + qint64(disk.count) * 4 + 2 * MiB);
    auto mini = disk.words(disk.exact(fat, u32(h + 60), miniSectors));
    for (qsizetype i = miniCount; i < mini.size(); ++i)
        if (mini[i] != freeId) invalid();
    mini.resize(miniCount);

    // MS-CFB 2.6. Traverse the complete storage tree without recursion.
    // Index streams only, rejecting ambiguous paths and detached entries.
    QBitArray seen(directory.size() / 128);
    seen.setBit(0);
    QSet<QString> names;
    qsizetype pathUnits = 0;
    struct Node { quint32 id; QString parent; };
    QVector<Node> todo;
    auto queue = [&](quint32 id, const QString& parent) {
        if (id == freeId) return;
        if (id >= seen.size() || seen.testBit(id)) invalid();
        seen.setBit(id);
        todo.append({id, parent});
    };
    queue(u32(root + 76), {});
    while (!todo.isEmpty()) {
        ctx.check();
        const auto [id, parent] = todo.takeLast();
        const auto* p = root + id * 128;
        const auto path = parent + nameOf(p);
        pathUnits += path.size();
        if (path.size() > 1024 || pathUnits > 256 * 1024) limit();
        const auto folded = path.toCaseFolded();
        if (names.contains(folded) || quint8(p[67]) > 1) invalid();
        names.insert(folded);
        queue(u32(p + 68), parent);
        queue(u32(p + 72), parent);
        const auto head = u32(p + 116);
        const auto n = length(p);
        if (p[66] == 1) {
            if (n || head) invalid();
            queue(u32(p + 76), path + '/');
            continue;
        }
        if (p[66] != 2 || u32(p + 76) != freeId || !reservedZero(p + 80, 16)) invalid();
        const bool small = n < cutoff;
        const auto block = small ? miniBlock : unit;
        auto offsets = disk.exact(small ? mini : fat, head, blocks(n, block));
        for (auto& i : offsets) {
            if (small) i = disk.offset(rootIds[i * miniBlock / unit]) + i * miniBlock % unit;
            else i = disk.offset(i);
        }
        streams_.insert(path.toUtf8(), Stream{n, block, std::move(offsets)});
    }
    for (qsizetype i = 1; i < seen.size(); ++i)
        if (!seen.testBit(i) && root[i * 128 + 66]) invalid();
    // All chains reachable through the directory were consumed. Orphan
    // allocations could otherwise conceal references into a live chain.
    const auto live = [](quint32 id) { return id != freeId; };
    if (std::any_of(fat.cbegin(), fat.cend(), live) || std::any_of(mini.cbegin(), mini.cend(), live))
        invalid();
}

qint64 Cfb::size(const QByteArray& key) const {
    const auto it = streams_.constFind(key);
    return it == streams_.cend() ? -1 : it->bytes;
}

void Cfb::copy(const Stream& stream, qint64 pos, char* out, qint64 bytes) const {
    if (pos < 0 || bytes < 0 || pos > stream.bytes - bytes) invalid();
    while (bytes) {
        ctx_.check();
        const auto first = pos / stream.block;
        const auto skip = pos % stream.block;
        const auto offset = stream.offsets[first] + skip;
        qint64 n = stream.block - skip;
        while (n < bytes && n < MiB && stream.offsets[(pos + n) / stream.block] == offset + n)
            n += stream.block;
        n = std::min(n, bytes);
        readAt(file_, offset, out, n);
        pos += n;
        out += n;
        bytes -= n;
    }
}

QByteArray Cfb::read(const QByteArray& key, qint64 prefix) const {
    const auto it = streams_.constFind(key);
    if (it == streams_.cend() || prefix < -1) invalid();
    const auto n = prefix < 0 ? it->bytes : std::min(prefix, it->bytes);
    ctx_.check(n);
    QByteArray data(n, Qt::Uninitialized);
    copy(*it, 0, data.data(), n);
    return data;
}

QByteArray Cfb::display() const {
    const auto it = streams_.constFind("Contents/DisplayLists__ZLB");
    if (it == streams_.cend()) unsupported();
    const auto& stream = *it;
    const auto magic = QByteArray::fromHex("231dd571da8148a2a85898b21b89ef99");
    if (read(it.key(), magic.size()) != magic) unsupported();

    // Pass one reads only length headers. Check every member and the exact
    // terminator before allocating one output plus one compressed chunk.
    struct Chunk { qint64 pos; quint32 plain, packed; };
    QVector<Chunk> chunks;
    qint64 total = 0, pos = magic.size();
    quint32 peak = 0;
    for (;;) {
        char h[8];
        copy(stream, pos, h, sizeof h);
        pos += sizeof h;
        const auto plain = u32(h), packed = u32(h + 4);
        if (!plain && !packed) break;
        if (!plain || !packed || packed > stream.bytes - pos) invalid();
        if (plain > 4 * MiB || packed > 8 * MiB || total > maxDisplay - plain
            || chunks.size() >= 16384) limit();
        chunks.append({pos, plain, packed});
        total += plain;
        peak = std::max(peak, packed);
        pos += packed;
    }
    if (pos != stream.bytes || chunks.isEmpty()) invalid();

    ctx_.check(total + peak + 64 * 1024);
    QByteArray result(total, Qt::Uninitialized), input(peak, Qt::Uninitialized);
    qint64 written = 0;
    for (const auto& chunk : std::as_const(chunks)) {
        copy(stream, chunk.pos, input.data(), chunk.packed);
        uLongf plain = chunk.plain;
        uLong packed = chunk.packed;
        const int status = uncompress2(reinterpret_cast<Bytef*>(result.data() + written), &plain,
                                       reinterpret_cast<const Bytef*>(input.constData()), &packed);
        if (status == Z_MEM_ERROR) limit();
        if (status != Z_OK || packed != chunk.packed || plain != chunk.plain) invalid();
        written += chunk.plain;
    }
    return result;
}

} // namespace rcv::sldprt
