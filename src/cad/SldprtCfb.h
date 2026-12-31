#pragma once

#include "cad/SldprtTypes.h"

#include <QFile>
#include <QMap>

namespace rcv::sldprt {

// Read-only CFB. The caller keeps the local file open and checks its identity
// before publication. Only the directory and sector maps are kept in memory.
class Cfb {
public:
    Cfb(QFile& file, const Context& ctx);
    QList<QByteArray> keys() const { return streams_.keys(); }
    qint64 size(const QByteArray& key) const; // -1 if absent
    QByteArray read(const QByteArray& key, qint64 prefix = -1) const;
    QByteArray display() const; // Contents/DisplayLists__ZLB

private:
    struct Stream {
        qint64 bytes;
        quint32 block;
        QVector<quint32> offsets;
    };
    void copy(const Stream& stream, qint64 pos, char* out, qint64 bytes) const;
    QFile& file_;
    Context ctx_;
    QMap<QByteArray, Stream> streams_;
};

} // namespace rcv::sldprt
