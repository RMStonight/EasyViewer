#pragma once

#include <QByteArray>
#include <QVector>
#include <QtEndian>

#include <zlib.h>

#include <stdexcept>

// Synthetic streams and framing only. No sample bytes, files or names are needed.
namespace sldtest {
namespace fixture {

struct Member {
    QByteArray name, plain;
};

inline QVector<Member> part(const QByteArray& display, int version = 11000) {
    return {
        {"Contents/CMgrHdr2",
         QByteArrayLiteral("\xff\xff\1\0\23\0" "dmConfigMgrHeader_c\1\0"
                           "\xff\xff\1\0\20\0" "dmConfigHeader_c")},
        {"Contents/Config-0", QByteArrayLiteral("\xff\xff\1\0\10\0moPart_c")},
        {"Contents/Config-0-Partition", "unread"},
        {"_MO_VERSION_" + QByteArray::number(version) + "/Biography", "synthetic"},
        {"_DL_VERSION_" + QByteArray::number(version) + "/DLUpdateStamp", QByteArray(6, '\0')},
        {"Contents/DisplayLists", display}
    };
}

inline QByteArray encoded(QByteArray name) {
    for (char& c : name) {
        const auto u = quint8(c);
        c = char((u >> 4) | (u << 4));
    }
    return name;
}

inline QByteArray pack(const QVector<Member>& members, const QByteArray& padding = {}) {
    QByteArray file = QByteArray::fromHex("12345678000000040000000000000000") + padding;
    QByteArray directory;
    const auto le16 = [](quint16 n) {
        n = qToLittleEndian(n);
        return QByteArray(reinterpret_cast<const char*>(&n), sizeof(n));
    };
    const auto le32 = [](quint32 n) {
        n = qToLittleEndian(n);
        return QByteArray(reinterpret_cast<const char*>(&n), sizeof(n));
    };
    for (const auto& member : members) {
        const auto* data = reinterpret_cast<const Bytef*>(member.plain.constData());
        const auto size = uInt(member.plain.size());
        uLongf bytes = compressBound(size);
        QByteArray compressed(bytes, Qt::Uninitialized);
        if (compress2(reinterpret_cast<Bytef*>(compressed.data()), &bytes, data, size, 6) != Z_OK)
            throw std::runtime_error("fixture compression");
        compressed = compressed.sliced(2, bytes - 6); // Strip the zlib wrapper and Adler-32.
        const auto name = encoded(member.name);
        const auto fields = le16(20) + le16(6) + le16(8) + le32(0)
            + le32(crc32(0, data, size)) + le32(compressed.size()) + le32(size)
            + le16(name.size()) + le16(0);
        directory += "INDX" + le16(0) + fields + QByteArray(10, '\0')
            + le32(file.size() - 8) + name;
        file += "DATA" + fields + name + compressed;
    }
    directory += "unused tail";
    const auto count = le16(members.size());
    const auto footer = "STOP" + le32(0) + count + count + le32(directory.size())
        + le32(file.size() - 8) + le16(0);
    return file + directory + footer + "unused footer padding";
}

} // namespace fixture

inline QByteArray container(const QByteArray& display, int version = 11000) {
    return fixture::pack(fixture::part(display, version));
}

} // namespace sldtest
