// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// No game process. Optional binary pipe to smooth_arms_lab.py.
#include "game_image.h"
#include "../src/render/smooth_arms.cpp"
#include <fcntl.h>
#include <io.h>
#include <malloc.h>
namespace skin {
#include "../src/render/skin.cpp"
}

static void Bounds() {
    std::vector<Vertex> v(UINT16_MAX);
    v[0].p = {0,0,0}; v[1].p = {1,0,0}; v[2].p = {0,1,0}; v[3].p = {1,1,0};
    Index ib[] = {0,1,2,2,1,3};
    Chunk c{};
    Section s{0,0,0,2};
    auto split = [&](unsigned n) {
        c.rigid = int(n);
        Plan p;
        if (!Split(p, v.data(), n, ib, 2, &s, 1, &c, false)) return false;
        CHECK(p.Size() == n+5 && p.indices.size() == 30);
        CHECK(*std::max_element(p.indices.begin(),p.indices.end()) < p.Size());
        return true;
    };
    CHECK(split(4) && split(UINT16_MAX-5) && !split(UINT16_MAX-4) && !split(UINT16_MAX+1));
    CHECK(!split(3));
    ib[2] = 1;
    CHECK(!split(4));
    ib[2] = 2;
    v[2].p = {2,0,0};
    CHECK(!split(4));
    s.triangles = UINT16_MAX;
    CHECK(!split(4));
    CHECK(AverageUV(0,0x3c00) == 0x3800);
    for (unsigned i = 0; i <= 0x3c00; ++i) CHECK(AverageUV(i,i) == i);
}

struct Mesh {
    char lod[0x100]{};
    Section sections[3]{};
    Chunk chunks[3]{};
    Index palettes[3][75]{};
    std::vector<Vertex> vb;
    std::vector<Index> ib;
    void Read(const Model& m) {
        vb.resize(m.vertices+1);       // soft skin loop reads past UV0, as in skin_test.cpp
        ib.resize(3*m.triangles);
        CHECK(fread(vb.data(),sizeof(Vertex),m.vertices,stdin) == m.vertices);
        CHECK(fread(ib.data(),sizeof(Index),ib.size(),stdin) == ib.size());
        for (unsigned i = 0; i < m.parts; ++i) {
            auto& c = chunks[i];
            CHECK(fread(sections+i, sizeof(Section), 1, stdin) == 1);
            CHECK(fread(&c.first,4,1,stdin) && fread(&c.rigid,4,3,stdin) == 3);
            c.capacity = c.count = int(m.part[i].bones);
            c.bones = palettes[i];
            CHECK(fread(palettes[i],2,c.count,stdin) == unsigned(c.count));
        }
        At<void*>(lod,0) = sections;
        At<unsigned>(lod,4) = At<unsigned>(lod,16) = m.parts;
        At<void*>(lod,12) = chunks;
        At<void*>(lod,0x4C) = ib.data();
        At<unsigned>(lod,0x50) = unsigned(ib.size());
        At<unsigned>(lod,0x84) = At<unsigned>(lod,0xBC) = m.vertices;
        At<unsigned>(lod,0xAC) = 1;
        At<void*>(lod,0xB4) = vb.data();
        At<int>(lod,0xB8) = sizeof(Vertex);
    }
};
static void CheckMesh(Mesh& mesh, Asset& asset) {
    const Model& m = asset.model;
    auto lod = mesh.lod;
    Plan bad;
    mesh.ib[1] ^= 4;
    CHECK(!Build(bad,m,lod));
    mesh.ib[1] ^= 4;
    mesh.vb[2].weight[0] ^= 2;
    CHECK(!Build(bad,m,lod));
    mesh.vb[2].weight[0] ^= 2;
    At<int>(lod,0xB8) += 4;
    CHECK(!Build(bad,m,lod));
    At<int>(lod,0xB8) -= 4;
    mesh.palettes[0][1] ^= 1;
    CHECK(!Build(bad,m,lod));
    mesh.palettes[0][1] ^= 1;
    double start = ub::Now();
    asset.Prepare(lod);
    auto& p = asset.plan;
    CHECK(asset.ready && p.Size() < UINT16_MAX);
    fprintf(stderr, "%u -> %u vertices, VB %u bytes, IB %zu bytes, first build %.3f ms\n",
            m.vertices, p.Size(), p.Bytes(), p.indices.size()*2, (ub::Now()-start)*1e3);
    CHECK(p.indices.size() == mesh.ib.size()*5);
    CHECK(!memcmp(p.indices.data(),mesh.ib.data(),mesh.ib.size()*2));
    CHECK(*std::max_element(p.indices.begin(),p.indices.end()) < p.Size());
    CHECK(p.Size() == (&asset == &arms ? 14935u : 11600u));
    CHECK(fwrite(p.indices.data()+mesh.ib.size(),2,mesh.ib.size()*4,stdout) == mesh.ib.size()*4);
}

struct Skin {
    char frame[0x140]{};
    alignas(16) float matrix[74][16]{};
    std::vector<Posed> pose, dest;
    explicit Skin(unsigned count) : pose(count), dest(count+1) {
        At<void*>(frame,0x30) = matrix;
        At<void*>(frame,0x34) = pose.data();
        for (auto& r : matrix) r[0] = r[5] = r[10] = r[15] = 1;
    }
    void Run(Mesh& mesh) {
        CHECK(skin::MovePoints(frame,mesh.lod));
    }
};

static void Poses(Mesh& mesh, Skin& skinning) {
    unsigned count = 0;
    CHECK(fread(&count,4,1,stdin) && count < 2048);
    for (unsigned i = 0; i < count; ++i) {
        CHECK(fread(skinning.matrix,64,74,stdin) == 74);
        CHECK(fread(mesh.vb.data(),sizeof(Vertex),upper.vertices,stdin) == upper.vertices);
        skinning.Run(mesh);
        auto dest = skinning.dest.data();
        memcpy(dest,skinning.pose.data(),armBytes);
        memset(dest+arms.plan.Size(),0x5a,sizeof(Posed));
        Pose(arms.plan,skinning.pose.data(),dest+upper.vertices);
        for (unsigned j = 0; j < sizeof(Posed); ++j) CHECK(At<uint8_t>(dest+arms.plan.Size(),j) == 0x5a);
        CHECK(fwrite(dest, sizeof(Posed), arms.plan.Size(), stdout) == arms.plan.Size());
    }
}
static void Bench(Mesh& mesh, Skin& s) {
    // Alternative b. Repacked into rigid/soft runs by the lab script.
    Mesh expanded;
    Model big = upper;
    big.vertices = arms.plan.Size();
    expanded.Read(big);
    for (auto& c : expanded.chunks) CHECK(c.first+c.rigid+c.soft <= int(big.vertices));
    double times[3][21];
    constexpr int calls = 64;
    for (int r = 0; r < 21; ++r) for (int i = 0; i < 3; ++i) {
        int k = (r+i)%3;
        double start = ub::Now();
        for (int j = 0; j < calls; ++j) {
            s.matrix[19][12] += .0001f;
            s.Run(k == 2 ? expanded : mesh);
            memcpy(s.dest.data(),s.pose.data(),k == 2 ? arms.plan.Bytes() : armBytes);
            if (k == 1) Pose(arms.plan,s.pose.data(),s.dest.data()+upper.vertices);
            _ReadWriteBarrier();
        }
        times[k][r] = (ub::Now()-start)*1e6/calls;
    }
    for (auto& t : times) std::sort(t,t+21);
    fprintf(stderr,"warm CPU median us, skin + copy %.2f, A %.2f (+%.2f), B %.2f (+%.2f)\n",
            times[0][10],times[1][10],times[1][10]-times[0][10],times[2][10],times[2][10]-times[0][10]);
}

#ifdef UB_ARM_GPU
#include "smooth_arms_gpu.h"
#endif
int main(int argc, char** argv) {
    game::Load(argc != 4);
    CHECK(Early()); // checks all instruction spans against the original file
    Bounds();
    if (argc < 2) { puts("SmoothArms bounds and code checks passed"); return 0; }
    _setmode(_fileno(stdin),_O_BINARY);
    _setmode(_fileno(stdout),_O_BINARY);
    for (uintptr_t fn : {0x1A5DA50,0x1A5DA90,0x1A5DAC0,0x1A5DB00}) ((void(*)())fn)();
    Mesh bottom, top;
    bottom.Read(lower);
    top.Read(upper);
    CheckMesh(bottom,legs);
    CHECK(fwrite(legs.plan.legs.data(),1,legs.plan.Bytes(),stdout) == legs.plan.Bytes());
    CheckMesh(top,arms);
    Skin s(arms.plan.Size());
    Poses(top,s);
    if (!strcmp(argv[1],"bench")) Bench(top,s);
#ifdef UB_ARM_GPU
    if (argc == 4) gpu::Run(top,bottom,s.pose.data(),argv[2],argv[3]);
#else
    CHECK(argc != 4); // rebuild with /DUB_ARM_GPU for --gpu
#endif
    return 0;
}
