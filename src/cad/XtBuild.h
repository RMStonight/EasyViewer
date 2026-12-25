#pragma once

#include "cad/XtGeometry.h"
#include <memory>
#include <vector>

namespace rcv::xt {

// Frozen by the import worker before any geometry task starts. Order is the
// first appearance of each body in the expanded assembly, not hash order.
struct Definition {
    int id = 0, instances = 0;
    QVector<int> faces;
    std::unique_ptr<Part> result;
};

void buildDefinitions(const Nodes& data, double scale, const QHash<int,Quantity_Color>& colors,
                      std::vector<Definition>& definitions, XtTimings& timing,
                      const std::function<bool()>& stop, const std::function<void(QString)>& report);

} // namespace rcv::xt
