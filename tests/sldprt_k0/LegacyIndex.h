#pragma once

// A synthetic single-configuration CFB. Both native bodies use FACE 7,
// the stored geometry order is reversed, and no carrier block is present
// in the display. Only the body ID + local face ID can bind these picks.
QByteArray legacyWorldDeclaration() {
    return char(15) + QByteArray(9,'C') + pointer('I',"attdef_list",74) + "CC"
        + pointer('A',"index_map_offset",0) + word("d") + pointer('A',"index_map",82)
        + pointer('A',"schema_embedding_map",82) + 'Z';
}

QByteArray legacyPartitionControl() {
    const auto world = shortBE(101) + legacyWorldDeclaration();
    const auto end = shortBE(1) + index(0);
    const auto state = [&](bool delta, int body) {
        const auto ref = [&](int i) { return index(i) + (delta ? QByteArray(1,1) : QByteArray()); };
        return index(1) + ref(0).repeated(2) + ref(body) + ref(0).repeated(4) + char(1)
            + ref(0).repeated(2) + be(6) + be(5) + be(0) + ref(0).repeated(2);
    };
    const auto partition = legacyHeader("(partition) ") + world;
    const auto history = legacyHeader("(deltas) ") + shortBE(3) + char(255) + index(2) + index(3)
        + be(6) + shortBE(4) + char(255) + index(3) + index(4) + index(0).repeated(3)
        + be(0).repeated(3) + be(10) + char(0) + be(5) + end + index(0) + be(1) + world;
    const auto terminal = shortBE(4) + index(4) + index(0) + index(3) + index(0).repeated(2)
        + be(0).repeated(4) + char(0) + be(0) + end;
    const auto make = [&](int base, int replacement) {
        return section(partition + state(false,base) + end)
            + section(history + state(true,replacement) + end + terminal);
    };
    const auto valid = make(0,0);
    check(k0::inspectHistory(valid,{},nullptr,{},6000)["worldReplacements"].toInt() == 1, "legacy history");
    for (auto bad : {make(1,0),make(0,1),valid + 'x'})
        reject([&] { k0::inspectHistory(bad,{},nullptr,{},6000); });
    return valid;
}

// Minimal point-only auxiliary partition. All IDs are local to this
// partition, and the attribute identifies the purpose of the reference.
QByteArray legacyPointControl() {
    const auto real = [](double value) { return bytes(qToBigEndian(std::bit_cast<quint64>(value))); };
    const auto nil = index(0);
    const auto item = [](int type,int id) { return shortBE(type) + legacyDeclaration(type) + index(id); };
    const auto array = [](int type,int id,int n) {
        return shortBE(type) + legacyDeclaration(type) + be(n) + index(id);
    };
    auto data = legacyHeader("(partition) ") + shortBE(101) + legacyWorldDeclaration() + index(1)
        + nil.repeated(2) + index(2) + nil.repeated(4) + char(1) + nil + index(12)
        + be(12) + be(12) + be(0) + nil.repeated(2);
    data += item(12,2) + be(2) + index(9) + nil.repeated(5) + real(1000) + real(1.e-8)
        + nil.repeated(3) + char(1) + index(1) + char(1) + char(1)
        + index(3) + nil.repeated(2) + index(5) + index(6) + nil + index(4) + be(0) + nil.repeated(3);
    data += item(13,3) + be(3) + nil + index(2) + nil.repeated(3) + index(4) + index(6) + nil;
    data += item(18,4) + be(4) + nil.repeated(4) + index(5) + real(1.e-8) + index(2);
    data += item(29,5) + be(5) + nil + index(4) + nil.repeated(2) + real(0.).repeated(3);
    data += item(19,6) + be(6) + nil + index(2) + nil.repeated(2) + index(3) + 'V';
    const QByteArray name = "GHOST_REF_BODY_ID_2001";
    data += array(79,7,name.size()) + name;
    data += array(80,8,0) + nil + index(7) + be(1) + QByteArray(8,0) + nil + QByteArray(14,0);
    data += array(81,9,2) + be(9) + index(8) + index(2) + nil.repeated(5) + index(10);
    data += array(82,10,1) + be(1);
    data += item(70,11) + be(11) + QByteArray(2,0) + nil.repeated(3) + be(1).repeated(3) + index(12) + nil;
    data += array(74,12,1) + be(1) + be(1) + nil + index(8);
    return section(data + shortBE(1) + nil);
}

void legacyIndexControls() {
    using namespace sldtest::mesh_detail;
    const auto history = legacyPartitionControl();
    const auto ghost = legacyPointControl();
    check(k0::inspectHistory(history,ghost,nullptr,{},6000)["pointOnlyGhostVerified"].toBool(), "legacy ghost");
    const Drawing a{46.271839,23.587193}, b{48.,20.,10.,0.,5.,true};
    auto geometry = [](const Drawing& spec, int body) {
        auto nodes = spec.body(false);
        nodes[43].values[0] = body;
        return entry('A',section(encodeLegacyBody(nodes)));
    };
    const auto bodies = le(2) + geometry(b,2) + geometry(a,1);
    Writer writer;
    writer.version = 6000;
    auto display = writer.write({Group{Face{{a.strip()}}}, Group{Face{{b.strip(true)}}}});
    for (int i = 0; i < 2; ++i) {
        auto group = display.data() + writer.legacyGroups[i];
        qToLittleEndian<quint32>(100+i, group-4);
        qToLittleEndian<quint32>(7, group+24);
    }
    QTemporaryDir dir;
    check(dir.isValid(), "legacy temporary directory");
    const auto path = dir.filePath("legacy.SLDPRT");
    const auto open = [&](const QByteArray& mesh, const QByteArray& local) {
        const auto packed = sldtest::legacyPart(mesh,history,ghost,local);
        QFile file(path);
        check(file.open(QIODevice::WriteOnly|QIODevice::Truncate) && file.write(packed) == packed.size(),
              "legacy test file");
        file.close();
        const auto preview = importSldprt(path,120).document;
        check(preview && preview->sldprt && !preview->hasSldprtIndex() &&
              preview->sldprt->saved.size() == 2, "legacy preview");
        return publish(path,*preview);
    };
    auto result = open(display,bodies);
    check(result.document && result.document->hasSldprtIndex(), "legacy index publication");
    const auto& doc = *result.document;
    EditAccuracy accuracy;
    const auto initial = verifyDrawing(doc,a,accuracy);
    verifyDrawing(doc,b,accuracy,2);

    // Reuse the identical saved display and both FACE IDs. Only the
    // double-precision source can distinguish this diameter change.
    Drawing refined = a;
    refined.diameter += 5.e-7;
    check(a.strip() == refined.strip(), "legacy display changed");
    const auto edited = open(display,le(2)+geometry(refined,1)+geometry(b,2));
    check(edited.document && edited.document->hasSldprtIndex(), "legacy edit publication");
    verifyDrawing(*edited.document,refined,accuracy);
    verifyDrawing(*edited.document,b,accuracy,2);
    check(accuracy.measurements == 24 && !sldprt::owns(*edited.document,initial)
          && !measure(*edited.document,MeasureMode::Diameter,initial).ok(), "stale legacy selection");
    std::printf("Synthetic layout 6000, %d analytic measurements, maximum dimension or position error %.9g mm\n",
                accuracy.measurements,accuracy.maxError);
    auto rejectIndex = [](const ImportResult& r) {
        check(!r.document && r.code == ImportError::UnsupportedGeometry, "inconsistent legacy geometry");
    };
    rejectIndex(open(display,le(2)+geometry(a,1)+geometry(b,1)));
    rejectIndex(open(display,le(2)+geometry(a,2)+geometry(b,1)));
    for (int offset : {-4,0,24}) {
        auto damaged = display;
        qToLittleEndian<quint32>(offset == -4 ? 100 : offset == 0 ? 21 : 99,
                                  damaged.data()+writer.legacyGroups[1]+offset);
        rejectIndex(open(damaged,bodies));
    }
}
