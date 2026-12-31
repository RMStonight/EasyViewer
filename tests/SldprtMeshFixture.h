#pragma once

#include <QByteArray>
#include <QVector>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <initializer_list>

// Small, self-contained test geometry in metres. The writer supplies the
// record types and ownership independently of the production decoder.
namespace sldtest {
namespace mesh_detail {
using Point = std::array<float, 3>;
using Strip = QVector<Point>;
struct Face {
    QVector<Strip> strips;
    Point normal{0, 0, 1};
};
using Group = QVector<Face>;

inline Group box(Point low, Point high) {
    Group result;
    for (int axis = 0; axis < 3; ++axis) {
        for (int side : {0, 1}) {
            Point n{}, p = low;
            n[axis] = side ? 1 : -1;
            p[axis] = side ? high[axis] : low[axis];
            const int u = (axis + (side ? 1 : 2)) % 3;
            const int v = (axis + (side ? 2 : 1)) % 3;
            auto q = p, r = p, t = p;
            q[u] = t[u] = high[u];
            r[v] = t[v] = high[v];
            result.append(Face{{Strip{p, q, r, t}}, n});
        }
    }
    return result;
}

struct Writer {
    int version = 11000;
    QByteArray data;
    Point low{}, high{};
    quint16 next = 1, visual = 0, bodyType = 0, faceType = 0, propertyType = 0;
    QVector<qsizetype> legacyGroups;
    qsizetype firstFace = -1, firstOwner = -1, firstBodyTag = -1, directory = -1;
    qsizetype firstRepeatedId = -1;

    template<typename T> void put(T n) {
        const auto le = qToLittleEndian(n);
        data.append(reinterpret_cast<const char*>(&le), sizeof(le));
    }
    void integers(std::initializer_list<quint32> values) {
        for (auto n : values) put(n);
    }
    void real(double value) { put(std::bit_cast<quint64>(value)); }
    void pad(int count) { data.append(QByteArray(count, '\0')); }
    void string() { data.append("\xff\xfe\xff\0", 4); }
    quint16 object(const char* name, quint16 type = 0) {
        if (!type) {
            const QByteArray label(name);
            type = 0x8000 | next++;
            put(quint16(0xffff));
            put(quint16(1));
            put(quint16(label.size()));
            data += label;
        } else {
            put(type);
        }
        ++next;
        return type;
    }
    void properties() {
        pad(12);
        string();
        string();
        pad(72);
        for (int gap : {16, 81, 12, 76}) {
            string();
            pad(gap);
        }
        if (version == 18000) {
            string();
            pad(4);
            string();
            string();
            string();
            pad(92);
        }
        for (int gap : {8, 8, version == 6000 ? 12 : version == 11000 ? 20 : 24}) {
            string();
            pad(gap);
        }
    }
    void references() {
        if (version == 18000) {
            integers({1, 0xffffffffu});
            put(visual);
            return;
        }
        integers({2, 1});
        put(visual);
        integers({2});
        put(visual);
    }
    void legacyDirectoryTail() {
        integers({0, 2, 0, 0, 0, 1});
        object("moNodeName_c");
        string();
        pad(28);
        object("pwSceneData_c");
        string();
        string();
        string();
        pad(16);
        integers({6, 0});
        for (int n = 0; n < 6; ++n) {
            string();
            string();
            pad(n == 5 ? 112 : 20);
        }
        string();
        pad(64);
        string();
        pad(136);
        put(visual);
        integers({1});
        pad(72);
        for (quint32 n = 1; n < 6; ++n) {
            integers({n, 1});
            pad(86);
        }
        pad(80);
        integers({8, 1});
        pad(136);
        integers({1, 0, 1, 0, 1, 1});
    }
    void environment() {
        integers({1, 1});
        pad(80);
        real(1000);
        object("uiUserModelEnv_c");
        for (int gap : {168, 104, 80, version == 6000 ? 12 : 16}) {
            string();
            pad(gap);
        }
        object("uiLineFontMgr_c");
        put(quint16(0)); // no line fonts
        if (version == 6000) {
            pad(178);
        } else {
            pad(version == 18000 ? 50 : 42);
            integers({0}); // no additional styles
            pad(152);
        }
        string();
        if (version == 18000) {
            pad(416);
            string();
            pad(48);
        } else {
            pad(version == 6000 ? 62 : 66);
        }
        put(quint16(1));
        object("moAmbientLight_c");
        pad(44);
        string();
        string();
        pad(40);
        object("moVisualProperties_c");
        visual = next - 1;
        properties();
    }

    void face(const Face& mesh, quint32 id) {
        faceType = object("uoTempFaceTessData_c", faceType);
        if (firstFace < 0) firstFace = data.size();
        quint32 strips = quint32(mesh.strips.size()), vertices = 0;
        Point lo{}, hi{};
        for (const auto& strip : mesh.strips) {
            for (const auto& p : strip) {
                if (!vertices++) lo = hi = p;
                for (int j = 0; j < 3; ++j) {
                    lo[j] = std::min(lo[j], p[j]);
                    hi[j] = std::max(hi[j], p[j]);
                }
            }
        }
        const auto edges = 2 * (vertices - strips);
        integers({vertices - 2 * strips, strips});
        if (version == 18000) integers({1, 0, 0, 16, 0, 0, 0, 0});
        integers({4, 8, 2, strips});
        for (const auto& strip : mesh.strips) put(quint32(strip.size()));
        integers({12, 100, 2, vertices});
        for (const auto& strip : mesh.strips)
            for (const auto& p : strip)
                for (float x : p) put(std::bit_cast<quint32>(x));
        integers({12, 100, 2, vertices});
        for (quint32 i = 0; i < vertices; ++i)
            for (float x : mesh.normal) put(std::bit_cast<quint32>(x));
        integers({4, 8, 2, edges});
        pad(4 * edges);
        integers({4, 8, 2, strips});
        for (const auto& strip : mesh.strips) put(quint32(2 * strip.size() - 2));
        integers({1, 8, 2, edges});
        pad(edges);

        integers({0, 0, 1});
        double radius2 = 0;
        for (int j = 0; j < 3; ++j) {
            low[j] = std::min(low[j], lo[j]);
            high[j] = std::max(high[j], hi[j]);
            real((double(hi[j]) + lo[j]) / 2);
            const double half = (double(hi[j]) - lo[j]) / 2;
            radius2 += half * half;
        }
        for (auto x : hi) real(x);
        for (auto x : lo) real(x);
        real(std::sqrt(radius2));
        pad(36);
        if (version == 18000) integers({0});
        else integers({1, 8, 100, 2, 0});
        integers({1, 12, 100, 2, 0, 12, 100, 2, 0, 0});
        if (version == 6000) {
            integers({0});
            references();
            integers({0});
            if (firstOwner < 0) firstOwner = data.size();
            legacyGroups.append(data.size());
            integers({id + 20, 2, 1, 1, 2, 1, 0});
            return;
        }
        integers({0, 0, 0});
        pad(28);
        integers({4001});
        pad(64);
        integers({0, 0, 0, 0});
        if (firstOwner < 0) firstOwner = data.size();
        put(id);
        if (version == 18000) {
            integers({0});
            string();
            put(quint16(0));
            integers({1});
            pad(28 + 16 + 4);
            references();
            integers({0, 0, 1, 0xffffffffu, 2});
            if (firstRepeatedId < 0) firstRepeatedId = data.size();
            integers({0, 0});
            string();
            integers({0, 0});
            return;
        }
        references();
        integers({0, 0, 2, 1, 0, 2, 0, 0});
    }
    void body(const Group& group, quint32 id) {
        if (bodyType && firstBodyTag < 0) firstBodyTag = data.size();
        bodyType = object("uoTempBodyTessData_c", bodyType);
        put(quint16(group.size()));
        for (const auto& f : group) face(f, id);
        if (version == 18000) integers({1, id, 0, 1, 0xffffffffu});
        else integers({0, id, 0, 2, 1});
        for (int i = 0; i < (version == 18000 ? 1 : 2); ++i) {
            if (i) integers({2});
            propertyType = object("uoBodyPropInfo_c", propertyType);
            put(quint16(0));
            integers({1, 6, 0, 1});
        }
        integers({0});
        if (version == 6000) return;
        string();
        integers({0});
    }
    QByteArray write(const QVector<Group>& groups) {
        environment();
        put(quint16(groups.size()));
        quint32 id = 0;
        for (const auto& group : groups) body(group, ++id);
        for (int j = 0; j < 3; ++j) {
            qToLittleEndian(std::bit_cast<quint64>(double(high[j])), data.data() + 32 + 8*j);
            qToLittleEndian(std::bit_cast<quint64>(double(low[j])), data.data() + 56 + 8*j);
        }
        references();
        integers({0, id});
        directory = data.size();
        while (id) put(id--); // intentionally different order
        pad(int(groups.size()) * 4);
        if (version == 6000) {
            legacyDirectoryTail();
            return data;
        }
        if (version == 18000) {
            integers({0, 1, 0, 0});
            string();
            pad(84);
            integers({0, 4, 3});
            for (quint32 n = 2; n <= 4; ++n) {
                string();
                put(n);
                pad(220);
            }
            string();
            integers({5});
            pad(25);
            integers({3, 0, 0, 1, 0});
            return data;
        }
        integers({0, 2, 0, 0, 0, 1});
        object("moNodeName_c");
        string();
        pad(16);
        string();
        pad(12);
        object("pwSceneData_c");
        string();
        string();
        string();
        pad(16);
        integers({6, 0});
        for (int n = 0; n < 6; ++n) {
            string();
            string();
            pad(n == 5 ? 112 : 20);
        }
        string();
        pad(64);
        string();
        pad(140);
        put(visual);
        pad(852);
        integers({0, 3, 0});
        return data;
    }
};
} // namespace mesh_detail

inline QByteArray mesh(bool partial = false, int version = 11000) {
    using namespace mesh_detail;
    QVector<Group> groups{
        box({-.060f, -.012f, -.005f}, {-.020f, .018f, .015f}),
        box({.010f, .010f, .020f}, {.035f, .025f, .030f})
    };
    if (partial) {
        groups.insert(1, Group{Face{}});
        groups.last().insert(2, Face{});
    }
    Writer writer;
    writer.version = version;
    return writer.write(groups);
}
} // namespace sldtest
