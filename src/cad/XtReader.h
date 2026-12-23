#pragma once

#include <QByteArray>
#include <QHash>
#include <QVector>

#include <functional>

namespace rcv::xt {

inline constexpr qsizetype MaxBytes = 128 * 1024 * 1024;

// Fields in transmit order. Vector components are consecutive, '?' is NaN,
// character data is stored byte by byte and a null reference is zero.
struct Node {
    int type = 0;
    QVector<double> values;
    double number(int i) const;
    int ref(int i) const;
};

using Nodes = QHash<int, Node>;
Nodes decode(QByteArray data, const std::function<bool()>& cancelled = {});

} // namespace rcv::xt
