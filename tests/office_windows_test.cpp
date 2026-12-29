// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
#include "game_image.h"
#include "../src/render/office_windows.cpp"

struct Object { char pad[0x2C]; Bounds bounds; };
Object pane{{}, {3903.97f,8408,13104,113,9,145,183.6f}};
Object blind{{}, {3897.6f,8397.6f,13142.4f,103.4f,3.4f,103.4f,145.8f}};
Object sheet{{}, {6145,8420.9f,12767.1f,2820.7f,2.08f,508.1f,3988.7f}};

int main() {
    game::Load();
    CHECK(Early());
    auto& instruction = ub::Global<unsigned char>(0xCE440F);
    instruction ^= 1;
    CHECK(!Early());
    instruction ^= 1;
    alignas(16) char view[0x790]{};
    auto& eye = ub::At<float[4]>(view, 0x1D0);
    auto& layers = ub::At<List>(view, 0x354);
    eye[0]=4106; eye[1]=7465; eye[2]=12836; eye[3]=1;
    Layer data[] = {{&pane,0,671.35f},{&blind,0,671.36f},{&sheet,0,500.f}};
    layers = {data,3,3};
    Sort(&layers, 4);
    CHECK(data[0].info==&sheet && data[1].info==&pane && data[2].info==&blind);
    CHECK(data[1].depth==671.35f);
    data[0].depth = 1000.f;
    data[2].depth = 650.f;
    Sort(&layers, 4);
    CHECK(data[0].depth==1000.f && data[2].depth==650.f);

    // Same objects seen from the other side or in another depth group.
    data[0].depth = 400.f;
    eye[1]=8500;
    Sort(&layers, 4);
    CHECK(data[2].info==&sheet && data[2].depth==400.f);
    eye[1]=7465;
    Sort(&layers, 3);
    CHECK(data[2].info==&sheet && data[2].depth==400.f);
    // Respect explicit priorities and ignore other meshes.
    data[2].priority = 1;
    Align(layers);
    CHECK(data[2].depth==400.f);
    data[2].priority = 0;
    sheet.bounds.y+=20;
    Align(layers);
    CHECK(data[2].depth==400.f);
    sheet.bounds.y-=20;
    layers.count = 1;
    Sort(&layers, 4);
    CHECK(data[0].info==&pane);
    printf("office windows OK\n");
}
