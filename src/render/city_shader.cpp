// The way of the city picture into the game's glass (GlassReflections=3).
//
// Cube materials read their cube with the same plain instruction. After each of these reads comes
//     cube.rgb = mix(cube.rgb, picture.rgb, picture.a)
// and mask, tint, fresnel, light and fog of the material go on as before. The program of the game stays what it is and stays the one the game holds;
// ours is a second one, made when the game first binds it for the main view and swapped in at that call. The game makes its own programs just as late
// (bInitializeShadersOnDemand). With the settings 0, 1 and 2 nobody calls Begin: no second programs, not even the patch.
//
// Negative alpha adds glass to painted panes. The part above one strengthens weak cubes.
// The hash of the whole base pass and the city's coverage must both agree. See PaintedProgram.
//
// Which draws may do this? The picture already knows its glass: alpha is 0 wherever the city's own triangles show no reflecting material. What it does
// not know are things that stand in front of that glass and are not part of the city: people, doors, trains, helicopters. They read a cube too. But only
// what never moves has baked light, and the light is compiled into the program. So the program says it, and no draw costs anything more.
#include "city_shader.h"
#include "effects.h"
#include "../core/core.h"
#include <cstring>
#include <vector>

namespace ub::city {
namespace {
// Free in every program of the game: the highest constant is 58, and 4 of 20,703 programs with a cube use sampler 15. They keep their cube.
constexpr unsigned kSampler = 15, kPlace = 60;

constexpr DWORD Reg(unsigned type) {
    return 0x80000000u | (type << D3DSP_REGTYPE_SHIFT & D3DSP_REGTYPE_MASK) | (type << D3DSP_REGTYPE_SHIFT2 & D3DSP_REGTYPE_MASK2);
}
constexpr DWORD kType = 0x80000000u | D3DSP_REGTYPE_MASK | D3DSP_REGTYPE_MASK2;
constexpr DWORD kTemp = Reg(D3DSPR_TEMP), kInput = Reg(D3DSPR_INPUT), kConst = Reg(D3DSPR_CONST), kSamp = Reg(D3DSPR_SAMPLER), kMisc = Reg(D3DSPR_MISCTYPE);
constexpr DWORD Op(unsigned op, unsigned words) { return op | words << D3DSI_INSTLENGTH_SHIFT; }
UINT Length(DWORD token) {
    if ((token & D3DSI_OPCODE_MASK) == D3DSIO_COMMENT) return 1 + ((token & D3DSI_COMMENTSIZE_MASK) >> D3DSI_COMMENTSIZE_SHIFT);
    return 1 + ((token & D3DSI_INSTLENGTH_MASK) >> D3DSI_INSTLENGTH_SHIFT);
}
bool IsRead(DWORD op) { return op == D3DSIO_TEX || op == D3DSIO_TEXLDL || op == D3DSIO_TEXLDD; }

struct Facts {
    unsigned samplers = 0;          // a bit for each in use
    unsigned cubes = 0;             // those that hold a cube of the material, not the two cubes of the characters' light
    unsigned temps = 0;             // registers in use
    UINT body = 0;                  // first instruction after the declarations
    bool baked = false;             // belongs to a surface with baked light
    bool plain = true;              // all as expected, the rule fits
};

// The compiler's table of names in front of the program: f(name, first sampler, samplers).
template<class F> bool Samplers(const DWORD* code, UINT words, F&& f) {
    if (words < 12 || (code[1] & D3DSI_OPCODE_MASK) != D3DSIO_COMMENT || code[2] != MAKEFOURCC('C', 'T', 'A', 'B')) return false;
    const UINT size = Length(code[1]) - 2;
    if (size < 7 || size > words - 3) return false;
    const char* t = (const char*)(code + 3);
    const UINT bytes = size * 4, n = At<UINT>(t, 12), list = At<UINT>(t, 16);
    if (list > bytes || n > (bytes - list) / 20) return false;
    for (UINT i = 0; i < n; ++i) {
        const char* p = t + list + i * 20;
        const UINT name = At<UINT>(p, 0), slot = At<WORD>(p, 6), count = At<WORD>(p, 8);
        if (name >= bytes || !memchr(t + name, 0, bytes - name)) return false;
        if (At<WORD>(p, 4) == 3 && slot < 16 && count <= 16 - slot) f(t + name, slot, count);
    }
    return true;
}

// False: not a program this file understands.
bool Look(const DWORD* code, UINT words, Facts& f) {
    if (words < 4 || code[0] != D3DPS_VERSION(3, 0) || code[words - 1] != D3DSIO_END) return false;
    unsigned material = 0, texcoord[16]{};
    bool lightMap = false, shadow = false, light = false, moving = false;
    if (!Samplers(code, words, [&](const char* name, UINT slot, UINT count) {
        if (!strncmp(name, "TextureCube_", 12)) material |= ((1u << count) - 1) << slot;
        else if (!strcmp(name, "LightMapTextures")) lightMap = true;
        else if (!strcmp(name, "ShadowTexture")) shadow = true;
        else if (!strcmp(name, "LightAttenuationTexture")) light = true;
        else if (!strcmp(name, "SHBasisCubeTextures")) moving = true;
    })) return false;
    for (UINT i = 1; i < words - 1;) {
        const DWORD op = code[i] & D3DSI_OPCODE_MASK, *a = code + i + 1;
        const UINT n = Length(code[i]);
        if (n > words - 1 - i) return false;
        if (op == D3DSIO_DCL) {
            if (n != 3 || f.body) return false;
            const unsigned number = a[1] & D3DSP_REGNUM_MASK;
            if ((a[1] & kType) == kSamp && number < 16) {
                f.samplers |= 1u << number;
                if ((a[0] & D3DSP_TEXTURETYPE_MASK) == D3DSTT_CUBE) f.cubes |= material & 1u << number;
            } else if ((a[1] & kType) == kInput && (a[0] & D3DSP_DCL_USAGE_MASK) == D3DDECLUSAGE_TEXCOORD) {
                texcoord[(a[0] & D3DSP_DCL_USAGEINDEX_MASK) >> D3DSP_DCL_USAGEINDEX_SHIFT] = a[1] >> 16 & 15;
            } else if ((a[1] & kType) == kMisc && number == D3DSMO_POSITION) f.plain = false;     // the game never asks for the place on the screen
        } else if (op == D3DSIO_DEF || op == D3DSIO_DEFI || op == D3DSIO_DEFB) {
            if (f.body) return false;
            if (op == D3DSIO_DEF && (a[0] & D3DSP_REGNUM_MASK) >= kPlace) f.plain = false;
        } else if (op != D3DSIO_COMMENT) {
            if (!f.body) f.body = i;
            for (UINT k = 0; k < n - 1; ++k) {
                const unsigned number = a[k] & D3DSP_REGNUM_MASK;
                if ((a[k] & kType) == kTemp && number >= f.temps) f.temps = number + 1;
                if ((a[k] & kType) == kConst && number >= kPlace) f.plain = false;
            }
            if (IsRead(op) && n < 4) return false;
            if (IsRead(op) && f.cubes >> (a[2] & 15) & 1) {
                constexpr DWORD all = D3DSP_WRITEMASK_ALL, same = D3DSP_NOSWIZZLE;
                if ((code[i] & D3DSHADER_INSTRUCTION_PREDICATED) || (a[0] & kType) != kTemp || (a[0] & all) != all || (a[2] & D3DSP_SWIZZLE_MASK) != same)
                    f.plain = false;
            }
        }
        i += n;
    }
    // Baked light: in textures, or per vertex in the texture coordinates 2 (and 3, 4); in a pass for one light, its baked shadow in a texture or per
    // vertex in 5.w. Checked against the type names in the game's shader cache, see tests/city_shader_test.cpp.
    f.baked = !moving && (lightMap || shadow || (light ? (texcoord[5] & 8) != 0 : (texcoord[2] & 7) == 7 && (texcoord[6] & 7) == 7));
    f.plain = f.plain && f.body && f.temps <= 30;
    return true;
}

// Exact baked base passes of the reviewed layouts in window_maps.inc.
// The same program may also shade walls. Coverage still has to agree.
bool PaintedProgram(const DWORD* code, UINT words, bool cube = false) {
    // One MAD to oC0.rgb and one MOV to oC0.a. Never intercept a light pass.
    if (words < 10 || code[words-9] != Op(D3DSIO_MAD, 4) || code[words-8] != 0x80270800 ||
        code[words-4] != Op(D3DSIO_MOV, 2) || code[words-3] != 0x80080800) return false;
    unsigned hash = 2166136261u;
    for (size_t i = 0; i < words * sizeof(DWORD); ++i) hash = (hash ^ ((const BYTE*)code)[i]) * 16777619u;
    static constexpr unsigned painted[] = {
        // b_bd_commercial.bd_commercial_06.m_bd_20_03
        0x00878D1A,0x05C57666,0x11C2FA68,0x2278032E,0x3D756136,0x52CD9268,0x88F5F1E8,0x952B4BEF,0xA7354CE9,0xCD69FAA8,0xDF091FBB,0xF4F8E5E3,
        // b_bd_residential.bd_residential_01.m_bdr01_01
        0x38ED3043,0x3CF6B86C,0x44937F78,0x64A9F670,0x676B8C48,0x76C39B14,0x84CCBB42,0x854B1D5A,0xB4FF4FD2,0xC1C9BB0D,0xEFB5A20A,0xF9A1E35A,
        // b_bd_skyscrapers.bd_skyscraper_03.m_bds03_03
        0x1481C41F,0x25100BAD,0x3378C519,0x3496E435,0x44BC0E28,0x5BCAEDAE,0x65D224CE,0x75C4710A,0xA579F7B4,0xB9199C88,0xD63BDBEB,0xF41D4BD1,
        // b_bd_skyscrapers.bd_skyscraper_05.m_bds05_04
        0x3D0F0AC2,0x542434ED,0x548A902F,0x62851CC7,0x7C3B1360,0x8AF121FA,0x90A36606,0xAAA7751F,0xCC724FEE,0xCF2FE32F,0xDC219FFD,0xFC9A7AFB,
        // b_vista.sp01.m_vista_buildings_cubemap
        0x3ED36966,0x4AD099F0,0x507A7CDB,0x696BDC98,0x85DF8CCB,0x93D304ED,0x97C8DD99,0x9C70A897,0xA012DADA,0xC6D5501D,0xCFC7D694,0xD511B4D3,
    };
    static constexpr unsigned windows[] = {
        // b_bd_commercial.bd_commercial_01.m_bd_15_01
        0x128FBD0F,0x1584ED10,0x15DBA1D3,0x17B2D3CB,0x3B6B36E1,0x62A46CC0,0x688FE66F,0x6F8F7FFF,0x7E6AEEBD,0x90595FE6,0x9EE6C1DA,0xE7EBB153,
        // b_bd_commercial.bd_commercial_01.m_bd_15_03
        0x08E82296,0x13B1017E,0x30BB98AD,0x696C88C6,0x7F446BA9,0xC24F07F7,
        // b_bd_commercial.bd_commercial_02.m_bd_16_01
        0x09F45D3E,0x13DFCC78,0x5CBB60DA,0x7C58F18F,0xAD3CB8D1,0xCF349F96,
        // b_bd_commercial.bd_commercial_02.m_bd_16_04
        0x0E795440,0x1E57C4D8,0x4E7B36ED,0xA1F48825,0xE9342387,0xFB0DC6DC,
        // b_bd_commercial.bd_commercial_02.m_bd_16_05
        0x170B7104,0x1D222467,0x67BA2F6F,0x8DCCF65B,0xA784700B,0xCB993CE9,0xCDF883AB,0xD5F8265E,0xD8DD10C7,0xF1643FB9,0xF334DE10,0xFD8D6B26,
        // b_bd_commercial.bd_commercial_04.m_bd_18_04
        0x38DE9A00,0x6FF6EB8B,0x98FCC820,0x9CE2D69D,0xAE9E6B31,0xB9213040,
        // b_bd_commercial.bd_commercial_04.m_bd_18_05
        0x067A80FD,0x2F4E1A11,0x5658C790,0x659429E8,0x797ACFDB,0x7D0BDE17,0xA1DB6C40,0xADA8F291,0xD738A69D,0xD8B5D40D,0xF42E7DF4,0xF81D11A6,
        // b_bd_commercial.bd_commercial_05.m_bd_17_02
        0x0023DF7D,0x25CD1415,0x2C584EEB,0x610C0C0F,0x72175C40,0x774E520C,0xB02F76FF,0xBD569EAB,0xDAEA12B8,0xEAF84394,0xF2200FBC,0xF9B33259,
        // b_bd_commercial.bd_commercial_05.m_bd_17_03
        0x05A2EA33,0x26CF3F6D,0x3DEE25A6,0x5609ED09,0x58724CCE,0x711C4ED3,0x8FADD206,0xBC9633E0,0xE7C565C2,0xF1C8F2C3,0xF2BFCC6B,0xF3106FE3,
        // b_bd_commercial.bd_commercial_06.m_bd_20_01
        0x087258F5,0x315D29D6,0x359B6F06,0x3B8DFC88,0x6D5EBA7B,0x79360639,0x9A5D8016,0xACC27626,0xBAAFC1A1,0xE4854BA6,0xE4B22491,0xF2E59683,
        // b_bd_industrial.bd_industrial_01.m_bd_21_01
        0x1161F119,0x1E1B1CFD,0x22C4567E,0x3787F236,0x42707422,0x5666EB2F,0x5ACE39F5,0x5E4D6457,0xA28533DC,0xC3C94037,0xCED5ABD0,0xD02F9F32,
        // b_bd_industrial.bd_industrial_01.m_bd_21_02
        0x0571EA3F,0x178C811C,0x20775C70,0x25D7FC4D,0x35A013BA,0x4464C2E4,0x5D763E5D,0x9A230965,0xB37AFC7D,0xCFD50014,0xE1B95B58,0xF9F19DEB,
        // b_bd_industrial.bd_industrial_01.mi_bd_21_02_colora
        0x00423862,0x03D5B584,0x0B532B8A,0x19FB1060,0x27303C61,0x7E0B66AB,0x92787F3F,0xACC03957,0xAE006CBE,0xDC2231F8,0xDE3AC63B,0xE605CDD0,
        // b_bd_industrial.bd_industrial_03.m_bd_23_03
        0x014E5A8C,0x03A91692,0x042904CD,0x108000B3,0x38E66874,0x6542428E,0x66701FF7,0x83F00C45,0xA5C714A1,0xB083FDFD,0xE356D44C,0xE985493A,
        // b_bd_residential.bd_residential_01.m_bdr01_02
        0x16DE5DF5,0x1F05061D,0x21ECC90A,0x233F63E9,0x45D7EB82,0x63B8B259,0xA373965D,0xABE4FB08,0xB3473681,0xD6BB19E6,0xDD9C0EF5,0xF6CAE551,
        // b_bd_residential.bd_residential_01.m_bdr01_03
        0x16784AB2,0x335C4440,0x45DBDE6F,0x4C1D24DC,0x76EB3529,0x8657B300,0xB72128E1,0xC0D946B7,0xDDCCC9AE,0xF0434387,0xF3E44FE8,0xF7EDFA2D,
        // b_bd_residential.bd_residential_02.m_bdrd_02_01
        0x0EE25DEF,0x314A3F47,0x4C77166B,0x6CE04AAA,0x90037656,0x91C30E8D,0xA81B0970,0xBFE5F63C,0xCAB2D400,0xCD6EA867,0xDD6A1FD9,0xEB3FC328,
        // b_bd_residential.bd_residential_03.m_bdrd_03_main
        0x0914370F,0x2550E47F,0x4E048421,0x566B2C9F,0x6B00F475,0x70D62772,0x7FD23507,0x836BAA2A,0x934642C4,0x9399CE98,0xA70300F3,0xC91AE160,
        // b_bd_skyscrapers.bd_skyscraper_01.m_bd_s_01_01
        0x25A5DB5D,0x43E58C96,0x514DEB72,0x7ADA6B2F,0x92FC6FFE,0xA246DDE5,0xA33D822E,0xAF14897D,0xD277DAE2,0xDC49407C,0xE5FAEEDC,0xEC97BBB9,
        // b_bd_skyscrapers.bd_skyscraper_01.mi_bds01_04_color
        0x3744CB24,0x37ACB569,0x5C04C852,0x780054F4,0x8B9740C9,0x8CE3D0C0,0x9D868AC3,0xC4BFFC4F,0xD287D55F,0xDCD5A9E2,0xE5D0A9B1,0xEDF9F21A,
        // b_bd_skyscrapers.bd_skyscraper_03.m_bd_08_01
        0x11AC2349,0x16160D26,0x164ACCE6,0x1978560E,0x37597F94,0x51FA577A,0x5895D15F,0x58C18086,0x60A576F2,0xE4547153,0xEBA5C05D,0xF09B5674,
        // b_bd_skyscrapers.bd_skyscraper_05.m_bds05_01
        0x07DAF3DE,0x0E9B4544,0x16AC0EB0,0x1DEAEA2F,0x370EB534,0x40442AE1,0x593C7F3D,0x66D91AA2,0x778421E7,0x872021E0,0x8BEE14ED,0xF76AD647,
        // b_bd_skyscrapers.bd_skyscraper_05.m_bds05_02
        0x25E10C9A,0x269D14F2,0x29E59B8A,0x47009566,0x4954DCDB,0x81C0D32A,0x8D5C6D3D,0x95A68C9D,0x9744DFF9,0xB17582A6,0xC557ACCE,0xE92F03F2,
        // b_bd_skyscrapers.bd_skyscraper_07.m_bd_skyscraper_07_03
        0x1AA549FD,0x2AE49C92,0x3375688B,0x47A38763,0x4BDCD787,0x4E559A18,0x5AD0C8DB,0x774BBE59,0x81443D9D,0x8260F975,0xD8CF112B,0xDCDE48C3,
        // b_bd_skyscrapers.bd_skyscraper_08.m_bd_skyscraper_08_01
        0x0516247F,0x0782C7D6,0x592FF45E,0x5D02C064,0x626EC3DD,0x8F1F3CB9,0x974A1E91,0xBB9AACDB,0xC23E8A1C,0xD5434F84,0xE482773C,0xE96D92DD,
        // b_bd_skyscrapers.bd_skyscraper_10.m_bd_25_03
        0x051E9A31,0x0D16863E,0x0EC3833A,0x26F0093C,0x43D89350,0x61625C0F,0x8AAD9AD4,0x90B9A528,0xB37FAEA8,0xD614841A,0xDA5BE314,0xE4684F2D,
        // b_bd_skyscrapers.bd_skyscraper_11.m_bd_26_02
        0x0545DF36,0x2ABC11E2,0x61E095C7,0x71FE1081,0x8966B10F,0x9CC6DE6A,0xA7916604,0xAF4CD4AD,0xBA8244C7,0xC0BB4E62,0xC2586164,0xC39346D9,
        // b_bd_skyscrapers.bd_skyscraper_11.m_bd_26_04
        0x13F065F3,0x4582DE04,0x4692F9EE,0x60420379,0x68448215,0x7FFB3929,0x8A17FD58,0xA9A069B8,0xC39E490C,0xC62E0823,0xCC8E5F29,0xD289D388,
        // b_bd_skyscrapers.bd_skyscraper_13.m_bd_28_01
        0x16F30200,0x2FA7F1A4,0x352023A8,0x57636873,0x674CC801,0x97224B9E,0xC6D86531,0xCC4986BE,0xD6AF312C,0xE141D3D5,0xEB1B9CC9,0xFDE47830,
        // b_bd_skyscrapers.bd_skyscraper_13.m_bd_28_02
        0x11B8CF6E,0x22D4E0D5,0x2BFB16A1,0x36A2C2DA,0x7608CA0F,0x9459447E,0x98FB633E,0x9CEC78EF,0xB3C4B9A7,0xCAC8C266,0xECA3B0E1,0xFCAC3829,
        // b_c_01.m_c_01_facade
        0x0214D61F,0x078185B5,0x273B1CD6,0x27C5F04E,0x4486C796,0x465840FE,0x7128954F,0x9F18B956,0xA8B39CEA,0xBDE28BC6,0xD09F7F09,0xF2947242,
        // b_c_01.m_c_01_facade_coloura
        0x0E9CBED2,0x1C73CF62,0x42462F9F,0x605136BB,0x915702F0,0xA494451C,0xBA281297,0xC9BFAA0A,0xD2A1C307,0xF76AA69F,0xF7AB55C8,0xFA75ADFF,
        // b_c_03.m_c_03_facade
        0x1A9B6C2D,0x2909DCCE,0x668056B2,0x66BAEA18,0xABC23958,0xB0A36181,0xB249717D,0xBD28472F,0xBEF0B67E,0xD0B0BC08,0xD98FB32A,0xFAA71370,
        // b_c_03.m_c_03_storefront
        0x06EC11DF,0x2A0DBE33,0x4597DCCC,0x523E0026,0x5ED16584,0x68D8B6E3,0x7B4B19B5,0x95437708,0xA29D69B3,0xB569DAC5,0xD66250FA,0xD6A3DB57,
        // b_c_05.m_c_05_facade
        0x1EEF8130,0x5647D71C,0x6602A596,0x8BC81A45,0x944CB0A9,0x97AFC05F,0xA7038274,0xC9B4C9B5,0xD9439864,0xDDBC8243,0xEA039513,0xF2BEBB82,
        // b_c_05.m_c_05_storefront
        0x0919C3A4,0x11D40093,0x16DF5AE9,0x348B6E7C,0x388C8F4D,0x4C9F1C87,0xA5F584CD,0xB13FF110,0xC6FAE18D,0xCC9DA979,0xF581786F,0xFD825E77,
        // b_c_05.m_c_05_storefront_sp01golden
        0x2A3CA4E1,0x31FEB76B,0x32D1A70C,0x4961B80F,0x652E97FE,0x94F12CE0,0x9FE91490,0xBDE244E9,0xC8E27E16,0xCCD696CF,0xE8C5DF40,0xE9FBF1AB,
        // b_c_06.m_c_06_02
        0x29A6793A,0x58C5D46E,0x60319486,0x60AEE7B7,0x6A539BFB,0x731E9704,0x829A8A10,0xADF373E1,0xB15B4ADE,0xBAA95438,0xDE375328,0xEFBAFDD7,
        // b_i_01.m_i_01_facade_03
        0x09292C4A,0x20590EBA,0x66F90C76,0x7AADD125,0x7EAC01FD,0x804CF358,0x884903A3,0x957E5FE2,0xBFCB3A78,0xDE04B637,0xDF7C3980,0xF8A6C51B,
        // b_i_03.m_i_03_facade_01
        0x1CD20440,0x48B4443A,0x528D7192,0x5E9795F9,0x718D9A3D,0x7F8534F0,0x8C154A06,0x99E3AD74,0xBC58C77D,0xC172CACB,0xDE8930A7,0xF100AFAA,
        // b_i_03.m_i_03_facade_02
        0x9A605C73,
        // b_i_03.mi_03_facade_01_loi
        0x05444053,0x25C34609,0x2CE33F27,0x47DB638F,0x50938B8E,0x5A2D474C,0x664F4885,0xD1453063,0xD7197937,0xDFD4B5A1,0xE170EE00,0xF2482C13,
        // b_i_03.mi_i_03_facade_01_blue
        0x062F35AB,0x18467D87,0x1FEAC6F9,0x21966E67,0x4555A3B0,0x8ABF32A9,0x8B53F687,0xB84E6325,0xB87D5B88,0xBB260DD4,0xC0F1A970,0xEC0C18A8,
        // b_r_01.m_r_01_facade_01
        0x2C3231DD,0x342D6BCD,0x38A2B6D2,0x85DF3F5C,0x8A402E46,0x8DDA6137,0x9B7F6756,0xB24A3BBC,0xB67CD7F2,0xDCB23D64,0xE2829A0B,0xF8ED1FE1,
        // b_r_01.m_r_01_storefront_01
        0x1B4BD96B,0x2801389C,0x4C80D157,0x515E45F8,0x6BDF4FC4,0x7B362A34,0x7D3CD932,0x83603B47,0x92066A50,0xD388F329,0xDC92DBC2,0xF5FAC179,
        // b_r_02.m_r_02_facade_01
        0x12C6529B,0x229C6318,0x2AC2BD79,0x56722A33,0x70E2F7EB,0x94E2BD69,0x98D44A95,0x9DE9E524,0xADB14929,0xC578748C,0xE53ED4BF,0xEFCD4040,
        // b_r_02.m_r_02_storefront_01
        0x2C9A7661,0x44492434,0x4B771A09,0x617BE632,0x671F6B65,0x8547D93C,0x916043F6,0xC7A760C0,0xD678A89D,0xF281CE56,0xFA471F78,0xFDC90C52,
        // b_r_02.mi_r_02_storefront_01_color
        0x16C9762B,0x2423E303,0x2748742A,0x29B012B0,0x448C1B6F,0x56F14863,0x62E6D03D,0x7A4032C1,0x8307C15E,0xA1F8C8C4,0xC3A093D6,0xC6F1E62E,
        // b_r_03.m_r_03_03_facade_01
        0x05F4373B,0x0A502D8C,0x0F36BEF1,0x12220A32,0x2F6580D4,0x55531DB7,0x678BFA8A,0x6C03E047,0x81C9D787,0x9E6ED1FF,0xA45840C6,0xDADA7637,
        // b_r_03.m_r_03_03_facade_02
        0x1EFEB8E2,0x311DF899,0x5E6976BB,0x725A68B0,0x808093A5,0x969AE9B0,0x99A73220,0x9B96FF65,0xA9CF28C4,0xC1F2E0C5,0xD146E1E6,0xF9B35DF9,
        // b_r_03.m_r_03_03_storefront01
        0x01D594BF,0x5667B946,0x7A53E64A,0x8FB31EFE,0x93EB6CD4,0xDFFD267F,
        // b_r_04.m_r_04_facade_01
        0x0A37D860,0x0E390B8D,0x1F06333C,0x41E10D0A,0x63F374C7,0x73FEC6EC,0x901E23AB,0x94BFC8EE,0x9A1B9362,0x9E92C755,0xF967A108,0xFBDFD6A6,
        // b_r_04.m_r_04_facade_01_alpha
        0x25FECA5B,0x3634049C,0x5AACDE28,0x5C7D09CD,0x988F9B1E,0xA2540D9E,0xA64C709F,0xAB86E992,0xB23B0A68,0xDC80B2B6,0xFBE5B5C5,0xFC757B5D,
        // b_r_04.m_r_04_storefront_01
        0x05735204,0x0EE42D71,0x338A77EF,0x36E1B2CE,0x657C8AE7,0x78244263,0x92C9C135,0x9972219C,0xC96CCC1B,0xECE6AFB8,0xF8565FDD,0xFEFA262C,
        // b_r_04.mi_r_04_storefront_01_orange
        0x00FA5921,0x17F77024,0x4BAE6F1E,0x5006BA06,0x5FE33EC8,0xB1DA1FDB,0xB988B30C,0xBEB1CAD9,0xD0294015,0xD45A3526,0xDE9045E2,0xE6B2B45E,
        // b_r_05.m_r_05_facade_01
        0x0F40E820,0x161C9F08,0x173C418C,0x27367FAB,0x34E1A328,0x3BD28623,0x650F13AA,0x854624C9,0x9A1237FE,0xB80FC0DE,0xF2D02345,0xFA278F93,
        // b_r_06.m_r_06_storefront_02
        0x1BBED32B,0x22691BCB,0x3214AA2D,0x42912F36,0x4AE49D10,0x6E3E71BF,0x700E3766,0x986E1BCF,0x9F75A802,0xC815A7DB,0xDC309F2E,0xE4301411,
        // b_r_06.mi_r_06_storefront_02_blue
        0x0CAF9401,0x1A1656C9,0x883C0D90,0x94FB3406,0x9A344AD3,0xB7458620,0xB95C09E6,0xCAF6FB13,0xCD0E89E4,0xD039EA76,0xF40A25FB,0xF93F8DE8,
        // b_vista.sp06.m_vista_buildings_cubemap
        0x07C3E9FC,0x09ABF23B,0x3338733A,0x37D9B617,0x3D10B206,0x73B0C1F9,0x80636CDD,0x85922E10,0xA548309F,0xA7A0B291,0xAC4ACBDF,0xE9F57905,
        // b_vista.sp08.m_vista_buildings_cubemap
        0x021084A5,0x0D5A34B2,0x0EA9E1B2,0x4FA295BA,0x52983EB8,0x536B3014,0x54D9736B,0x64B22FE9,0x71473CAA,0xA5780617,0xA6792D38,0xB494D110,
        // p_sp01.sp01_stbuildings_01.m_c_05_facade
        0x0047C1BF,0x066EE9BC,0x334DA59C,0x3E064B2B,0x3ED626A5,0x53A6F831,0x8355A4A8,0x8E4293D6,0xA22E36EC,0xBFE349A9,0xED47131A,0xFFFCF347,
    };
    if (cube) {
        for (unsigned h : windows) if (hash == h) return true;
    } else {
        for (unsigned h : painted) if (hash == h) return true;
    }
    return false;
}

// The same program with our picture, without the comments.
void Rewrite(const DWORD* code, UINT words, const Facts& f, std::vector<DWORD>& out) {
    const DWORD t = f.temps, x = D3DSP_NOSWIZZLE;
    out.clear();
    out.push_back(code[0]);
    const bool painted = !f.cubes;
    const bool boost = !painted && PaintedProgram(code, words, true);
    if (boost) { // c61.x = 1
        out.insert(out.end(), {Op(D3DSIO_DEF, 5), kConst | D3DSP_WRITEMASK_ALL | (kPlace+1), 0x3f800000u, 0u, 0u, 0u});
    }
    constexpr DWORD rgb = D3DSP_WRITEMASK_0 | D3DSP_WRITEMASK_1 | D3DSP_WRITEMASK_2;
    constexpr DWORD w = 0xFFu << D3DVS_SWIZZLE_SHIFT;
    for (UINT i = 1; i < words - 1;) {
        const UINT n = Length(code[i]);
        const DWORD op = code[i] & D3DSI_OPCODE_MASK;
        if (i == f.body) {
            const DWORD fetch[] = {
                Op(D3DSIO_DCL, 2), 0x80000000u, kMisc | D3DSP_WRITEMASK_0 | D3DSP_WRITEMASK_1 | D3DSMO_POSITION,
                Op(D3DSIO_DCL, 2), 0x80000000u | D3DSTT_2D, kSamp | D3DSP_WRITEMASK_ALL | kSampler,
                // mad t.xy, vPos.xyxx, c60, c60.zwzw
                Op(D3DSIO_MAD, 4), kTemp | D3DSP_WRITEMASK_0 | D3DSP_WRITEMASK_1 | t, kMisc | 0x04u << D3DVS_SWIZZLE_SHIFT | D3DSMO_POSITION,
                    kConst | x | kPlace, kConst | 0xEEu << D3DVS_SWIZZLE_SHIFT | kPlace,
                Op(D3DSIO_TEX, 3), kTemp | D3DSP_WRITEMASK_ALL | t, kTemp | x | t, kSamp | x | kSampler,
                // mov_sat t, t: some materials take the cube to the 10th power for their glints
                Op(D3DSIO_MOV, 2), kTemp | D3DSP_WRITEMASK_ALL | D3DSPDM_SATURATE | t, kTemp | x | t,
            };
            out.insert(out.end(), std::begin(fetch), std::end(fetch)-3);
            if (boost) {
                // Save the ordinary cube blend in u.w. Only the excess
                // above one reaches the extra blend after baked lighting.
                out.insert(out.end(), {
                    Op(D3DSIO_MOV, 2), kTemp | D3DSP_WRITEMASK_3 | D3DSPDM_SATURATE | (t+1), kTemp | x | t,
                    Op(D3DSIO_ADD, 3), kTemp | D3DSP_WRITEMASK_3 | t, kTemp | x | t, kConst | D3DSPSM_NEG | (kPlace+1),
                });
            } else if (painted) { // ordinary cube pixels and all walls get zero weight
                out.insert(out.end(), {Op(D3DSIO_MOV, 2), kTemp | D3DSP_WRITEMASK_3 | t, kTemp | x | t | D3DSPSM_NEG});
            }
            out.insert(out.end(), std::end(fetch)-3, std::end(fetch));
        }
        if (op != D3DSIO_COMMENT) out.insert(out.end(), code + i, code + i + n);
        if ((painted || boost) && i == words-9) {
            // Split the light between the room and the reflected city.
            // Keep the original HDR range, including bright interiors.
            const DWORD lit = kTemp | (t+1), city = kTemp | t;
            out[out.size()-4] = lit | rgb | D3DSPDM_PARTIALPRECISION;
            const DWORD gain[] = {
                Op(D3DSIO_ADD, 3), city | rgb, city | x, lit | x | D3DSPSM_NEG,
                Op(D3DSIO_MAD, 4), code[i+1], city | w, city | x, lit | x,
            };
            out.insert(out.end(), std::begin(gain), std::end(gain));
        }
        if (i >= f.body && IsRead(op) && f.cubes >> (code[i + 3] & 15) & 1) {
            const DWORD cube = kTemp | (code[i + 1] & D3DSP_REGNUM_MASK);
            const DWORD mix[] = {                                               // add u.xyz, t, -cube    mad cube.xyz, t.w, u, cube
                Op(D3DSIO_ADD, 3), kTemp | rgb | (t + 1), kTemp | x | t, cube | x | D3DSPSM_NEG,
                Op(D3DSIO_MAD, 4), cube | rgb, kTemp | w | (boost ? t+1 : t), kTemp | x | (t + 1), cube | x,
            };
            out.insert(out.end(), std::begin(mix), std::end(mix));
        }
        i += n;
    }
    out.push_back(D3DSIO_END);
}

struct Entry { IDirect3DPixelShader9 *game, *ours; bool takesSampler; };
// What was found out about each program, by its address. Open addressing without gaps: this is asked once per program the game binds.
class Table {
    std::vector<Entry> slots;
    unsigned count = 0;
    unsigned Home(const void* p) const { return unsigned(uintptr_t(p) >> 3) * 2654435761u >> 7 & unsigned(slots.size() - 1); }
    unsigned Slot(const void* p) const {
        unsigned i = Home(p), last = unsigned(slots.size() - 1);
        while (slots[i].game && slots[i].game != p) i = i + 1 & last;
        return i;
    }
public:
    Entry* Find(const void* p) { if (slots.empty()) return nullptr; Entry& e = slots[Slot(p)]; return e.game ? &e : nullptr; }
    Entry* Add(const Entry& e) {
        if ((count + 1) * 2 > slots.size()) {
            std::vector<Entry> old(slots.empty() ? 512 : slots.size() * 2);
            old.swap(slots);
            for (auto& o : old) if (o.game) slots[Slot(o.game)] = o;
        }
        ++count;
        return &(slots[Slot(e.game)] = e);
    }
    void Erase(Entry* e) {
        const unsigned last = unsigned(slots.size() - 1);
        unsigned gap = unsigned(e - slots.data());
        --count;
        for (unsigned i = gap;;) {
            slots[gap] = {};
            do {                                                            // the next one that may move into the gap
                i = i + 1 & last;
                if (!slots[i].game) return;
            } while ((i - Home(slots[i].game) & last) < (i - gap & last));
            slots[gap] = slots[i];
            gap = i;
        }
    }
    template<class F> void Each(F&& f) { for (auto& e : slots) if (e.game) f(e); }
    void Clear() { if (!slots.empty()) slots.assign(512, {}); count = 0; }
};

// Everything below belongs to the render thread, like the game's own handling of its programs. While the game loads without one, its place is taken by
// the thread that stopped it, never by two at once.
Table programs;
Counts counts;
IDirect3DDevice9* device;
IDirect3DTexture9* shown;
IDirect3DPixelShader9* replaced;    // the game's program, while ours is bound in its place
bool active, exact, lost;           // exact: a texel for every pixel. lost: the game has put something else on our sampler

using Release_t = ULONG(WINAPI*)(IDirect3DPixelShader9*);
Release_t release;
// The address of a program that is gone can come back for another one.
ULONG WINAPI Released(IDirect3DPixelShader9* p) {
    const ULONG left = release(p);
    if (left) return left;
    if (p == replaced) replaced = nullptr;
    if (Entry* e = programs.Find(p)) {
        IDirect3DPixelShader9* ours = e->ours;
        programs.Erase(e);
        if (ours) release(ours);
    }
    return 0;
}

Entry* Learn(IDirect3DPixelShader9* game) {
    static std::vector<DWORD> code, ours;
    const double start = Now();
    Entry e{ game, nullptr, false };
    if (!release && !HookSlot(*(uintptr_t*)game, 2 * 4, 0, (void*)Released, (void**)&release, "city program release")) return nullptr;
    try {
        UINT bytes = 0;
        Facts f;
        if (SUCCEEDED(game->GetFunction(nullptr, &bytes)) && bytes >= 16 && bytes % 4 == 0 && bytes < 1u << 18) {
            code.resize(bytes / 4);
            if (SUCCEEDED(game->GetFunction(code.data(), &bytes)) && Look(code.data(), bytes / 4, f)) {
                e.takesSampler = f.samplers >> kSampler & 1;
                // Some baked vertex variants without a cube omit TEXCOORD6.
                // For those the exact base-pass hash is the check for baked light.
                if (f.cubes ? f.baked : PaintedProgram(code.data(), bytes / 4)) {
                    if (e.takesSampler) ++counts.full;
                    else if (!f.plain) ++counts.failed;
                    else {
                        Rewrite(code.data(), bytes / 4, f, ours);
                        if (SUCCEEDED(device->CreatePixelShader(ours.data(), &e.ours))) ++counts.glass;
                        else { e.ours = nullptr; ++counts.failed; }
                    }
                }
            }
        }
        ++counts.looked;
        Entry* kept = programs.Add(e);
        counts.seconds += Now() - start;
        return kept;
    } catch (const std::exception&) {
        if (e.ours) { e.ours->Release(); --counts.glass; }
        static ub::MemoryWarning low; low("city shader");
        return nullptr;
    }
}

void Show() {
    SetSampler(device, kSampler, shown, !exact);
    lost = false;
}
HRESULT WINAPI SetProgram(IDirect3DDevice9* d, IDirect3DPixelShader9* game) {
    replaced = nullptr;
    if (d == device && game) {
        const Entry* e = programs.Find(game);
        if (!e) e = Learn(game);
        if (e && e->ours) {
            if (lost) Show();
            const HRESULT hr = d->SetPixelShader(e->ours);
            if (SUCCEEDED(hr)) { replaced = game; return hr; }
        } else if (e && e->takesSampler) lost = true;
    }
    return d->SetPixelShader(game);
}
// In the place of the method the game fetches in SetBoundShaderState, with the device's table in ECX and the arguments ready.
__declspec(naked) void Dispatch() {
    __asm {
        cmp byte ptr [active], 0
        jne replace
        jmp dword ptr [ecx + 1ACh]
    replace:
        jmp SetProgram
    }
}
// On the render thread, the only one that runs these bytes, and only when the first picture of the city is there.
bool Patch() {
    static int state;
    if (!state) {
        uint8_t method[6] = { 0xBA, 0, 0, 0, 0, 0x90 };                      // mov edx, Dispatch
        const uintptr_t to = uintptr_t(Dispatch);
        memcpy(method + 1, &to, 4);
        state = PatchBytes(0x018BB433, method, "\x8B\x91\xAC\x01\x00\x00", 6, "city glass program") ? 1 : -1;
    }
    return state > 0;
}
} // namespace

bool Begin(IDirect3DDevice9* d, IDirect3DTexture9* picture, const RECT& view) {
    End();
    const float w = float(view.right - view.left), h = float(view.bottom - view.top);
    D3DSURFACE_DESC s;
    if (!d || !picture || !(w > 0 && h > 0) || FAILED(picture->GetLevelDesc(0, &s)) || !Patch()) return false;
    if (device != d) {
        Drop();
        device = d;
    }
    const float place[] = { 1 / w, 1 / h, (.5f - view.left) / w, (.5f - view.top) / h };
    if (FAILED(d->SetPixelShaderConstantF(kPlace, place, 1))) return false;
    shown = picture;
    exact = float(s.Width) == w && float(s.Height) == h;
    Show();
    return active = true;
}
void End() {
    if (!active) return;
    active = false;
    if (replaced) device->SetPixelShader(replaced);
    replaced = nullptr;
    device->SetTexture(kSampler, nullptr);
    shown = nullptr;
}
void Drop() {
    End();
    programs.Each([](Entry& e) { if (e.ours) release(e.ours); });
    programs.Clear();
    device = nullptr;
    counts = {};
}
IDirect3DPixelShader9* Original(IDirect3DPixelShader9* bound) {
    if (bound && counts.glass) programs.Each([&](Entry& e) { if (e.ours == bound) bound = e.game; });
    return bound;
}
const Counts& Seen() { return counts; }
} // namespace ub::city
