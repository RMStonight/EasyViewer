#pragma once

#include "cad/XtReader.h"
#include <string_view>

// Shared only at the level of declared fields and typed graph references.
// Physical encoding, framing and document eligibility are separate concerns.
namespace rcv::xt::wire {

using View = std::string_view;
struct Record {
    View fields;
    char array = 0;
};

enum class Schema { V28101, V30000 };

void layout(bool ok);
Record record(int type, Schema schema);
int width(char code);
void validate(Nodes& nodes, Schema schema, const std::function<bool()>& cancelled);

// The geometry layer accesses fields by offset. Even an insertion whose
// primitive type matches its neighbour can change their meaning, so check
// both the edit sequence and the new field definitions exactly.
inline void declaration(int type, Schema schema, int count, auto token, auto shortString, auto descriptor) {
    auto ops = [&](View codes) {
        for (char code : codes) layout(token() == code);
    };
    auto pointer = [&](char op, View name, int cls) {
        layout(token() == op && shortString() == name && descriptor(cls, 0));
    };
    auto scalar = [&](char op, View name, char code) {
        layout(token() == op && shortString() == name && descriptor(0, 0)
               && shortString() == View(&code, 1));
    };
    switch (type) {
    case 10:
    case 12:
        layout(count == (type == 10 ? 19 : 33));
        ops(type == 10 ? "CCCCCCC" : "CCCCCC");
        pointer('I', "mesh", 1006);
        pointer('I', "polyline", 1008);
        if (type == 10) {
            ops("CCCCCCCCCCZ");
            break;
        }
        ops("CCCCCCCD");
        pointer('I', "owner", 1040);
        ops("CCCCCC");
        pointer('I', "boundary_mesh", 1006);
        pointer('I', "boundary_polyline", 1008);
        ops("CCC");
        scalar('A', "index_map_offset", 'd');
        pointer('A', "index_map", 82);
        pointer('A', "node_id_index_map", 82);
        pointer('A', "schema_embedding_map", 82);
        pointer('A', "child", 12);
        scalar('A', "lowest_node_id", 'd');
        ops("Z");
        break;
    case 19:
        layout(count == 8);
        ops("CCCCCCC");
        pointer('A', "owner", 12);
        ops("Z");
        break;
    case 38:
        if (schema == Schema::V28101) {
            layout(count == 255);
            break;
        }
        layout(count == 12);
        ops("CCCCCCCCCCC");
        pointer('A', "intersection_data", 204);
        ops("Z");
        break;
    case 41:
        layout(count == 3);
        ops("C");
        scalar('I', "term_use", 'c');
        ops("CZ");
        break;
    case 70:
        layout(count == 11);
        ops("C");
        scalar('I', "list_type", 'u');
        scalar('I', "notransmit", 'l');
        ops("CCCDCCD");
        scalar('I', "finger_index", 'd');
        pointer('I', "finger_block", 1012);
        ops("CZ");
        break;
    case 74:
        layout(count == 4);
        ops("C");
        scalar('I', "index_map_offset", 'd');
        ops("CCZ");
        break;
    case 204:
        layout(count == 2 && shortString() == "INTERSECTION_DATA");
        shortString(); // description
        layout(shortString() == "uv_type" && descriptor(0, 0) && shortString() == "u");
        layout(shortString() == "values" && descriptor(0, 1) && shortString() == "f");
        ops("T");
        break;
    default:
        layout(count == 255);
    }
}

} // namespace rcv::xt::wire
