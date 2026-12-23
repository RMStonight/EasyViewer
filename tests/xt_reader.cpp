#include "cad/XtReader.h"
#include "xt_sample.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace rcv::xt;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<typename F>
void rejected(F work) {
    try {
        work();
    } catch (const std::runtime_error& e) {
        check(*e.what() && !QByteArray(e.what()).contains("PRIVATE"), "missing or unsafe diagnostic");
        return;
    }
    throw std::runtime_error("invalid input accepted");
}

QByteArray changed(const char* source, const char* replacement) {
    auto bytes = xtSample();
    check(bytes.contains(source), "missing mutation point");
    return bytes.replace(source, replacement);
}

void triangle() {
    const auto nodes = decode(xtSample());
    check(nodes.size() == 27, "node count");
    const auto& body = nodes[4];
    check(body.type == 12 && body.ref(24) == 5 && body.ref(25) == 10 && body.ref(26) == 19,
          "body offsets");
    check(nodes[1].ref(18) == 2 && nodes[2].ref(3) == 4 && nodes[2].ref(4) == 3, "assembly links");
    const auto& placement = nodes[3];
    check(placement.values.size() == 21 && placement.number(13) == .1 && placement.number(15) == .3
          && std::isnan(placement.values[18]) && std::isnan(placement.values[20]), "unset vector");
    check(nodes[7].ref(7) == 9 && nodes[7].ref(8) == '+' && nodes[16].ref(9) == '-', "directions");
    check(nodes[8].ref(2) == 13 && nodes[15].ref(2) == 13 && nodes[13].ref(3) == 15, "loop links");
    check(nodes[23].number(5) == .03 && nodes[24].number(6) == .04 && nodes[26].number(10) == -.6,
          "vectors");
    rejected([&] { placement.number(20); });
    rejected([&] { placement.ref(13); });
    rejected([&] { placement.ref(-1); });
    rejected([&] { placement.number(21); });
    const Node bad{29, {-1, 2147483648., std::numeric_limits<double>::infinity()}};
    for (int i = 0; i != 3; ++i) rejected([&] { bad.ref(i); });

    // Text records can split in the middle of an exponent, a field name or
    // a numeric token. A non-transmitted neighbour does not own any geometry.
    auto wrapped = changed("1e-8", "1e-\n8");
    wrapped.replace("boundary_polyline", "boundary_poly  \nline").replace("\n", "\r\n");
    check(decode(wrapped)[4].number(10) == 1.e-8, "physical line wrapping");
    check(decode(changed("1e-8 2 0 0 1", "1e-8 2 90 0 1"))[4].ref(12) == 0, "external neighbour");
}

void arrays() {
    const auto records = changed("\n 1 0\n", R"XT(
 83 255 3 28 -1.25e-2 2e+2 ?
 84 255 12 29 A\9B\0
 40 255 2 30 0 1 2 0 0 0 0 1 2 3 4 5 6
 204 2 17 INTERSECTION_DATA17 Intersection data7 uv_type0 0 1 u6 values0 1 1 fT
4 31 2 .1 .2 .3 .4
 1 0
)XT");
    const auto n = decode(records);
    check(n[28].number(0) == -.0125 && n[28].number(1) == 200 && std::isnan(n[28].values[2]),
          "number array");
    check(n[29].values.size() == 12 && n[29].ref(0) == 'A' && n[29].ref(9) == ' '
          && n[29].ref(10) == 'B' && n[29].ref(11) == 0, "escaped text");
    check(n[30].values.size() == 13 && n[30].number(12) == 6, "point array");
    check(n[31].values.size() == 5 && n[31].number(4) == .4, "extension layout");
}

void malformed() {
    rejected([] { decode({}); });
    rejected([] { decode(xtSample().chopped(6)); });
    rejected([] { decode(xtSample() + "PRIVATE"); });
    rejected([] { decode(changed("1e-8", "1e999")); });
    rejected([] { decode(changed("1e-8", "nan")); });
    rejected([] { decode(changed("1e-8", "PRIVATE")); });
    rejected([] { decode(changed("FORMAT=text", "FORMAT=binary")); });
    rejected([] { decode(changed("SCH_3000000_30000", "SCH_3100000_31000")); });
    rejected([] { decode(changed("6205 0", "6205 2")); });
    rejected([] { decode(changed("I4 mesh", "I4 fake")); });
    rejected([] { decode(changed("A5 child12", "A5 child11")); });
    rejected([] { decode(changed("12 33", "12 255")); });
    rejected([] { decode(changed("13 255 6", "13 255 4")); });
    rejected([] { decode(changed("13 255 6", "13 255 2147483648")); });
    rejected([] { decode(changed("20 22 ?4", "20 222 ?4")); });
    rejected([] { decode(changed("20 22 ?4", "20 21 ?4")); });
    rejected([] { decode(changed("20 22 ?4", "20 -2 ?4")); });
    rejected([] { decode(changed("\n 1 0\n", "\n 83 255 2000001 28 1 0")); });
    rejected([] { decode(changed("\n 1 0\n", "\n 84 255 -1 28 1 0")); });
    rejected([] { decode(changed("\n 1 0\n", "\n 84 255 1 28 \\9 1 0")); });
    rejected([] { decode(changed("\n 1 0\n", "\n 42 255 28 1 0")); });
    rejected([] { decode(xtSample(), [] { return true; }); });
    int calls = 0;
    rejected([&] { decode(xtSample(), [&] { return ++calls == 3; }); });
    check(calls == 3, "cancellation did not interrupt validation");
}
} // namespace

int main() try {
    triangle();
    arrays();
    malformed();
    std::cout << "X_T reader checks passed\n";
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
