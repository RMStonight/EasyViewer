#pragma once

// Included in Controls.cpp after the synthetic byte writers and legacy
// controls. Use a different modeller revision and independent stage IDs.
QByteArray history36001Control() {
    const auto head = [](const QByteArray& kind) {
        const QByteArray desc = ": TRANSMIT FILE (" + kind + ") created by modeller version 3601000";
        const QByteArray name = "SCH_3601000_36001_13006";
        return QByteArray("PS\0\0", 4) + shortBE(desc.size()) + desc + be(name.size()) + name
            + shortBE(231) + be(0);
    };
    const auto layout = char(19) + QByteArray("CCCCCCC") + pointer('I',"mesh",1006)
        + pointer('I',"polyline",1008) + pointer('I',"lattice",222)
        + "CC" + pointer('I',"attdef_list",74) + "CC" + pointer('A',"index_map_offset",0)
        + word("d") + pointer('A',"index_map",82) + pointer('A',"schema_embedding_map",82)
        + pointer('A',"mesh_offset_data",206) + 'Z';
    const auto end = shortBE(1) + index(0);
    const auto world = [&](bool delta, int lattice, int auxiliary) {
        const auto ref = [&](int id) { return delta ? index(id) + char(1) : index(id); };
        return index(6) + ref(0).repeated(9) + ref(lattice) + char(1) + ref(0).repeated(2)
            + be(9) + be(6) + be(0) + ref(0).repeated(2) + ref(auxiliary);
    };
    const auto partition = head("partition") + shortBE(101) + layout;
    const auto deltas = head("deltas") + shortBE(3) + char(255) + index(7) + index(8) + be(9);
    const auto stage = shortBE(4) + char(255) + index(8) + index(10) + index(0).repeated(3)
        + be(0).repeated(3) + be(21) + '\0' + be(6) + end + index(0) + be(1) + shortBE(101) + layout;
    const auto terminal = shortBE(4) + index(10) + index(0) + index(8) + index(0).repeated(2)
        + be(0).repeated(4) + '\0' + be(4) + end;
    const auto replacement = [&](int geometry, int auxiliary) {
        return stage + world(true, geometry, auxiliary) + end;
    };
    const auto packHistory = [&](int baseRef, int deltaRef, int extra, int baseExtra = 0) {
        return section(partition + world(false, baseRef, baseExtra) + end)
            + section(deltas + replacement(deltaRef, extra) + terminal);
    };
    const auto valid = packHistory(0, 0, 0);
    QByteArray version;
    const auto result = k0::inspectHistory(valid, {}, &version, {}, 18000);
    check(version == "3601000" && result["stageCountIncludingTerminal"].toInt() == 2
          && result["worldReplacements"].toInt() == 1, "36001 WORLD replacement");
    const auto base = section(partition + world(false, 0, 0) + end);
    const auto delta = deltas + replacement(0, 0) + terminal;
    const auto badDelta = [&](QByteArrayView key, QByteArrayView value) {
        return base + section(QByteArray(delta).replace(key, value));
    };
    for (const auto& bad : {packHistory(1, 0, 0), packHistory(0, 1, 0), packHistory(0, 0, 1),
                            packHistory(0, 0, 0, 1), valid + 'x', valid.chopped(1),
                            badDelta("3601000", "3601001"), badDelta("lattice", "latticx"),
                            badDelta("mesh_offset_data", "mesh_offset_badx")})
        reject([&] { k0::inspectHistory(bad, {}, nullptr, {}, 18000); });
    reject([&] { k0::inspectHistory(valid, {}); });
    reject([&] { k0::inspectHistory(valid, {}, nullptr, {}, 6000); });
    reject([&] { k0::inspectHistory(valid, section(partition), nullptr, {}, 18000); });
    return valid;
}

sldprt::GeometryStreams configuration36001Control() {
    auto streams = configurationControl();
    streams.layoutVersion = 18000;
    streams.configManager += le(77) + le(2);
    streams.modelStamps += le(9);
    streams.displayStamp = le(11);
    k0::checkConfiguration(streams);
    const auto invalid = [&](auto alter) {
        auto bad = streams;
        alter(bad);
        reject([&] { k0::checkConfiguration(bad); });
    };
    invalid([](auto& s) { s.layoutVersion = 11000; });
    invalid([](auto& s) { s.layoutVersion = 6000; });
    invalid([](auto& s) { s.configManager.chop(8); });
    invalid([](auto& s) { s.configManager += 'x'; });
    invalid([](auto& s) { s.displayStamp = le(12); });
    invalid([](auto& s) { s.displayStamp.clear(); });
    invalid([](auto& s) { s.displayStamp += 'x'; });
    invalid([](auto& s) { s.modelStamps.chop(4); });
    invalid([](auto& s) { s.modelStamps.replace(4, 4, le(12)); });
    return streams;
}
