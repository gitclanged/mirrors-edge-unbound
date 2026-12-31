// Pane interiors in source texels. Each grid gives left, top, right, bottom,
// then column count and pitch, row count and pitch. Bounds exclude the bars.
inline constexpr Grid panes_bd_20_03_da[] = {{34, 42, 44, 88, 8, 14.5f}, {34, 92, 44, 119, 8, 14.5f}};
// The mesh mirrors the first half-pane at v=214. Cover the full
// texel at that join to avoid a false bar down the middle.
inline constexpr Grid panes_bd_01_01_da[] = {{5, 212, 61, 235, 8, 64}, {5, 239, 61, 278, 8, 64},
    {6, 300, 61, 338, 8, 64}, {6, 343, 61, 381, 8, 64}, {6, 386, 61, 425, 8, 64}};
inline constexpr Grid panes_bd_08_03_da[] = {{284, 7, 314, 41, 1, 0, 4, 64}, {320, 7, 362, 41, 1, 0, 4, 64},
    {368, 7, 397, 41, 1, 0, 4, 64}, {404, 7, 448, 41, 1, 0, 4, 64}, {454, 7, 483, 41, 1, 0, 4, 64}};
inline constexpr Grid panes_bd_10_04_da[] = {{21, 53, 57, 110, 5, 206, 2, 110}, {85, 53, 114, 110, 5, 206, 2, 110},
    {142, 53, 179, 110, 5, 206, 2, 110}, {2, 556, 23, 572, 24, 26.7f, 3, 105}, {2, 579, 23, 600, 24, 26.7f, 3, 105},
    {2, 607, 23, 623, 24, 26.7f, 3, 105}};
inline constexpr Grid panes_vista_2_s[] = {{1734, 4, 1737, 8, 39, 4, 6, 6}, {1402, 9, 1435, 13, 1, 0, 3, 8},
    {1462, 9, 1510, 13, 1, 0, 3, 8}, {877, 12, 892, 406}, {984, 13, 1030, 16, 1, 0, 2, 5},
    {1112, 15, 1117, 349, 12, 7.364f}, {1208, 15, 1216, 349}, {1219, 15, 1224, 349, 7, 7.5f}, {1271, 15, 1278, 349},
    {476, 20, 503, 40}, {611, 20, 638, 235}, {752, 22, 819, 26, 1, 0, 8, 13.714f}, {986, 23, 1028, 26, 1, 0, 2, 5},
    {1440, 36, 1447, 44, 2, 10, 2, 21}, {217, 41, 226, 86}, {231, 41, 245, 86, 3, 18}, {287, 42, 302, 86},
    {1734, 43, 1737, 47, 39, 4, 9, 6.25f}, {476, 48, 502, 59}, {1403, 49, 1435, 53, 1, 0, 23, 8},
    {1462, 49, 1510, 53, 1, 0, 45, 8}, {641, 50, 654, 56, 1, 0, 13, 13.5f}, {682, 50, 700, 56, 1, 0, 13, 13.5f},
    {53, 63, 100, 141}, {505, 71, 509, 75, 2, 19, 15, 10.857f}, {1440, 75, 1447, 82, 1, 0, 5, 39},
    {1588.25f, 76, 1590.75f, 80, 32, 4, 10, 6.222f}, {923, 77, 990, 81, 1, 0, 4, 13.667f},
    {1565, 83, 1571, 98, 2, 10, 2, 38}, {401, 86, 418, 92, 1, 0, 13, 12.083f}, {443, 86, 467, 92, 1, 0, 13, 12.083f},
    {1450, 86, 1457, 93, 1, 0, 9, 9.625f}, {1000, 97, 1014, 406}, {1734, 100, 1737, 104, 39, 4, 4, 6.667f},
    {231, 107, 245, 405, 3, 18}, {287, 107, 301, 405, 3, 19}, {341, 107, 350, 405}, {217, 108, 226, 404},
    {572, 131, 581, 137, 2, 14, 7, 13.667f}, {1734, 134, 1737, 138, 39, 4, 6, 6},
    {1588.25f, 141, 1590.75f, 145, 32, 4, 7, 6.333f}, {752, 156, 819, 160, 1, 0, 8, 13.571f},
    {923, 156, 990, 160, 1, 0, 8, 13.571f}, {1565, 157, 1571, 177, 2, 10}, {53, 169, 100, 287},
    {1734, 173, 1737, 177, 39, 4, 9, 6.25f}, {1588.25f, 186, 1590.75f, 190, 32, 4, 6, 6},
    {1450, 222, 1457, 245, 1, 0, 2, 61}, {1588.25f, 224, 1590.75f, 228, 32, 4, 5, 6.5f},
    {1734, 230, 1737, 234, 39, 4, 4, 6.667f}, {1400, 233, 1435, 237, 1, 0, 22, 8}, {1440, 241, 1447, 247, 1, 0, 6, 8.4f},
    {600, 273, 605, 290, 7, 10}, {1734, 277, 1737, 281, 39, 4, 6, 6}, {1588.25f, 278, 1590.75f, 282, 32, 4, 6, 6},
    {464, 283, 476, 315}, {514, 284, 524, 288, 1, 0, 12, 9.818f}, {398, 287, 401, 290, 2, 15, 15, 7.929f},
    {432, 287, 435, 290, 2, 15, 15, 7.929f}, {559, 287, 563, 291, 2, 15, 15, 8},
    {1440, 293, 1447, 298, 1, 0, 13, 8.417f}, {620, 294, 625, 305, 5, 10}, {752, 297, 819, 301, 1, 0, 8, 13.571f},
    {923, 297, 990, 301, 1, 0, 8, 13.571f}, {53, 315, 100, 403}, {1734, 316, 1737, 320, 39, 4, 9, 6.25f},
    {1588.25f, 317, 1590.75f, 321, 32, 4, 13, 6.25f}, {585, 325, 673, 329}, {465, 333, 476, 337, 2, 15, 7, 9.667f},
    {1734, 373, 1737, 377, 39, 4, 4, 6.667f}, {4, 417, 10, 476, 10, 10}, {148.25f, 418, 150.75f, 422, 25, 4, 14, 6.154f},
    {1253, 418, 1270, 421, 2, 42, 33, 5.5f}, {1007, 425, 1010, 429, 1, 0, 36, 6}, {1055, 425, 1058, 429, 1, 0, 36, 6},
    {1092, 427, 1106, 430, 3, 19.5f, 31, 5.5f}, {1183, 427, 1195, 430, 2, 17, 31, 5.5f},
    {1593, 427, 1606, 432, 3, 29.5f, 3, 13}, {1375, 428, 1388, 433, 2, 29, 13, 25.333f},
    {1467, 428, 1480, 432, 2, 30, 3, 26}, {1531, 428, 1544, 433, 2, 29, 13, 25.333f},
    {1274, 431, 1278, 434, 2, 12, 42, 4}, {1685, 434, 1698, 443, 2, 35, 12, 25.364f}, {946, 437, 949, 441, 1, 0, 34, 6},
    {950, 443, 953, 447, 1, 0, 33, 6}, {1685, 448, 1698, 454, 2, 35, 12, 25.364f}, {942, 449, 945, 453, 1, 0, 32, 6},
    {1003, 449, 1006, 453, 1, 0, 32, 6}, {938, 455, 941, 459, 1, 0, 31, 6}, {934, 461, 937, 465, 1, 0, 30, 6},
    {1772, 461, 1777, 467, 6, 25.8f, 7, 19.833f}, {1924, 461, 1945, 472, 2, 49, 7, 19.833f},
    {1468, 470, 1481, 474, 2, 28, 11, 25.3f}, {930, 473, 933, 477, 1, 0, 28, 6}, {1059, 473, 1062, 477, 1, 0, 28, 6},
    {926, 479, 929, 483, 1, 0, 27, 6}, {788.25f, 485, 790.75f, 489, 14, 4, 26, 6}, {894, 485, 897, 489, 4, 4, 26, 6},
    {2, 490, 6, 526, 20, 6, 2, 45}, {954, 503, 957, 507, 1, 0, 23, 6}, {1011, 504, 1014, 507, 10, 4, 23, 5.955f},
    {1468, 504, 1481, 508, 2, 28, 8, 25.571f}, {148.25f, 516, 150.75f, 520, 25, 4, 5, 6},
    {148.25f, 558, 150.75f, 562, 25, 4, 14, 6}, {2, 580, 6, 816, 20, 6}, {268.25f, 598, 270.75f, 602, 20, 4, 14, 6.154f},
    {1772, 617, 1777, 623, 6, 25.8f, 7, 19.833f}, {1924, 618, 1945, 629, 2, 49, 6, 19.8f},
    {1092, 628, 1109, 631, 2, 42, 33, 5.5f}, {1114, 638, 1118, 641, 2, 11, 43, 4},
    {1174, 639, 1185, 642, 2, 17, 31, 5.5f}, {1240, 639, 1254, 642, 2, 19, 31, 5.5f},
    {1278, 639, 1286, 642, 1, 0, 31, 5.5f}, {776.25f, 653, 778.75f, 657, 20, 4, 27, 6},
    {882, 653, 885, 657, 6, 4, 27, 6}, {906, 653, 909, 657, 1, 0, 26, 6}, {926, 653, 929, 657, 10, 4, 27, 6},
    {991, 653, 994, 657, 21, 4, 27, 6}, {148.25f, 654, 150.75f, 658, 25, 4, 5, 6.25f},
    {268.25f, 696, 270.75f, 700, 20, 4, 2, 6}, {1468, 707, 1481, 711, 2, 28, 2, 26},
    {268.25f, 720, 270.75f, 724, 20, 4, 4, 6}, {1615, 829, 1623, 832, 2, 13, 62, 6},
    {1641, 829, 1649, 832, 4, 13, 10, 6}, {1209, 830, 1220, 833, 1, 0, 19, 9.333f},
    {1225, 830, 1272, 833, 1, 0, 19, 9.333f}, {1277, 830, 1290, 833, 1, 0, 19, 9.333f},
    {1296, 830, 1302, 833, 1, 0, 19, 9.333f}, {1308, 830, 1359, 833, 1, 0, 19, 9.333f},
    {1364, 830, 1377, 833, 1, 0, 19, 9.333f}, {1383, 830, 1452, 833, 1, 0, 19, 9.333f},
    {1458, 830, 1470, 833, 1, 0, 19, 9.333f}, {1476, 830, 1527, 833, 1, 0, 19, 9.333f},
    {1532, 830, 1545, 833, 1, 0, 19, 9.333f}, {1550, 830, 1604, 833, 1, 0, 19, 9.333f},
    {363, 832, 375, 835, 2, 18, 15, 9.286f}, {399, 832, 406, 835, 1, 0, 15, 9.286f}, {1739, 832, 1742, 836, 8, 4, 8, 7},
    {1793, 832, 1801, 835, 3, 13, 9, 6}, {561, 841, 574, 845, 2, 52, 16, 14.667f},
    {676, 841, 685, 846, 2, 13, 16, 14.733f}, {705, 841, 714, 846, 4, 14.667f, 16, 14.733f},
    {769, 841, 778, 846, 2, 14, 16, 14.733f}, {807, 843, 810, 847, 2, 5, 7, 14.667f},
    {825, 843, 828, 847, 2, 5, 7, 14.667f}, {843, 843, 846, 847, 2, 5, 7, 14.667f},
    {861, 843, 864, 847, 2, 5, 7, 14.667f}, {886, 843, 889, 847, 2, 5, 7, 14.667f},
    {904, 843, 907, 847, 2, 5, 7, 14.667f}, {922, 843, 925, 847, 2, 5, 7, 14.667f}, {1647, 897, 1655, 900, 6, 13, 14, 6},
    {1739, 901, 1742, 905, 8, 4, 12, 7}, {1878, 901, 1881, 905, 8, 4, 12, 7}, {1793, 902, 1801, 905, 3, 13, 14, 6},
    {13, 929, 26, 933, 2, 17, 15, 9.357f}, {49, 929, 81, 933, 1, 0, 15, 9.357f}, {86, 929, 100, 933, 2, 19, 15, 9.357f},
    {123, 929, 150, 933, 1, 0, 15, 9.357f}, {1647, 983, 1655, 990, 6, 13}, {1647, 994, 1655, 997, 2, 13, 17, 6},
    {1673, 994, 1681, 997, 4, 13, 5, 6}, {1793, 999, 1801, 1002, 3, 13, 17, 6}, {1739, 1000, 1742, 1004, 8, 4, 14, 7},
    {1878, 1000, 1881, 1004, 8, 4, 14, 7}, {1918, 1029, 1921, 1033, 4, 4, 10, 7},
    {1944.25f, 1029, 1946.75f, 1033, 8, 4, 10, 7}, {298, 1030, 302, 1034, 1, 0, 15, 9.214f},
    {325, 1030, 358, 1034, 1, 0, 3, 9}, {363, 1030, 377, 1034, 2, 18, 3, 9}, {1206, 1030, 1217, 1033, 1, 0, 18, 9.353f},
    {1223, 1030, 1273, 1033, 3, 73.5f, 18, 9.353f}, {1278, 1030, 1291, 1033, 1, 0, 18, 9.353f},
    {1351, 1030, 1364, 1033, 1, 0, 18, 9.353f}, {1424, 1030, 1437, 1033, 1, 0, 18, 9.353f},
    {1680, 1030, 1688, 1033, 3, 13, 14, 6}, {164, 1032, 175, 1036, 1, 0, 15, 11.786f},
    {180, 1032, 218, 1036, 1, 0, 15, 11.786f}, {224, 1032, 240, 1036, 3, 21, 15, 11.786f},
    {846, 1056, 849, 1060, 4, 20, 4, 14.667f}, {1134, 1057, 1138, 1061, 4, 19.667f, 4, 14.667f},
    {312, 1068, 322, 1072, 1, 0, 6, 9}, {327, 1068, 340, 1072, 1, 0, 6, 9}, {345, 1068, 378, 1072, 1, 0, 6, 9},
    {383, 1068, 397, 1072, 1, 0, 6, 9}, {65, 1082, 101, 1086, 1, 0, 3, 10}, {106, 1082, 121, 1086, 2, 20, 3, 10},
    {665, 1099, 678, 1103, 2, 52, 2, 15}, {1647, 1107, 1655, 1110, 2, 13, 15, 6}, {1793, 1112, 1801, 1115, 3, 13, 15, 6},
    {1739, 1114, 1742, 1118, 8, 4, 12, 7}, {1878, 1114, 1881, 1118, 8, 4, 12, 7}, {1918, 1115, 1921, 1119, 4, 4, 12, 7},
    {1944.25f, 1115, 1946.75f, 1119, 8, 4, 12, 7}, {312, 1124, 322, 1128, 1, 0, 9, 9.125f},
    {327, 1124, 340, 1128, 1, 0, 9, 9.125f}, {345, 1124, 378, 1128, 1, 0, 9, 9.125f},
    {383, 1124, 397, 1128, 1, 0, 9, 9.125f}, {1680, 1127, 1688, 1130, 3, 13, 12, 6},
    {665, 1134, 678, 1138, 2, 52, 2, 14}, {665, 1170, 678, 1174, 2, 52, 2, 15}};
inline constexpr Grid panes_bd_15_01_da[] = {{4, 71, 37, 122, 18, 40, 2, 128}, {764, 71, 795, 122, 1, 0, 2, 128}};
inline constexpr Grid panes_bd_15_03_da[] = {{15, 5, 69, 60, 2, 243, 4, 64}, {75, 5, 120, 60, 2, 243, 4, 64},
    {138, 5, 183, 60, 2, 243, 4, 64}, {189, 5, 241, 60, 2, 243, 4, 64}};
inline constexpr Grid panes_bd_16_01_d[] = {{79, 4, 177, 71, 1, 0, 4, 128}, {590, 4, 688, 71, 2, 256, 4, 128}};
inline constexpr Grid panes_bd_16_04_d[] = {{42, 62, 89, 94}, {153, 62, 199, 94}, {399, 320, 420, 342, 2, 66}};
inline constexpr Grid panes_bd_16_05_d[] = {{4, 3, 434, 65, 1, 0, 2, 128}, {594, 3, 1018, 65, 1, 0, 2, 128}};
inline constexpr Grid panes_bd_17_01_d[] = {{4, 2, 58, 40, 1, 0, 4, 128}, {64, 2, 186, 40, 3, 129, 4, 128},
    {452, 2, 474, 40, 1, 0, 4, 128}, {554, 2, 574, 40, 1, 0, 4, 128}, {580, 2, 703, 40, 3, 129, 4, 128},
    {969, 2, 1022, 40, 1, 0, 4, 128}, {4, 72, 58, 111, 1, 0, 4, 128}, {64, 72, 186, 111, 3, 129, 4, 128},
    {452, 72, 474, 111, 1, 0, 4, 128}, {554, 72, 574, 111, 1, 0, 4, 128}, {580, 72, 703, 111, 3, 129, 4, 128},
    {969, 72, 1022, 111, 1, 0, 4, 128}};
inline constexpr Grid panes_bd_18_01_da[] = {{9, 29, 63, 97, 13, 73.2f, 4, 128}};
inline constexpr Grid panes_bd_18_04_da[] = {{4, 369, 30, 451, 4, 31}, {158, 369, 183, 451, 3, 32},
    {287, 369, 311, 451, 4, 31.6f}};
inline constexpr Grid panes_bd_18_05_d[] = {{4, 39, 70, 101, 14, 73, 2, 128}, {4, 109, 70, 117, 14, 73, 2, 128}};
inline constexpr Grid panes_bd_19_01_d[] = {{11, 1, 30, 62, 4, 32, 2, 64}};
inline constexpr Grid panes_bd_19_03_d[] = {{3, 507, 57, 643}, {62, 507, 121, 643}, {174, 506, 229, 643},
    {234, 506, 286, 643}, {291, 506, 340, 643}, {390, 506, 449, 643}, {454, 506, 510, 643}, {85, 844, 129, 1009, 2, 282},
    {138, 844, 181, 900, 2, 178}, {138, 908, 181, 1009, 2, 178}, {194, 844, 303, 900}, {194, 916, 303, 1009}};
inline constexpr Grid panes_bd_20_01_s[] = {{7, 14, 31, 46, 13, 39.4f, 8, 64}};
inline constexpr Grid panes_bd_20_02_da[] = {{301, 37, 325, 62, 1, 0, 8, 128}, {301, 73, 325, 93, 1, 0, 8, 128}};
inline constexpr Grid panes_bd_21_01_d[] = {{76, 63, 113, 87, 2, 92}, {76, 93, 113, 109, 2, 92},
    {306, 63, 342, 87, 2, 92}, {306, 93, 342, 109, 2, 92}, {76, 166, 113, 201, 2, 92}, {76, 207, 113, 228, 2, 92},
    {306, 166, 342, 201, 2, 92}, {306, 207, 342, 228, 2, 92}, {76, 302, 113, 337, 2, 92}, {76, 343, 113, 366, 2, 92},
    {306, 302, 342, 337, 2, 92}, {306, 343, 342, 366, 2, 92}, {76, 422, 113, 454, 2, 92}, {76, 461, 113, 485, 2, 92},
    {306, 422, 342, 454, 2, 92}, {306, 461, 342, 485, 2, 92}};
inline constexpr Grid panes_bd_21_02_d[] = {{113, 41, 155, 125, 1, 0, 2, 128}};
inline constexpr Grid panes_bd_23_03_d[] = {{137, 471, 155, 502, 2, 23}, {184, 471, 202, 502, 2, 23},
    {441, 471, 459, 502, 2, 23}, {488, 471, 506, 502, 2, 23}, {601, 471, 619, 502, 2, 23, 2, 132},
    {648, 471, 666, 502, 2, 23, 2, 132}, {917, 471, 935, 502, 2, 23, 2, 132}, {964, 471, 982, 502, 2, 23, 2, 132}};
inline constexpr Grid panes_bd_01_02_da[] = {{23, 564, 120, 640, 4, 127, 5, 82}};
inline constexpr Grid panes_bd_01_03_da[] = {{23, 161, 47, 222, 2, 513, 2, 68}, {153, 161, 174, 222, 2, 513, 2, 68},
    {281, 161, 301, 222, 2, 513, 2, 68}, {402, 161, 426, 222, 2, 513, 2, 68}};
inline constexpr Grid panes_bd_02_03_da[] = {{34, 45, 55, 85, 1, 0, 4, 128}, {969, 45, 988, 85, 1, 0, 4, 128}};
inline constexpr Grid panes_bd_02_01_da[] = {{48, 11, 257, 45, 4, 240, 4, 128}, {48, 50, 71, 85, 4, 240, 4, 128},
    {80, 50, 140, 85, 4, 240, 4, 128}, {149, 50, 225, 85, 4, 240, 4, 128}, {233, 50, 257, 85, 4, 240, 4, 128}};
inline constexpr Grid panes_bd_03_02_d[] = {{79, 10, 173, 58, 1, 0, 4, 128}, {186, 10, 286, 58, 5, 113.5f, 4, 128},
    {753, 10, 838, 58, 1, 0, 4, 128}, {853, 10, 952, 58, 1, 0, 4, 128}};
inline constexpr Grid panes_bd_04_01_da[] = {{6, 5, 42, 61, 2, 256, 4, 128}, {51, 5, 105, 61, 2, 256, 4, 128},
    {114, 5, 168, 61, 2, 256, 4, 128}, {178, 5, 213, 61, 2, 256, 4, 128}, {520, 5, 557, 61, 2, 46, 4, 128}};
inline constexpr Grid panes_bd_04_02_da[] = {{150, 55, 190, 99, 1, 0, 4, 128}, {697, 35, 711, 90, 2, 162, 4, 125}};
inline constexpr Grid panes_bd_06_02_d[] = {{121, 299, 138, 317, 2, 20, 4, 146}, {241, 299, 257, 317, 2, 20, 4, 146},
    {422, 299, 439, 317, 2, 20, 4, 146}, {542, 299, 558, 317, 2, 20, 4, 146}, {19, 240, 36, 254, 2, 301, 5, 146}};
inline constexpr Grid panes_bd_07_01_d[] = {{9, 59, 47, 117, 11, 45.8f, 2, 128}};
inline constexpr Grid panes_bd_07_02_da[] = {{22, 8, 98, 61, 5, 85.4f, 4, 128}, {599, 7, 674, 60, 5, 85.4f, 4, 128}};
inline constexpr Grid panes_bd_07_03_da[] = {{5, 7, 36, 24, 6, 85.2f, 4, 128}, {5, 30, 36, 123, 6, 85.2f, 4, 128},
    {54, 7, 84, 24, 6, 85.2f, 4, 128}, {54, 30, 84, 123, 6, 85.2f, 4, 128}, {743, 2, 797, 58, 1, 0, 8, 64},
    {811, 2, 868, 58, 1, 0, 8, 64}, {887, 2, 949, 58, 1, 0, 8, 64}, {963, 2, 1012, 58, 1, 0, 8, 64}};
inline constexpr Grid panes_bd_07_04_da[] = {{43, 70, 71, 115, 1, 0, 4, 117}, {96, 70, 125, 115, 2, 52, 4, 117},
    {225, 70, 249, 115, 1, 0, 4, 117}, {272, 70, 299, 115, 2, 51, 4, 117}, {390, 70, 415, 115, 3, 47, 4, 117}};
inline constexpr Grid panes_bd_24_02_d[] = {{15, 820, 128, 1007}, {174, 855, 240, 1006}, {264, 855, 338, 1006},
    {385, 820, 497, 1007}, {319, 450, 381, 645}, {391, 450, 454, 645}};
inline constexpr Grid panes_bd_24_04_d[] = {{18, 19, 87, 86, 6, 80.8f, 8, 130}, {18, 96, 87, 142, 6, 80.8f, 7, 130}};
inline constexpr Grid panes_bd_08_01_da[] = {{8, 30, 61, 97, 13, 72, 2, 128}};
inline constexpr Grid panes_bd_08_04_da[] = {{5, 25, 39, 118}, {45, 25, 77, 118}, {119, 25, 157, 118, 3, 42},
    {281, 25, 312, 118, 2, 41}};
inline constexpr Grid panes_bd_09_02_d[] = {{75, 11, 510, 70, 1, 0, 4, 128}};
inline constexpr Grid panes_bd_09_04_d[] = {{2, 22, 50, 60, 1, 0, 8, 64}, {56, 22, 104, 60, 1, 0, 8, 64},
    {111, 22, 159, 60, 1, 0, 8, 64}, {166, 22, 213, 60, 1, 0, 8, 64}, {220, 22, 243, 60, 1, 0, 8, 64}};
inline constexpr Grid panes_bd_09_06_d[] = {{287, 179, 310, 234}, {321, 179, 349, 234, 2, 37}, {47, 452, 90, 506},
    {149, 452, 193, 506}, {254, 452, 298, 506}, {360, 452, 406, 506}, {5, 298, 23, 349, 9, 23},
    {265, 298, 282, 349, 9, 23}};
inline constexpr Grid panes_bd_09_07_da[] = {{6, 197, 32, 253, 15, 34.1f}};
inline constexpr Grid panes_bd_10_01_da[] = {{5, 6, 44, 55, 19, 47, 4, 128}};
inline constexpr Grid panes_bd_10_02_da[] = {{17, 67, 108, 103, 4, 128, 4, 128}};
inline constexpr Grid panes_bd_10_03_da[] = {{23, 3, 139, 78, 2, 128, 3, 170}, {23, 101, 139, 149, 2, 128, 3, 170},
    {648, 3, 687, 39, 8, 47.4f, 4, 128}, {648, 45, 687, 125, 8, 47.4f, 4, 128}};
inline constexpr Grid panes_bd_11_01_da[] = {{2, 2, 24, 62, 10, 25.6f, 8, 64}};
inline constexpr Grid panes_bd_11_02_da[] = {{3, 13, 38, 58, 6, 42.7f, 4, 128}};
inline constexpr Grid panes_bd_skyscraper07_02_d[] = {{31, 164, 108, 248, 4, 124}};
inline constexpr Grid panes_bd_13_01_da[] = {{2, 2, 59, 82, 16, 64, 8, 128}, {2, 90, 59, 125, 16, 64, 8, 128}};
inline constexpr Grid panes_bd_13_02_da[] = {{59, 365, 114, 390, 2, 63}, {59, 398, 114, 470, 2, 63},
    {59, 478, 114, 493, 2, 63}, {317, 259, 371, 302}};
inline constexpr Grid panes_bd_14_01_d[] = {{0, 4, 1024, 65, 1, 0, 4, 128}};
inline constexpr Grid panes_bd_14_02_d[] = {{2, 29, 25, 103, 13, 39.4f}, {3, 524, 74, 615, 2, 256, 4, 104.5f},
    {86, 524, 201, 615, 2, 256, 4, 104.5f}, {214, 524, 248, 615, 2, 256, 4, 104.5f}, {3, 943, 74, 1023, 2, 256},
    {86, 943, 201, 1023, 2, 256}, {214, 943, 248, 1023, 2, 256}};
inline constexpr Grid panes_bd_14_03_d[] = {{15, 269, 113, 486, 2, 319}, {152, 328, 208, 484}, {231, 328, 293, 484},
    {146, 270, 298, 310}};
inline constexpr Grid panes_bd_25_01_d[] = {{3, 4, 29, 36, 28, 32, 13, 39.35f}, {931, 4, 957, 36, 3, 32, 13, 39.35f}};
inline constexpr Grid panes_bd_25_02_d[] = {{708, 4, 754, 56, 2, 71, 14, 73}};
inline constexpr Grid panes_bd_25_03_d[] = {{277, 111, 381, 175}, {396, 111, 482, 175}, {7, 222, 40, 274, 12, 42.5f},
    {7, 327, 40, 407, 12, 42.5f, 2, 95}};
inline constexpr Grid panes_bd_26_01_d[] = {{5, 12, 34, 61, 15, 34, 4, 64}};
inline constexpr Grid panes_bd_26_02_d[] = {{2, 3, 31, 38, 1, 0, 8, 64}, {37, 3, 73, 38, 11, 43.2f, 8, 64}};
inline constexpr Grid panes_bd_26_03_d[] = {{774, 32, 791, 61, 1, 0, 8, 64}, {798, 32, 821, 61, 8, 29, 8, 64}};
inline constexpr Grid panes_bd_26_04_d[] = {{3, 263, 49, 318, 20, 51.2f, 2, 64}, {51, 421, 100, 507, 17, 57.4f}};
inline constexpr Grid panes_bd_27_01_d[] = {{1, 2, 13, 29, 8, 16, 14, 32}, {1, 482, 13, 510, 8, 16}};
inline constexpr Grid panes_bd_27_02_d[] = {{2, 130, 49, 253, 8, 64}, {55, 130, 61, 253, 8, 64},
    {2, 386, 49, 509, 2, 64}, {322, 386, 369, 509, 3, 64}};
inline constexpr Grid panes_bd_27_04_d[] = {{3, 387, 48, 425, 8, 64}, {3, 432, 48, 508, 8, 64}};
inline constexpr Grid panes_bd_28_01_d[] = {{3, 3, 48, 27, 1, 0, 9, 28.2f}, {64, 3, 87, 21, 2, 28, 3, 21},
    {64, 86, 87, 105, 2, 28, 3, 21}, {64, 172, 87, 191, 2, 28, 3, 21}, {381, 25, 398, 59, 4, 48, 3, 65},
    {381, 222, 398, 253, 4, 48}, {841, 45, 873, 90}, {841, 119, 873, 158}};
inline constexpr Grid panes_bd_28_02_d[] = {{3, 52, 54, 124, 9, 57, 2, 128}};
inline constexpr Grid panes_c_01_facade_s[] = {{14, 265, 122, 455}, {145, 269, 297, 455, 5, 179}};
inline constexpr Grid panes_c_02_facade_02_s[] = {{2, 191, 485, 509, 2, 512}};
inline constexpr Grid panes_c_03_facade_s[] = {{30, 96, 116, 235, 7, 146}, {2, 346, 514, 680}};
inline constexpr Grid panes_c_03_storefront_s[] = {{305, 229, 382, 275}, {730, 566, 807, 612}, {851, 155, 928, 201}};
inline constexpr Grid panes_c_05_facade_s[] = {{5, 227, 318, 547}, {49, 778, 121, 810, 3, 86},
    {49, 825, 121, 984, 3, 86}};
inline constexpr Grid panes_c_05_storefront_s[] = {{8, 9, 164, 184, 6, 170.7f, 2, 193}, {8, 402, 122, 506, 2, 125},
    {8, 512, 122, 548, 2, 125}, {557, 397, 624, 489}, {777, 574, 846, 672, 2, 77}};
inline constexpr Grid panes_c_06_02_s[] = {{0, 0, 119, 24}, {137, 0, 375, 24}, {393, 0, 512, 24}, {0, 30, 119, 364},
    {137, 30, 375, 364}, {393, 30, 512, 364}, {0, 370, 119, 390}, {137, 370, 375, 390}, {393, 370, 512, 390}};
inline constexpr Grid panes_i_01_facade03_s[] = {{107, 85, 228, 173}, {235, 5, 268, 54, 1, 0, 3, 58},
    {506, 317, 558, 389}, {576, 351, 650, 396, 5, 91}};
inline constexpr Grid panes_i_03_facade_s[] = {{613, 345, 737, 488, 3, 137.5f}};
inline constexpr Grid panes_i_03_storefront_s[] = {{488, 12, 600, 138, 4, 136}};
inline constexpr Grid panes_r_01_facade_s[] = {{47, 125, 124, 256, 6, 94.5f}, {749, 125, 826, 256, 2, 95}};
inline constexpr Grid panes_r_01_storefront_s[] = {{652, 15, 1008, 125}, {904, 777, 1008, 998},
    {90, 392, 155, 523, 2, 80}, {761, 392, 826, 523, 2, 80}, {237, 944, 302, 982, 2, 80}};
inline constexpr Grid panes_r_02_facade_s[] = {{16, 21, 31, 35, 24, 20.25f, 11, 20}};
inline constexpr Grid panes_r_02_storefront_s[] = {{0, 265, 60, 636}, {69, 265, 188, 636, 3, 128}, {453, 265, 512, 636}};
inline constexpr Grid panes_r_03_d01_s[] = {{22, 639, 126, 775}, {149, 633, 281, 780, 6, 146.3f},
    {13, 876, 204, 940, 5, 205}, {178, 117, 261, 153}, {474, 69, 548, 142}, {32, 380, 113, 405, 3, 293},
    {32, 420, 70, 498, 2, 43}, {325, 420, 363, 498, 2, 43}, {618, 420, 656, 498, 2, 43}};
inline constexpr Grid panes_r_03_d02_s[] = {{362, 64, 393, 181}};
inline constexpr Grid panes_r_03_d03_s[] = {{0, 95, 512, 254}};
inline constexpr Grid panes_r_04_facade_s[] = {{17, 937, 125, 1006, 2, 146}, {393, 929, 503, 998}};
inline constexpr Grid panes_r_04_storefront_s[] = {{91, 144, 266, 190, 3, 333, 2, 147}, {93, 496, 196, 728, 2, 121},
    {554, 544, 610, 664, 2, 69}};
inline constexpr Grid panes_r_05_facade_s[] = {{818, 15, 1004, 191}, {818, 207, 1004, 254}, {291, 148, 504, 254},
    {211, 152, 268, 254}};
inline constexpr Grid panes_r_06_storefront_02_s[] = {{117, 423, 219, 550, 3, 340}, {392, 106, 458, 220, 3, 89},
    {392, 59, 458, 93, 3, 89}, {499, 774, 601, 819}, {616, 774, 670, 819, 2, 71}};

// Material, texture, width, height, UV set, gain percent, reads cube, layout.
inline constexpr WindowMap windowMaps[] = {
    {"b_bd_commercial.bd_commercial_06.m_bd_20_03", "b_bd_commercial.bd_commercial_06.t_bd_20_03_da",
        512, 1024, 0, 100, false, panes_bd_20_03_da},
    {"b_bd_residential.bd_residential_01.m_bdr01_01", "b_bd_residential.bd_residential_01.t_bd_01_01_da",
        512, 1024, 1, 100, false, panes_bd_01_01_da},
    {"b_bd_skyscrapers.bd_skyscraper_03.m_bds03_03", "b_bd_skyscrapers.bd_skyscraper_03.t_bd_08_03_da",
        1024, 256, 0, 92, false, panes_bd_08_03_da},
    {"b_bd_skyscrapers.bd_skyscraper_05.m_bds05_04", "b_bd_skyscrapers.bd_skyscraper_05.t_bd_10_04_da",
        1024, 1024, 0, 100, false, panes_bd_10_04_da},
    {"b_vista.sp01.m_vista_buildings_cubemap", "b_vista.t_vista_2_s",
        2048, 2048, 0, 100, false, panes_vista_2_s},
    {"b_vista.sp01.mi_vista_buildings_cubemap_escape", "b_vista.t_vista_2_s",
        2048, 2048, 0, 100, false, panes_vista_2_s},
    {"b_bd_commercial.bd_commercial_01.m_bd_15_01", "b_bd_commercial.bd_commercial_01.t_bd_15_01_da",
        1024, 256, 0, 93, true, panes_bd_15_01_da},
    {"b_bd_commercial.bd_commercial_01.m_bd_15_03", "b_bd_commercial.bd_commercial_01.t_bd_15_03_da",
        1024, 256, 0, 98, true, panes_bd_15_03_da},
    {"b_bd_commercial.bd_commercial_02.m_bd_16_01", "b_bd_commercial.bd_commercial_02.t_bd_16_01_d",
        1024, 512, 1, 97, true, panes_bd_16_01_d},
    {"b_bd_commercial.bd_commercial_02.m_bd_16_04", "b_bd_commercial.bd_commercial_02.t_bd_16_04_d",
        512, 512, 1, 92, true, panes_bd_16_04_d},
    {"b_bd_commercial.bd_commercial_02.m_bd_16_05", "b_bd_commercial.bd_commercial_02.t_bd_16_05_d",
        1024, 256, 1, 99, true, panes_bd_16_05_d},
    {"b_bd_commercial.bd_commercial_03.m_bd_17_01", "b_bd_commercial.bd_commercial_03.t_bd_17_01_d",
        1024, 512, 1, 100, true, panes_bd_17_01_d},
    {"b_bd_commercial.bd_commercial_04.m_bd_18_01", "b_bd_commercial.bd_commercial_04.t_bd_18_01_da",
        1024, 512, 0, 99, true, panes_bd_18_01_da},
    {"b_bd_commercial.bd_commercial_04.m_bd_18_04", "b_bd_commercial.bd_commercial_04.t_bd_18_04_da",
        512, 512, 0, 100, true, panes_bd_18_04_da},
    {"b_bd_commercial.bd_commercial_04.m_bd_18_05", "b_bd_commercial.bd_commercial_04.t_bd_18_05_d",
        1024, 256, 0, 100, true, panes_bd_18_05_d},
    {"b_bd_commercial.bd_commercial_05.m_bd_17_01", "b_bd_commercial.bd_commercial_05.t_bd_19_01_d",
        128, 128, 1, 98, true, panes_bd_19_01_d},
    {"b_bd_commercial.bd_commercial_05.m_bd_17_02", "b_bd_commercial.bd_commercial_05.t_bd_19_01_d",
        128, 128, 1, 98, true, panes_bd_19_01_d},
    {"b_bd_commercial.bd_commercial_05.m_bd_17_03", "b_bd_commercial.bd_commercial_05.t_bd_19_03_d",
        512, 1024, 1, 96, true, panes_bd_19_03_d},
    {"b_bd_commercial.bd_commercial_06.m_bd_20_01", "b_bd_commercial.bd_commercial_06.t_bd_20_01_s",
        512, 512, 0, 100, true, panes_bd_20_01_s},
    {"b_bd_commercial.bd_commercial_06.m_bd_20_02", "b_bd_commercial.bd_commercial_06.t_bd_20_02_da",
        512, 1024, 0, 90, true, panes_bd_20_02_da},
    {"b_bd_industrial.bd_industrial_01.m_bd_21_01", "b_bd_industrial.bd_industrial_01.t_bd_21_01_d",
        1024, 512, 1, 94, true, panes_bd_21_01_d},
    {"b_bd_industrial.bd_industrial_01.m_bd_21_02", "b_bd_industrial.bd_industrial_01.t_bd_21_02_d",
        1024, 512, 1, 92, true, panes_bd_21_02_d},
    {"b_bd_industrial.bd_industrial_01.mi_bd_21_02_colora", "b_bd_industrial.bd_industrial_01.t_bd_21_02_d",
        1024, 512, 1, 92, true, panes_bd_21_02_d},
    {"b_bd_industrial.bd_industrial_03.m_bd_23_03", "b_bd_industrial.bd_industrial_03.t_bd_23_03_d",
        1024, 1024, 0, 90, true, panes_bd_23_03_d},
    {"b_bd_residential.bd_residential_01.m_bdr01_02", "b_bd_residential.bd_residential_01.t_bd_01_02_da",
        512, 1024, 1, 100, true, panes_bd_01_02_da},
    {"b_bd_residential.bd_residential_01.m_bdr01_03", "b_bd_residential.bd_residential_01.t_bd_01_03_da",
        1024, 1024, 1, 90, true, panes_bd_01_03_da},
    {"b_bd_residential.bd_residential_02.m_bdr02_03", "b_bd_residential.bd_residential_02.t_bd_02_03_da",
        1024, 512, 0, 90, true, panes_bd_02_03_da},
    {"b_bd_residential.bd_residential_02.m_bdrd_02_01", "b_bd_residential.bd_residential_02.t_bd_02_01_da",
        1024, 512, 0, 98, true, panes_bd_02_01_da},
    {"b_bd_residential.bd_residential_03.m_bdr03_02", "b_bd_residential.bd_residential_03.t_bd_03_02_d",
        1024, 512, 0, 94, true, panes_bd_03_02_d},
    {"b_bd_residential.bd_residential_03.m_bdrd_03_main", "b_bd_residential.bd_residential_03.t_bd_03_02_d",
        1024, 512, 0, 94, true, panes_bd_03_02_d},
    {"b_bd_residential.bd_residential_04.m_bdr04_01", "b_bd_residential.bd_residential_04.t_bd_04_01_da",
        1024, 512, 0, 100, true, panes_bd_04_01_da},
    {"b_bd_residential.bd_residential_04.m_bdr04_02", "b_bd_residential.bd_residential_04.t_bd_04_02_da",
        1024, 512, 0, 92, true, panes_bd_04_02_da},
    {"b_bd_residential.bd_residential_06.m_bdr06_02", "b_bd_residential.bd_residential_06.t_bd_06_02_d",
        1024, 1024, 1, 91, true, panes_bd_06_02_d},
    {"b_bd_skyscrapers.bd_skyscraper_01.m_bd_s_01_01", "b_bd_skyscrapers.bd_skyscraper_01.t_bd_07_01_d",
        512, 256, 0, 99, true, panes_bd_07_01_d},
    {"b_bd_skyscrapers.bd_skyscraper_01.m_bds01_02", "b_bd_skyscrapers.bd_skyscraper_01.t_bd_07_02_da",
        1024, 512, 0, 97, true, panes_bd_07_02_da},
    {"b_bd_skyscrapers.bd_skyscraper_01.m_bds01_03", "b_bd_skyscrapers.bd_skyscraper_01.t_bd_07_03_da",
        1024, 512, 0, 100, true, panes_bd_07_03_da},
    {"b_bd_skyscrapers.bd_skyscraper_01.m_bds01_04", "b_bd_skyscrapers.bd_skyscraper_01.t_bd_07_04_da",
        512, 1024, 0, 97, true, panes_bd_07_04_da},
    {"b_bd_skyscrapers.bd_skyscraper_01.mi_bds01_04_color", "b_bd_skyscrapers.bd_skyscraper_01.t_bd_07_04_da",
        512, 1024, 0, 97, true, panes_bd_07_04_da},
    {"b_bd_skyscrapers.bd_skyscraper_02.m_bd_24_02", "b_bd_skyscrapers.bd_skyscraper_02.t_bd_24_02_d",
        512, 1024, 0, 97, true, panes_bd_24_02_d},
    {"b_bd_skyscrapers.bd_skyscraper_02.m_bd_24_04", "b_bd_skyscrapers.bd_skyscraper_02.t_bd_24_04_d",
        512, 1024, 0, 97, true, panes_bd_24_04_d},
    {"b_bd_skyscrapers.bd_skyscraper_03.m_bd_08_01", "b_bd_skyscrapers.bd_skyscraper_03.t_bd_08_01_da",
        1024, 256, 0, 100, true, panes_bd_08_01_da},
    {"b_bd_skyscrapers.bd_skyscraper_03.m_bds03_04", "b_bd_skyscrapers.bd_skyscraper_03.t_bd_08_04_da",
        512, 512, 0, 97, true, panes_bd_08_04_da},
    {"b_bd_skyscrapers.bd_skyscraper_04.m_bds04_02", "b_bd_skyscrapers.bd_skyscraper_04.t_bd_09_02_d",
        512, 512, 0, 100, true, panes_bd_09_02_d},
    {"b_bd_skyscrapers.bd_skyscraper_04.m_bds04_04", "b_bd_skyscrapers.bd_skyscraper_04.t_bd_09_04_d",
        512, 512, 0, 94, true, panes_bd_09_04_d},
    {"b_bd_skyscrapers.bd_skyscraper_04.m_bds04_06", "b_bd_skyscrapers.bd_skyscraper_04.t_bd_09_06_d",
        512, 1024, 0, 96, true, panes_bd_09_06_d},
    {"b_bd_skyscrapers.bd_skyscraper_04.m_bds04_07", "b_bd_skyscrapers.bd_skyscraper_04.t_bd_09_07_da",
        512, 512, 0, 98, true, panes_bd_09_07_da},
    {"b_bd_skyscrapers.bd_skyscraper_05.m_bds05_01", "b_bd_skyscrapers.bd_skyscraper_05.t_bd_10_01_da",
        1024, 512, 0, 100, true, panes_bd_10_01_da},
    {"b_bd_skyscrapers.bd_skyscraper_05.m_bds05_02", "b_bd_skyscrapers.bd_skyscraper_05.t_bd_10_02_da",
        512, 512, 0, 100, true, panes_bd_10_02_da},
    {"b_bd_skyscrapers.bd_skyscraper_05.m_bds05_03", "b_bd_skyscrapers.bd_skyscraper_05.t_bd_10_03_da",
        1024, 512, 0, 100, true, panes_bd_10_03_da},
    {"b_bd_skyscrapers.bd_skyscraper_06.m_bds06_01", "b_bd_skyscrapers.bd_skyscraper_06.t_bd_11_01_da",
        256, 512, 0, 100, true, panes_bd_11_01_da},
    {"b_bd_skyscrapers.bd_skyscraper_06.m_bds06_02", "b_bd_skyscrapers.bd_skyscraper_06.t_bd_11_02_da",
        256, 512, 0, 100, true, panes_bd_11_02_da},
    {"b_bd_skyscrapers.bd_skyscraper_07.m_bd_skyscraper_07_03", "b_bd_skyscrapers.bd_skyscraper_07.t_bd_skyscraper07_02_d",
        512, 512, 1, 98, true, panes_bd_skyscraper07_02_d},
    {"b_bd_skyscrapers.bd_skyscraper_08.m_bd_skyscraper_08_01", "b_bd_skyscrapers.bd_skyscraper_08.t_bd_13_01_da",
        1024, 1024, 0, 100, true, panes_bd_13_01_da},
    {"b_bd_skyscrapers.bd_skyscraper_08.m_bds08_02", "b_bd_skyscrapers.bd_skyscraper_08.t_bd_13_02_da",
        512, 1024, 0, 91, true, panes_bd_13_02_da},
    {"b_bd_skyscrapers.bd_skyscraper_09.m_bds09_01", "b_bd_skyscrapers.bd_skyscraper_09.t_bd_14_01_d",
        1024, 512, 0, 100, true, panes_bd_14_01_d},
    {"b_bd_skyscrapers.bd_skyscraper_09.m_bds09_02", "b_bd_skyscrapers.bd_skyscraper_09.t_bd_14_02_d",
        512, 1024, 0, 100, true, panes_bd_14_02_d},
    {"b_bd_skyscrapers.bd_skyscraper_09.m_bds09_03", "b_bd_skyscrapers.bd_skyscraper_09.t_bd_14_03_d",
        512, 512, 0, 97, true, panes_bd_14_03_d},
    {"b_bd_skyscrapers.bd_skyscraper_09.mi_bds09_03_blue", "b_bd_skyscrapers.bd_skyscraper_09.t_bd_14_03_d",
        512, 512, 0, 97, true, panes_bd_14_03_d},
    {"b_bd_skyscrapers.bd_skyscraper_09.mi_bds09_03_color", "b_bd_skyscrapers.bd_skyscraper_09.t_bd_14_03_d",
        512, 512, 0, 97, true, panes_bd_14_03_d},
    {"b_bd_skyscrapers.bd_skyscraper_10.m_bd_25_01", "b_bd_skyscrapers.bd_skyscraper_10.t_bd_25_01_d",
        1024, 512, 0, 100, true, panes_bd_25_01_d},
    {"b_bd_skyscrapers.bd_skyscraper_10.m_bd_25_02", "b_bd_skyscrapers.bd_skyscraper_10.t_bd_25_02_d",
        1024, 1024, 0, 100, true, panes_bd_25_02_d},
    {"b_bd_skyscrapers.bd_skyscraper_10.m_bd_25_03", "b_bd_skyscrapers.bd_skyscraper_10.t_bd_25_03_d",
        512, 512, 0, 98, true, panes_bd_25_03_d},
    {"b_bd_skyscrapers.bd_skyscraper_11.m_bd_26_01", "b_bd_skyscrapers.bd_skyscraper_11.t_bd_26_01_d",
        512, 256, 0, 98, true, panes_bd_26_01_d},
    {"b_bd_skyscrapers.bd_skyscraper_11.m_bd_26_02", "b_bd_skyscrapers.bd_skyscraper_11.t_bd_26_02_d",
        512, 512, 0, 98, true, panes_bd_26_02_d},
    {"b_bd_skyscrapers.bd_skyscraper_11.m_bd_26_03", "b_bd_skyscrapers.bd_skyscraper_11.t_bd_26_03_d",
        1024, 512, 0, 97, true, panes_bd_26_03_d},
    {"b_bd_skyscrapers.bd_skyscraper_11.m_bd_26_04", "b_bd_skyscrapers.bd_skyscraper_11.t_bd_26_04_d",
        1024, 512, 0, 97, true, panes_bd_26_04_d},
    {"b_bd_skyscrapers.bd_skyscraper_12.m_bd_27_01", "b_bd_skyscrapers.bd_skyscraper_12.t_bd_27_01_d",
        128, 512, 0, 96, true, panes_bd_27_01_d},
    {"b_bd_skyscrapers.bd_skyscraper_12.m_bd_27_02", "b_bd_skyscrapers.bd_skyscraper_12.t_bd_27_02_d",
        512, 512, 0, 98, true, panes_bd_27_02_d},
    {"b_bd_skyscrapers.bd_skyscraper_12.m_bd_27_04", "b_bd_skyscrapers.bd_skyscraper_12.t_bd_27_04_d",
        512, 512, 0, 98, true, panes_bd_27_04_d},
    {"b_bd_skyscrapers.bd_skyscraper_13.m_bd_28_01", "b_bd_skyscrapers.bd_skyscraper_13.t_bd_28_01_d",
        1024, 256, 0, 96, true, panes_bd_28_01_d},
    {"b_bd_skyscrapers.bd_skyscraper_13.m_bd_28_02", "b_bd_skyscrapers.bd_skyscraper_13.t_bd_28_02_d",
        512, 256, 0, 96, true, panes_bd_28_02_d},
    {"b_c_01.m_c_01_facade", "b_c_01.t_c_01_facade_s",
        1024, 1024, 1, 100, true, panes_c_01_facade_s},
    {"b_c_01.m_c_01_facade_coloura", "b_c_01.t_c_01_facade_s",
        1024, 1024, 1, 100, true, panes_c_01_facade_s},
    {"b_c_01.mi_c_01_facade_blue", "b_c_01.t_c_01_facade_s",
        1024, 1024, 1, 100, true, panes_c_01_facade_s},
    {"b_c_02.m_c_02_facade_02", "b_c_02.t_c_02_facade_02_s",
        1024, 1024, 1, 93, true, panes_c_02_facade_02_s},
    {"b_c_02.m_c_02_facade_02b", "b_c_02.t_c_02_facade_02_s",
        1024, 1024, 1, 93, true, panes_c_02_facade_02_s},
    {"b_c_03.m_c_03_facade", "b_c_03.t_c_03_facade_s",
        1024, 1024, 1, 100, true, panes_c_03_facade_s},
    {"b_c_03.m_c_03_facade_noshadow", "b_c_03.t_c_03_facade_s",
        1024, 1024, 1, 100, true, panes_c_03_facade_s},
    {"b_c_03.m_c_03_storefront", "b_c_03.t_c_03_storefront_s",
        1024, 1024, 1, 91, true, panes_c_03_storefront_s},
    {"b_c_05.m_c_05_facade", "b_c_05.t_c_05_facade_s",
        512, 1024, 1, 92, true, panes_c_05_facade_s},
    {"b_c_05.m_c_05_storefront", "b_c_05.t_c_05_storefront_s",
        1024, 1024, 1, 96, true, panes_c_05_storefront_s},
    {"b_c_05.m_c_05_storefront_sp01golden", "b_c_05.t_c_05_storefront_s",
        1024, 1024, 1, 96, true, panes_c_05_storefront_s},
    {"b_c_06.m_c_06_02", "b_c_06.t_c_06_02_s",
        512, 1024, 1, 98, true, panes_c_06_02_s},
    {"b_i_01.m_i_01_facade_03", "b_i_01.t_i_01_facade03_s",
        1024, 512, 1, 92, true, panes_i_01_facade03_s},
    {"b_i_03.m_i_03_facade_01", "b_i_03.t_i_03_facade_s",
        1024, 1024, 1, 93, true, panes_i_03_facade_s},
    {"b_i_03.m_i_03_facade_02", "b_i_03.t_i_03_storefront_s",
        1024, 1024, 1, 91, true, panes_i_03_storefront_s},
    {"b_i_03.mi_03_facade_01_loi", "b_i_03.t_i_03_facade_s",
        1024, 1024, 1, 93, true, panes_i_03_facade_s},
    {"b_i_03.mi_i_03_facade_01_blue", "b_i_03.t_i_03_facade_s",
        1024, 1024, 1, 93, true, panes_i_03_facade_s},
    {"b_i_03.mi_i_03_facade_01_color", "b_i_03.t_i_03_facade_s",
        1024, 1024, 1, 93, true, panes_i_03_facade_s},
    {"b_r_01.m_r_01_facade_01", "b_r_01.t_r_01_facade_s",
        1024, 1024, 1, 97, true, panes_r_01_facade_s},
    {"b_r_01.m_r_01_storefront_01", "b_r_01.t_r_01_storefront_s",
        1024, 1024, 1, 94, true, panes_r_01_storefront_s},
    {"b_r_01.m_r_01_storefront_01_sp06", "b_r_01.t_r_01_storefront_s",
        1024, 1024, 1, 94, true, panes_r_01_storefront_s},
    {"b_r_02.m_r_02_facade_01", "b_r_02.t_r_02_facade_s",
        512, 1024, 1, 92, true, panes_r_02_facade_s},
    {"b_r_02.m_r_02_storefront_01", "b_r_02.t_r_02_storefront_s",
        512, 1024, 1, 93, true, panes_r_02_storefront_s},
    {"b_r_02.mi_r_02_storefront_01_color", "b_r_02.t_r_02_storefront_s",
        512, 1024, 1, 93, true, panes_r_02_storefront_s},
    {"b_r_03.m_r_03_03_facade_01", "b_r_03.t_r_03_d01_s",
        1024, 1024, 1, 98, true, panes_r_03_d01_s},
    {"b_r_03.m_r_03_03_facade_01_inst", "b_r_03.t_r_03_d01_s",
        1024, 1024, 1, 98, true, panes_r_03_d01_s},
    {"b_r_03.m_r_03_03_facade_02", "b_r_03.t_r_03_d02_s",
        512, 1024, 1, 95, true, panes_r_03_d02_s},
    {"b_r_03.m_r_03_03_storefront01", "b_r_03.t_r_03_d03_s",
        512, 1024, 1, 97, true, panes_r_03_d03_s},
    {"b_r_04.m_r_04_facade_01", "b_r_04.t_r_04_facade_s",
        512, 1024, 1, 95, true, panes_r_04_facade_s},
    {"b_r_04.m_r_04_facade_01_alpha", "b_r_04.t_r_04_facade_s",
        512, 1024, 1, 95, true, panes_r_04_facade_s},
    {"b_r_04.m_r_04_storefront_01", "b_r_04.t_r_04_storefront_s",
        1024, 1024, 1, 92, true, panes_r_04_storefront_s},
    {"b_r_04.mi_r_04_storefront_01_blue", "b_r_04.t_r_04_storefront_s",
        1024, 1024, 1, 92, true, panes_r_04_storefront_s},
    {"b_r_04.mi_r_04_storefront_01_orange", "b_r_04.t_r_04_storefront_s",
        1024, 1024, 1, 92, true, panes_r_04_storefront_s},
    {"b_r_05.m_r_05_facade_01", "b_r_05.t_r_05_facade_s",
        1024, 1024, 1, 91, true, panes_r_05_facade_s},
    {"b_r_06.m_r_06_storefront_02", "b_r_06.t_r_06_storefront_02_s",
        1024, 1024, 1, 96, true, panes_r_06_storefront_02_s},
    {"b_r_06.mi_r_06_storefront_02_blue", "b_r_06.t_r_06_storefront_02_s",
        1024, 1024, 1, 96, true, panes_r_06_storefront_02_s},
    {"b_vista.sp00.m_vista_buildings_cubemap", "b_vista.t_vista_2_s",
        2048, 2048, 0, 100, true, panes_vista_2_s},
    {"b_vista.sp02.m_vista_buildings_cubemap", "b_vista.t_vista_2_s",
        2048, 2048, 0, 100, true, panes_vista_2_s},
    {"b_vista.sp03.m_vista_buildings_cubemap", "b_vista.t_vista_2_s",
        2048, 2048, 0, 100, true, panes_vista_2_s},
    {"b_vista.sp04.m_vista_buildings_cubemap", "b_vista.t_vista_2_s",
        2048, 2048, 0, 100, true, panes_vista_2_s},
    {"b_vista.sp05.m_vista_buildings_cubemap", "b_vista.t_vista_2_s",
        2048, 2048, 0, 100, true, panes_vista_2_s},
    {"b_vista.sp06.m_vista_buildings_cubemap", "b_vista.t_vista_2_s",
        2048, 2048, 0, 100, true, panes_vista_2_s},
    {"b_vista.sp08.m_vista_buildings_cubemap", "b_vista.t_vista_2_s",
        2048, 2048, 0, 100, true, panes_vista_2_s},
    {"p_sp01.mi_c_01_facade_colourb", "b_c_01.t_c_01_facade_s",
        1024, 1024, 1, 100, true, panes_c_01_facade_s},
    {"p_sp01.sp01_stbuildings_01.m_c_05_facade", "b_c_05.t_c_05_facade_s",
        512, 1024, 0, 92, true, panes_c_05_facade_s},
    {"p_sp02.instancemats.mi_r_04_storefront_01_color_blue", "b_r_04.t_r_04_storefront_s",
        1024, 1024, 1, 92, true, panes_r_04_storefront_s},
    {"p_sp02.mi_i_03_facade_01_color", "b_i_03.t_i_03_facade_s",
        1024, 1024, 1, 93, true, panes_i_03_facade_s},
    {"p_sp02.mi_r_02_storefront_01_color", "b_r_02.t_r_02_storefront_s",
        512, 1024, 1, 93, true, panes_r_02_storefront_s},
    {"p_sp02.mi_r_04_storefront_01_orange", "b_r_04.t_r_04_storefront_s",
        1024, 1024, 1, 92, true, panes_r_04_storefront_s},
    {"p_sp04.sp04_nxplat.m_c_05_facade_sp04", "b_c_05.t_c_05_facade_s",
        512, 1024, 1, 92, true, panes_c_05_facade_s},
};
