#pragma once
#include "cad/SldprtContainer.h"
#include "cad/XtReader.h"

#include <QByteArrayView>
#include <QtEndian>
#include <stdexcept>
#include <string_view>

// Read only the neutral profile linked to the verified container layout.
// Transport indices never cross section boundaries.
namespace rcv::sldprt::neutral {

inline void check(bool condition, const char* error) {
    if (!condition) throw std::runtime_error(error);
}

class Cursor {
    QByteArrayView rest_;
public:
    explicit Cursor(QByteArrayView bytes) : rest_(bytes) {}
    QByteArrayView take(qsizetype n) {
        check(n >= 0 && n <= rest_.size(), "truncated");
        const auto out = rest_.first(n);
        rest_ = rest_.sliced(n);
        return out;
    }
    bool empty() const { return rest_.isEmpty(); }
    qsizetype size() const { return rest_.size(); }
    quint8 u8() { return quint8(take(1).front()); }
    quint16 le16() { return qFromLittleEndian<quint16>(take(2).data()); }
    quint32 le32() { return qFromLittleEndian<quint32>(take(4).data()); }
    quint16 be16() { return qFromBigEndian<quint16>(take(2).data()); }
    quint32 be32() { return qFromBigEndian<quint32>(take(4).data()); }
    int index();
    double real();
    QByteArrayView wide(bool allowEmpty = false);
    std::string_view word();
};

const xt::Node& at(const xt::Nodes& data, int ref, int type = 0);
int atomId(const xt::Nodes& data, int layoutVersion = 11000);
void checkConfiguration(const GeometryStreams& streams);
QByteArray inflateSection(Cursor& source, qint64& total, const Context& ctx = {});
QByteArray header(Cursor& source, QByteArrayView kind, int layoutVersion = 11000);
void verifyPointGhost(Cursor& in, const Context& ctx = {}, int layoutVersion = 11000);
xt::Nodes decodeBody(QByteArrayView transmit, QByteArrayView expectedVersion, const Context& ctx = {},
                     int layoutVersion = 11000);
using Consumer = std::function<void(QByteArrayView name, QByteArrayView transmit)>;
void forEachBody(QByteArrayView bytes, const Consumer& process, const Context& ctx = {},
                 int layoutVersion = 11000);

} // namespace rcv::sldprt::neutral
