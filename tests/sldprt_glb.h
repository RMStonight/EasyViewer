#pragma once

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMatrix4x4>
#include <QTest>
#include <QtEndian>

#include <array>
#include <bit>
#include <cmath>

namespace sldtest {
// Independent check of the two exported test boxes. No CAD or EasyViewer
// reader types here. Work directly in glTF world coordinates, in metres.
inline void checkGlb(const QString& path, bool partial) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto bytes = file.readAll();
    const auto word = [&](qsizetype offset) { return qFromLittleEndian<quint32>(bytes.constData() + offset); };
    QVERIFY(bytes.size() >= 28 && bytes.startsWith("glTF") && word(4) == 2 && word(8) == bytes.size());
    const qsizetype jsonLength = word(12);
    QVERIFY(jsonLength % 4 == 0 && jsonLength <= bytes.size()-28 && word(16) == 0x4e4f534a);
    const auto root = QJsonDocument::fromJson(bytes.sliced(20,jsonLength)).object();
    const qsizetype start = 28 + jsonLength;
    const auto length = bytes.size() - start;
    QVERIFY(word(start-8) == length && word(start-4) == 0x004e4942 && length % 4 == 0);
    const auto buffers = root["buffers"].toArray();
    QVERIFY(buffers.size() == 1 && !buffers.first().toObject().contains("uri") &&
            buffers.first()["byteLength"].toInt(-1) == length);
    QCOMPARE(root["asset"]["version"].toString(),QString("2.0"));
    QCOMPARE(root["asset"]["extras"]["easyViewerPartial"].toBool(),partial);
    const auto nodes = root["nodes"].toArray();
    const auto meshes = root["meshes"].toArray();
    const auto scene = root["scenes"].toArray().at(root["scene"].toInt(-1))["nodes"].toArray();
    QCOMPARE(scene.size(),1);
    QCOMPARE(nodes.size(),3);
    QCOMPARE(meshes.size(),2);
    const auto parent = nodes.at(scene.first().toInt(-1));
    const auto children = parent["children"].toArray();
    QVERIFY(!parent.toObject().contains("mesh") && children.size() == 2 && children.at(0) != children.at(1));
    const auto matrix = [](const QJsonValue& node, QMatrix4x4& m) {
        const auto values = node["matrix"].toArray();
        if (values.size() != 16) return false;
        for (int i = 0; i < 16; ++i) {
            if (!values.at(i).isDouble()) return false;
            m(i % 4,i / 4) = float(values.at(i).toDouble());
        }
        return m.isAffine();
    };
    QMatrix4x4 group;
    QVERIFY(matrix(parent,group));

    // The exporter emits tightly packed float3 positions and uint32 indices.
    const auto stream = [&](const QJsonValue& id, bool positions) -> QByteArrayView {
        const auto spec = root["accessors"].toArray().at(id.toInt(-1));
        const auto view = root["bufferViews"].toArray().at(spec["bufferView"].toInt(-1));
        const qsizetype offset = view["byteOffset"].toInt(0), size = view["byteLength"].toInt(-1);
        if (view["buffer"].toInt(-1) != 0 || offset < 0 || size <= 0 || size > length - offset ||
            spec["byteOffset"].toInt(0) != 0 || view.toObject().contains("byteStride") ||
            spec["type"] != (positions ? "VEC3" : "SCALAR") ||
            spec["componentType"].toInt() != (positions ? 5126 : 5125) ||
            spec["count"].toInteger() * (positions ? 12 : 4) != size) return {};
        return QByteArrayView(bytes).sliced(start + offset,size);
    };
    // Hand-derived reference corners in the Y-up glTF frame.
    const QVector3D low[] = {{-.060f,-.005f,-.018f},{.010f,.020f,-.025f}};
    const QVector3D high[] = {{-.020f,.015f,.012f},{.035f,.030f,-.010f}};
    for (int body = 0; body < 2; ++body) {
        const auto node = nodes.at(children.at(body).toInt(-1));
        QCOMPARE(node["extras"]["easyViewerPartial"].toBool(),partial && body == 1);
        QVERIFY(node["children"].toArray().isEmpty());
        QMatrix4x4 local;
        QVERIFY(matrix(node,local));
        const auto world = group * local;
        const auto parts = meshes.at(node["mesh"].toInt(-1))["primitives"].toArray();
        QCOMPARE(parts.size(),1);
        const auto part = parts.at(0);
        QCOMPARE(part["mode"].toInt(-1),4);
        const auto mat = root["materials"].toArray().at(part["material"].toInt(-1));
        const auto rgba = mat["pbrMetallicRoughness"]["baseColorFactor"].toArray();
        QVERIFY(rgba.size() == 4 && rgba.at(3).toDouble() == 1.);
        constexpr std::array srgb{.54,.68,.80};
        for (int i = 0; i < 3; ++i)
            QVERIFY(std::abs(rgba.at(i).toDouble() - std::pow((srgb[i]+.055)/1.055,2.4)) < 1.e-4);
        const auto vertices = stream(part["attributes"]["POSITION"],true);
        const auto indices = stream(part["indices"],false);
        QVERIFY(!vertices.isEmpty() && indices.size() == 12*3*4);
        int corners = 0;
        std::array<QVector3D,3> triangle;
        for (int i = 0; i < 36; ++i) {
            const auto index = qFromLittleEndian<quint32>(indices.data() + i*4);
            QVERIFY(index < vertices.size()/12);
            QVector3D p;
            for (int k = 0; k < 3; ++k)
                p[k] = std::bit_cast<float>(qFromLittleEndian<quint32>(vertices.data() + 12*index + k*4));
            p = world.map(p);
            int corner = 0;
            for (int k = 0; k < 3; ++k) {
                if (std::abs(p[k]-high[body][k]) <= .00005) corner |= 1 << k;
                else QVERIFY(std::abs(p[k]-low[body][k]) <= .00005);
            }
            corners |= 1 << corner;
            triangle[i % 3] = p;
            if (i % 3 == 2) {
                const auto& [a,b,c] = triangle;
                const auto normal = QVector3D::crossProduct(b-a,c-a);
                QVERIFY(QVector3D::dotProduct(normal,a-(low[body]+high[body])*.5f) > 0);
            }
        }
        QCOMPARE(corners,0xff);
    }
}
} // namespace sldtest
