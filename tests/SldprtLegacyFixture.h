#pragma once

// Synthetic, single-configuration compound part. The container and the
// geometry tests use the same writer, independent of the production reader.
#include <QByteArray>
#include <QMap>
#include <QtEndian>
#include <stdexcept>
#include <zlib.h>

namespace sldtest {
namespace legacy {

inline QByteArray u16(quint16 n) {
    const auto le = qToLittleEndian(n);
    return QByteArray(reinterpret_cast<const char*>(&le), 2);
}
inline QByteArray u32(quint32 n) {
    const auto le = qToLittleEndian(n);
    return QByteArray(reinterpret_cast<const char*>(&le), 4);
}
inline QByteArray type(const QByteArray& name, int schema = 1) {
    return u16(0xffff) + u16(schema) + u16(name.size()) + name;
}
inline QByteArray wide(const QByteArray& text = {}) {
    QByteArray result = QByteArray::fromHex("fffeff") + char(text.size());
    for (char c : text) result += u16(c);
    return result;
}
inline QByteArray zlb(const QByteArray& bytes) {
    uLongf n = compressBound(bytes.size());
    QByteArray compressed(n, Qt::Uninitialized);
    if (compress2(reinterpret_cast<Bytef*>(compressed.data()), &n,
                  reinterpret_cast<const Bytef*>(bytes.constData()), bytes.size(), 6) != Z_OK)
        throw std::runtime_error("CFB test compression");
    return QByteArray::fromHex("231dd571da8148a2a85898b21b89ef99") +
        u32(bytes.size()) + u32(n) + compressed.first(n) + QByteArray(8, 0);
}

using Streams = QMap<QByteArray,QByteArray>;
inline Streams streams(const QByteArray& display, const QByteArray& partition,
                       const QByteArray& ghost, const QByteArray& bodies) {
    if (display.size() < 80) throw std::runtime_error("short display fixture");
    const auto active = u32(17), created = u32(31), saved = u32(32), next = u32(101);
    const auto config = type("dmConfigMgrHeader_c") + u16(1) + type("dmConfigHeader_c") +
        u32(1) + wide("A") + u32(0) + active + wide("A") + QByteArray(8,0) +
        wide() + wide() + u32(0) + saved;
    const auto stamp = QByteArray(10,0) + wide("Test");
    const auto header = type("moHeader_c") + type("su_CStringArray",0) + u16(1) + wide("One") +
        u16(0x8003) + u16(0) + type("suObList") + u16(2) +
        type("moLogs_c") + u16(1) + type("moStamp_c") + stamp + u32(0) + wide() +
        u16(0x8008) + u16(2) + u16(0x800a) + stamp + u16(0x800a) + stamp + u32(2) + wide("Later") +
        u32(0) + u32(3) + u16(0) + active + type("moExtObject_c") + type("moCStringHandle_c") +
        wide() + u16(0x8011) + wide("Test") + QByteArray(3,0) + created + char(0) + saved +
        u32(1) + u32(0) + u32(0xffffffff) + wide() + QByteArray(12,0) + next + u32(0) +
        u32(0) + created + QByteArray(122,0);
    return {{"Header2",header},{"ModelStamps",created + active + next},
            {"Contents/Config-0",type("moPart_c")},{"Contents/CMgrHdr2",config},
            {"_MO_VERSION_6000/Biography","test"},{"_DL_VERSION_6000/DLUpdateStamp",active + u16(0)},
            {"Contents/DisplayLists__ZLB",zlb(display)},
            {"Contents/Config-0-LWDATA",active + QByteArray(24,0) + display.sliced(32,48)},
            {"Contents/Config-0-Partition",partition},{"Contents/Config-0-GhostPartition",ghost},
            {"Config-0-FeatureBodies/LocalBodies",bodies}};
}

// Version 4 CFB with one FAT, directory and mini FAT sector. Both types of
// streams may span several sectors, including the root mini-stream itself.
inline QByteArray pack(const Streams& entries) {
    constexpr int unit = 4096;
    constexpr quint32 end = 0xfffffffe, none = 0xffffffff;
    QByteArray file(4*unit,0), mini;
    const auto put = [&](int i, quint32 v) { qToLittleEndian(v,file.data()+i); };
    const auto shortAt = [&](int i, quint16 v) { qToLittleEndian(v,file.data()+i); };
    file.replace(0,8,QByteArray::fromHex("d0cf11e0a1b11ae1"));
    shortAt(24,62); shortAt(26,4); shortAt(28,0xfffe); shortAt(30,12); shortAt(32,6);
    put(40,1); put(44,1); put(48,1); put(56,unit); put(60,2); put(64,1); put(68,end);
    file.replace(80,432,QByteArray(432,char(0xff)));
    for (int i : {1,3}) file.replace(i*unit,unit,QByteArray(unit,char(0xff)));
    put(unit,0xfffffffd); put(unit+4,end); put(unit+8,end);
    auto store = [&](const QByteArray& data, bool small) -> quint32 {
        if (data.isEmpty()) return end;
        const int block = small ? 64 : unit;
        const int fat = small ? 3*unit : unit;
        const int first = small ? mini.size()/64 : file.size()/unit-1;
        const int count = (data.size()+block-1)/block;
        if (first+count > unit/4) throw std::runtime_error("CFB test sector count");
        for (int i = first; i < first+count; ++i) put(fat+i*4,i+1 == first+count ? end : i+1);
        auto& output = small ? mini : file;
        output.append(data);
        output.append(QByteArray(count*block-data.size(),0));
        return first;
    };
    int ids = 0;
    const auto offset = [](int id) { return 2*unit + id*128; };
    QMap<int,int> last;
    const auto entry = [&](int parent, const QByteArray& name, int type, quint32 start, quint32 length) {
        const int id = ids++, at = offset(id);
        if (id >= unit/128 || name.size() > 31) throw std::runtime_error("CFB test directory");
        if (parent >= 0) {
            put(last.contains(parent) ? offset(last[parent])+72 : offset(parent)+76,id);
            last[parent] = id;
        }
        for (int i = 0; i < name.size(); ++i) shortAt(at+2*i,name[i]);
        shortAt(at+64,2*name.size()+2);
        file[at+66] = char(type); file[at+67] = 1;
        put(at+68,none); put(at+72,none); put(at+76,none);
        put(at+116,start); put(at+120,length);
        return id;
    };
    entry(-1,"Root Entry",5,0,0);
    QMap<QByteArray,int> dirs;
    for (auto i = entries.cbegin(); i != entries.cend(); ++i) {
        int parent = 0;
        auto key = i.key();
        if (const auto slash = key.indexOf('/'); slash >= 0) {
            const auto dir = key.first(slash);
            if (!dirs.contains(dir)) dirs[dir] = entry(0,dir,1,0,0);
            parent = dirs[dir];
            key = key.sliced(slash+1);
        }
        entry(parent,key,2,store(i.value(),i.value().size() < unit),i.value().size());
    }
    put(offset(0)+116,store(mini,false));
    put(offset(0)+120,mini.size());
    return file;
}
} // namespace legacy

inline QByteArray legacyPart(const QByteArray& display, const QByteArray& partition,
                             const QByteArray& ghost, const QByteArray& localBodies) {
    return legacy::pack(legacy::streams(display,partition,ghost,localBodies));
}
} // namespace sldtest
