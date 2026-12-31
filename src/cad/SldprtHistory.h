#pragma once

#include "cad/SldprtNeutral.h"

#include <QHash>
#include <QJsonObject>
#include <QSet>
#include <optional>
#include <string_view>

// This reader recognises only a bodyless WORLD and a linear history of WORLD
// rewrites. Every other profile is inconclusive, including a non-null
// geometry pointer. No identifier in this history addresses LocalBodies.
namespace rcv::sldprt::neutral::history {

inline void declaration(Cursor& c, int layoutVersion = 11000) {
    const bool modern = layoutVersion == 18000, legacy = layoutVersion == 6000;
    check(legacy || modern || layoutVersion == 11000, "unknown WORLD layout");
    auto pointer = [&](char op, std::string_view name, int type) {
        check(c.u8() == op && c.word() == name && c.be16() == type && !c.index(),
              "WORLD pointer declaration");
    };
    check(c.u8() == (legacy ? 15 : modern ? 19 : 17) && c.take(7) == "CCCCCCC", "WORLD declaration");
    if (!legacy) {
        pointer('I', "mesh", 1006);
        pointer('I', "polyline", 1008);
    }
    if (modern) pointer('I', "lattice", 222);
    check(c.take(2) == "CC", "WORLD attributes");
    pointer('I', "attdef_list", 74);
    check(c.take(3) == "CCA" && c.word() == "index_map_offset" && !c.be16()
          && !c.index() && c.word() == "d", "WORLD offset declaration");
    pointer('A', "index_map", 82);
    pointer('A', "schema_embedding_map", 82);
    if (modern) pointer('A', "mesh_offset_data", 206);
    check(c.u8() == 'Z', "WORLD declaration end");
}

struct World {
    int id;
    quint8 flag;
    quint32 highest, current, offset;
    bool operator==(const World&) const = default;
};

inline World readWorld(Cursor& c, bool delta, int layoutVersion) {
    const int id = c.index();
    check(id, "missing WORLD index");
    auto nulls = [&](int count) {
        for (int i = 0; i < count; ++i)
            check(!c.index() && (!delta || c.u8() == 1), "unsupported WORLD reference");
    };
    // 36001 adds one geometry reference before the flag and an auxiliary
    // map after the counters. Check both in base and replacement records.
    const bool modern = layoutVersion == 18000;
    // 20000 predates the extra mesh and polyline references.
    nulls(layoutVersion == 6000 ? 7 : modern ? 10 : 9);
    const auto flag = c.u8();
    check(flag <= 1, "WORLD flag");
    nulls(2);
    const World result{id, flag, c.be32(), c.be32(), c.be32()};
    nulls(modern ? 3 : 2);
    return result;
}

struct Stage {
    int next, previous;
    quint32 current;
    std::optional<World> replacement;
};

inline QJsonObject inspect(QByteArrayView partition, QByteArrayView deltas, QByteArray& version,
                           const Context& ctx, int layoutVersion) {
    Cursor base(partition);
    version = header(base, "partition", layoutVersion);
    check(base.be16() == 101, "expected single WORLD");
    declaration(base, layoutVersion);
    const auto start = readWorld(base, false, layoutVersion);
    check(base.be16() == 1 && base.be16() == 1 && base.empty(), "unexpected base records");

    Cursor c(deltas);
    check(header(c, "deltas", layoutVersion) == version, "delta version mismatch");
    check(c.be16() == 3 && c.u8() == 255, "delta root type");
    const int root = c.index(), first = c.index();
    check(root == start.id + 1 && first == root + 1 && c.be32() == start.highest,
          "delta root linkage");
    QHash<int, Stage> stages;
    QSet<quint32> serials;
    bool declared = false;
    while (c.size() > 4) {
        if (!(stages.size() & 4095)) ctx.check(1 << 20);
        check(stages.size() < 500'000 && c.be16() == 4 && (!stages.empty() || c.u8() == 255),
              "delta stage layout or limit");
        const int id = c.index(), next = c.index(), previous = c.index();
        check(id && id != start.id && id != root && !stages.contains(id), "stage ID collision");
        check(!c.index() && !c.index(), "delta branch");
        check(!c.be32() && !c.be32(), "unsupported insertion/removal bounds");
        const quint32 count = c.be32(), serial = c.be32();
        check(!c.u8(), "delta branch flag");
        Stage stage{next, previous, c.be32(), std::nullopt};
        if (next) {
            check(serial && !serials.contains(serial), "duplicate or missing stage serial");
            serials.insert(serial);
            // Insertions, removals and replacements have distinct sentinels.
            // The word before the replacement list does not give its length.
            check(c.be16() == 1 && c.be16() == 1 && !c.index(), "nonempty insert/remove list");
            const auto limit = c.be32();
            check(count <= limit, "delta count bound");
            auto type = c.be16();
            if (type == 101) {
                if (!declared) {
                    declaration(c, layoutVersion);
                    declared = true;
                }
                stage.replacement = readWorld(c, true, layoutVersion);
                check(limit && stage.replacement->id == start.id, "invalid WORLD replacement");
                type = c.be16();
            }
            check(type == 1 && c.be16() == 1, "unsupported delta replacement");
        } else {
            check(!serial && !count, "delta terminal header");
        }
        stages.insert(id, stage);
    }
    check(c.be16() == 1 && c.be16() == 1 && c.empty(), "delta termination");

    // Physical record order is not a substitute for following both links.
    // All accepted references in every WORLD are null by construction.
    World state = start;
    int rewritten = 0, changed = 0, previous = 0;
    const auto total = stages.size();
    for (int id = first; id; ) {
        if (!(stages.size() & 4095)) ctx.check();
        auto it = stages.find(id);
        check(it != stages.end() && it->previous == previous, "broken or cyclic stage chain");
        if (!previous) check(it->current == start.current, "delta first-stage ID mismatch");
        if (it->replacement) {
            ++rewritten;
            if (state != *it->replacement) ++changed;
            state = *it->replacement;
        }
        previous = id;
        id = it->next;
        stages.erase(it);
    }
    check(stages.empty(), "disconnected delta stages");
    return {{"ordinaryBaseWorldOnly", true}, {"stageCountIncludingTerminal", total},
            {"worldReplacements", rewritten}, {"distinctFromPreviousWorld", changed},
            {"insertions", 0}, {"removals", 0}, {"ordinaryHistoryBodies", 0},
            {"ordinaryHistoryLinksChecked", true}, {"localBodyOwnershipProven", false}};
}

} // namespace rcv::sldprt::neutral::history

namespace rcv::sldprt::neutral {

inline QJsonObject inspectHistory(QByteArrayView partition, QByteArrayView ghost, QByteArray* modeller = nullptr,
                                 const Context& ctx = {}, int layoutVersion = 11000) {
    check(layoutVersion == 6000 || layoutVersion == 11000 || (layoutVersion == 18000 && ghost.empty()),
          "unverified history layout or ghost partition");
    Cursor source(partition);
    qint64 total = 0;
    const auto base = inflateSection(source, total, ctx);
    const auto deltas = inflateSection(source, total, ctx);
    check(source.empty(), "extra partition section");
    QByteArray version;
    auto result = history::inspect(base, deltas, version, ctx, layoutVersion);
    if (!ghost.empty()) {
        Cursor auxiliary(ghost);
        const auto data = inflateSection(auxiliary, total, ctx);
        Cursor cursor(data);
        check(auxiliary.empty() && header(cursor, "partition", layoutVersion) == version && !cursor.empty(),
              "unexpected ghost partition framing");
        verifyPointGhost(cursor, ctx, layoutVersion);
    }
    if (modeller) *modeller = version;
    result.insert("pointOnlyGhostVerified", !ghost.empty());
    return result;
}

} // namespace rcv::sldprt::neutral
