#pragma once

// Synthetic SCH_20000 records. Keep the attachment payloads independent
// of the production reader's layout table, including the three-real stride.
void legacyWireControls() {
    using sldprt::neutral::atomId;
    const auto graph = identifiedBody();
    const auto body = encodeLegacyBody(graph);
    const auto decode = [](QByteArrayView b) { return k0::decodeBody(b, "2401000", {}, 6000); };
    const auto parsed = decode(body);
    const auto root = parsed.value(1);
    check(root.values.size() == 33 && !root.ref(6) && !root.ref(7) &&
          !root.ref(22) && !root.ref(23) && !root.ref(31) && std::isnan(root.values[32]) &&
          parsed.value(5).values.size() == 8 && !parsed.value(5).ref(7) &&
          atomId(parsed, 6000) == 1, "legacy normalized fields");
    reject([&] { k0::decodeBody(body, "2401000"); });
    reject([&] { k0::decodeBody(body, "2401001", {}, 6000); });
    reject([&] { k0::decodeBody(QByteArray(body).replace("2401000","2501000"), "2501000", {}, 6000); });
    reject([&] { decode(QByteArray(body).replace("20000_13006","30000_13006")); });
    reject([&] { decode(QByteArray(body).replace("index_map_offset","index_map_offsex")); });
    reject([&] { decode(QByteArray(body).replace(legacyDeclaration(12), declaration(12))); });
    reject([&] { decode(body.chopped(1)); });
    auto incomplete = graph;
    for (int i = 50; i <= 53; ++i) incomplete.remove(i);
    reject([&] { atomId(decode(encodeLegacyBody(incomplete)), 6000); });
    auto visit = [&](bool modern) {
        const auto entryBytes = le(1) + entry('A', section(body), modern);
        int count = 0;
        k0::forEachBody(entryBytes, [&](auto, auto raw) {
            check(raw == body, "legacy stream changed");
            ++count;
        }, {}, 6000);
        check(count == 1, "legacy section count");
    };
    visit(false);
    reject([&] { visit(true); });

    const auto append = [](const QByteArray& data, const QByteArray& records) {
        return data.chopped(4) + records + data.last(4);
    };
    const auto real = [](double x) { return bytes(qToBigEndian(std::bit_cast<quint64>(x))); };
    const auto xyz = real(1.) + real(2.) + real(3.);
    const auto intersection = shortBE(38) + char(255) + index(100) + be(100)
        + index(0).repeated(5) + '+' + index(0).repeated(3) + index(101) + index(0);
    const auto limit = shortBE(41) + char(255) + be(1) + index(101) + 'L' + xyz;
    const auto curve = decode(append(body, intersection + limit));
    check(curve.value(100).ref(10) == 101 && !curve.value(100).ref(12) &&
          !curve.value(101).ref(1) && curve.value(101).number(4) == 3., "legacy intersection normalization");
    reject([&] { decode(append(body, intersection)); });

    auto attached = graph;
    attached[60] = {79, {'X','Y','Z'}};
    attached[61] = {80, QVector<double>(26)};
    attached[61].values[1] = 60;
    attached[61].values.append(5.);
    attached[62] = {81, {62,61,7,0,0,0,0,63}};
    const auto triples = shortBE(86) + char(255) + be(2) + index(63) + xyz.repeated(2);
    const auto attribute = encodeLegacyBody(attached);
    const auto evaluated = decode(append(attribute, triples));
    check(evaluated.value(63).type == 86 && evaluated.value(63).values.size() == 6 &&
          evaluated.value(63).number(5) == 3., "legacy attribute triples");
    reject([&] { decode(append(body, triples)); }); // unowned
    reject([&] { decode(append(attribute, triples.chopped(8) + real(-3.14158e13))); });
    reject([&] { decode(append(attribute, QByteArray(triples).replace(3, 4, be(0xffffffff)))); });
    attached[61].values[26] = 1;
    reject([&] { decode(append(encodeLegacyBody(attached), triples)); });
    attached[61].values[26] = 5;
    attached[7].values[1] = 63; // extra reference from a metadata slot on a FACE
    for (int type : {86,87})
        reject([&] { decode(append(encodeLegacyBody(attached), shortBE(type) + triples.sliced(2))); });

    const auto surfaceData = shortBE(125) + char(255) + index(120) + QByteArray(8*8 + 13, '\0')
        + index(121) + index(0).repeated(3);
    const auto curveData = shortBE(135) + char(255) + index(122) + char(2) + index(123);
    const auto surfaceInfo = shortBE(163) + char(255) + index(121) + xyz.repeated(2) + '-' + real(0.).repeated(5);
    const auto curveInfo = shortBE(184) + char(255) + index(123) + xyz.repeated(3) + '+' + real(0.).repeated(4);
    const auto spline = decode(append(body, surfaceData + surfaceInfo + curveData + curveInfo));
    check(spline.value(121).type == 163 && spline.value(123).type == 184, "legacy spline attachments");
    reject([&] { decode(append(body, surfaceData + QByteArray(surfaceInfo).replace('-', '?'))); });
    reject([&] { decode(append(body, curveData + QByteArray(surfaceInfo).replace(3,2,index(123)))); });
    reject([&] { decode(append(body, surfaceData + QByteArray(curveInfo).replace(3,2,index(121)))); });
}
