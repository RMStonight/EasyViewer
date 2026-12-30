#pragma once

#include <QByteArray>

// Synthetic SCH_30000 sheet in metres. One translated instance of a triangle
// with local vertices (0,0,0), (30,0,0), (0,40,0) mm. The 50 mm hypotenuse
// runs from vertex 20 to 21. Translation is (100,200,300) mm.
inline QByteArray xtSample() {
    return R"XT(**ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz****
**PARASOLID !"#$%&'()*+,-./:;<=>?@[\]^_`{|}~0123456789****
**PART1;FORMAT=text;GUISE=transmit;
**PART2;SCH=SCH_3000000_30000;USFLD_SIZE=0;
**PART3;
**END_OF_HEADER*********************************************************
T51 : TRANSMIT FILE created by modeller version 300000023 SCH_3000000_30000_1300
6205 0
 10 19 CCCCCCCI4 mesh1006 0 I8 polyline1008 0 CCCCCCCCCCZ
1 2 0 0 0 0 0 0 0 0 0 1e3 1e-8 0 0 0 1 0 1 2
 11 255 2 1 0 1 4 3 1 0 0 0 0
 100 255 3 2 2 0 0 1 0 0 0 1 0 0 0 1 .1 .2 .3 1 1 ?
12 33 CCCCCCI4 mesh1006 0 I8 polyline1008 0 CCCCCCCDI5 owner1040 0
 CCCCCCI13 boundary_mesh1006 0 I17 boundary_polyline1008 0
 CCCA16 index_map_offset0 0 1 dA9 index_map82 0 A17 node_id_index_map82 0
 A20 schema_embedding_map82 0 A5 child12 0 A14 lowest_node_id0 0 1 dZ
4 27 0 0 0 0 0 0 0 0 1e3 1e-8 2 0 0 1 0 3 1 6 9 25 22 0 0 5 10 19 0 0 0 0 0 0
 19 8 CCCCCCCA5 owner12 0 Z5 5 0 4 0 0 6 V0
 13 255 6 6 0 4 0 7 0 0 5 7
 14 255 7 7 0 ?0 0 8 6 9 +0 0 0 0 6
 15 255 8 8 0 13 7 0
 50 255 9 9 0 7 0 0 0 +0 0 0 0 0 1 1 0 0
 16 255 10 10 0 ?13 0 11 25 0 0 4
 16 11 11 0 ?14 10 12 26 0 0 4
 16 12 12 0 ?15 11 0 27 0 0 4
 17 255 13 0 8 14 15 20 16 10 0 17 +
17 14 0 8 15 13 21 17 11 0 18 +
17 15 0 8 13 14 19 18 12 0 16 +
17 16 0 0 0 0 19 13 10 0 0 -
17 17 0 0 0 0 20 14 11 0 0 -
17 18 0 0 0 0 21 15 12 0 0 -
18 255 19 19 0 15 0 20 22 ?4
 18 20 20 0 13 19 21 23 ?4
 18 21 21 0 14 20 0 24 ?4
 29 255 22 22 0 19 23 0 0 0 0
 29 23 23 0 20 24 22 .03 0 0
 29 24 24 0 21 0 23 0 .04 0
 30 255 25 25 0 10 26 0 0 +0 0 0 1 0 0
 30 26 26 0 11 27 25 0 +.03 0 0 -.6 .8 0
 30 27 27 0 12 0 26 0 +0 .04 0 0 -1 0
 1 0
)XT";
}

// A sampled intersection bounds the first side of the same triangle. The
// 28101 intersection ends with its two limits, directly before the chart.
inline QByteArray xtSample28101() {
    auto raw = xtSample();
    raw.replace("300000023", "290000023").replace("SCH_3000000_30000", "SCH_2900000_28101");
    raw.replace("6205 0", "6204 0");
    raw.replace("30 255 25 25 0 10 26 0 0 +0 0 0 1 0 0", R"XT(38 255 25 25 0 10 26 0 0 +9 9 28 0 0
 40 255 3 28 0 0 3 .001 0 0 0 0 0 0 .015 -.005 0 .03 0 0)XT");
    raw.replace("30 26 26 0", "30 255 26 26 0");
    return raw;
}
