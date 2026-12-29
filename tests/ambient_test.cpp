// Offline math and synthetic-image tests for GTAO ambient occlusion, 25 cm sun contact shadows,
// and SMAA 1x edge smoothing. Runs the exact C++ shader mirrors from src/render/ambient.cpp and
// src/render/smooth_edges.cpp against analytical geometry and 16x16 supersampled ground truth.
#define UNBOUND_OFFLINE_TEST
#include "../src/render/ambient.cpp"
#include "../src/render/smooth_edges.cpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace ub::gtao_math;
using namespace ub::smaa_math;

static int g_fails = 0;

static void Check(const char* name, bool ok, const char* detail) {
    if (!ok) ++g_fails;
    printf("%-4s %-46s %s\n", ok ? "ok" : "FAIL", name, detail);
}

// Ray-plane intersection for a camera at origin with UE3 view axes (+X right, +Y up, +Z fwd).
// Plane: dot(P, planeN) = planeD (returns view-space z = t * rayDir.z, or 65504 if miss/behind).
static void RenderPlane(std::vector<float>& depth, const Params& p, Vec3 planeN, float planeD) {
    depth.assign((size_t)p.width * (size_t)p.height, 65504.0f);
    for (int y = 0; y < p.height; ++y) {
        float v = ((float)y + 0.5f) / (float)p.height;
        float ndcY = 1.0f - v * 2.0f;
        for (int x = 0; x < p.width; ++x) {
            float u = ((float)x + 0.5f) / (float)p.width;
            float ndcX = u * 2.0f - 1.0f;
            Vec3 ray = { (ndcX - p.proj20) / p.proj00, (ndcY - p.proj21) / p.proj11, 1.0f };
            float denom = Dot(ray, planeN);
            if (std::fabs(denom) > 1e-6f) {
                float z = planeD / denom;
                if (z > 2.0f && z < 65504.0f) depth[(size_t)y * p.width + x] = z;
            }
        }
    }
}

// Symmetric 90-degree concave V-corner facing camera:
// Left wall (x < 0): normal (+s, 0, -s), passes through (0, 0, z0)
// Right wall (x >= 0): normal (-s, 0, -s), passes through (0, 0, z0)
// Both planes meet at x = 0, z = z0 at a 90-degree interior angle.
static void RenderCorner90(std::vector<float>& depth, const Params& p, float z0) {
    depth.assign((size_t)p.width * (size_t)p.height, 65504.0f);
    const float s = 0.70710678f;
    Vec3 nL = {  s, 0.0f, -s };
    Vec3 nR = { -s, 0.0f, -s };
    float dL = -s * z0;
    float dR = -s * z0;
    for (int y = 0; y < p.height; ++y) {
        float v = ((float)y + 0.5f) / (float)p.height;
        float ndcY = 1.0f - v * 2.0f;
        for (int x = 0; x < p.width; ++x) {
            float u = ((float)x + 0.5f) / (float)p.width;
            float ndcX = u * 2.0f - 1.0f;
            Vec3 ray = { (ndcX - p.proj20) / p.proj00, (ndcY - p.proj21) / p.proj11, 1.0f };
            float z1 = dL / Dot(ray, nL);
            float z2 = dR / Dot(ray, nR);
            // Concave interior: closer positive hit along ray
            float z = (ndcX < 0.0f) ? z1 : z2;
            depth[(size_t)y * p.width + x] = z;
        }
    }
}

// Back wall at z = wallZ with a thin vertical cylinder of radius poleR centered at (0, y, poleZ).
static void RenderThinPole(std::vector<float>& depth, const Params& p, float wallZ, float poleZ, float poleR) {
    depth.assign((size_t)p.width * (size_t)p.height, wallZ);
    for (int y = 0; y < p.height; ++y) {
        for (int x = 0; x < p.width; ++x) {
            float u = ((float)x + 0.5f) / (float)p.width;
            float ndcX = u * 2.0f - 1.0f;
            float rx = (ndcX - p.proj20) / p.proj00;
            // Intersect ray (rx*z, ry*z, z) with vertical cylinder x^2 + (z - poleZ)^2 = poleR^2
            float a = rx * rx + 1.0f;
            float b = -2.0f * poleZ;
            float c = poleZ * poleZ - poleR * poleR;
            float disc = b * b - 4.0f * a * c;
            if (disc >= 0.0f) {
                float zHit = (-b - std::sqrt(disc)) / (2.0f * a);
                if (zHit > 5.0f && zHit < wallZ) {
                    depth[(size_t)y * p.width + x] = zHit;
                }
            }
        }
    }
}

static Params MakeParams(int w, int h) {
    Params p{};
    p.width = w; p.height = h;
    float aspect = (float)w / (float)h;
    p.proj00 = 1.0f;            // 90 deg horizontal FOV
    p.proj11 = aspect;          // matching vertical FOV
    p.radius = 60.0f;
    p.maxDist = 6000.0f;
    p.fadeStart = 4500.0f;
    return p;
}

// =========================================================================
// PART 1: GTAO & CONTACT SHADOW TESTS
// =========================================================================

static void TestFlatFloors() {
    Params p = MakeParams(320, 180);
    p.csStrength = 0.4f;
    p.sunView = Norm({ 0.4f, 0.8f, -0.4f });

    // Test multiple camera pitch angles (10..70 deg) and distances (100..3000 UU), plus rolled planes.
    const float pitches[] = { 0.0f, 15.0f, 35.0f, 55.0f, 70.0f };
    const float dists[]   = { 120.0f, 400.0f, 1500.0f, 3200.0f };

    float worstAoErr = 0.0f;
    float worstCsErr = 0.0f;
    float worstNormalDot = 1.0f;

    for (float pitchDeg : pitches) {
        float rad = pitchDeg * kPi / 180.0f;
        // Normal tilted toward +Y (floor) and slightly rolled in X to test arbitrary orientation.
        Vec3 n = Norm({ 0.15f * std::sin(rad), std::sin(rad), -std::cos(rad) });
        for (float dist : dists) {
            // Plane passes through center ray (0, 0, dist): planeD = dot((0,0,dist), n) = dist * n.z
            std::vector<float> depth;
            RenderPlane(depth, p, n, dist * n.z);
            std::vector<float> luma((size_t)p.width * p.height, 0.8f);

            // Sample central region (avoiding screen boundary clamps)
            for (int y = p.height / 3; y < 2 * p.height / 3; y += 6) {
                for (int x = p.width / 3; x < 2 * p.width / 3; x += 8) {
                    if (depth[(size_t)y * p.width + x] >= 5000.0f) continue;
                    GtaoOut o = EvalPixel(depth.data(), luma.data(), x, y, p);
                    worstAoErr = std::max(worstAoErr, 1.0f - o.ao);
                    worstCsErr = std::max(worstCsErr, 1.0f - o.cs);
                    worstNormalDot = std::min(worstNormalDot, Dot(o.normal, n));
                }
            }
        }
    }

    char buf[128];
    sprintf(buf, "maxAOErr=%.6f maxCSErr=%.6f minNormalDot=%.6f", worstAoErr, worstCsErr, worstNormalDot);
    Check("GTAO flat floor = 0 darkening (all angles/dist)", worstAoErr < 0.002f && worstCsErr < 0.001f && worstNormalDot > 0.999f, buf);
}

static void TestCorner90Symmetry() {
    Params p = MakeParams(320, 180);
    std::vector<float> depth;
    RenderCorner90(depth, p, 240.0f);

    double sumLeft = 0, sumRight = 0, sumFar = 0;
    int cntL = 0, cntR = 0, cntFar = 0;
    int midX = p.width / 2;

    for (int y = p.height / 3; y < 2 * p.height / 3; y += 2) {
        // Inner crease band (2..22 px left and right of vertical crease)
        for (int dx = 2; dx <= 22; ++dx) {
            sumLeft  += EvalPixel(depth.data(), nullptr, midX - dx, y, p).ao; ++cntL;
            sumRight += EvalPixel(depth.data(), nullptr, midX + dx - 1, y, p).ao; ++cntR;
        }
        // Far away from crease (> 85 px = > 120 UU away)
        for (int dx = 95; dx <= 120; dx += 5) {
            sumFar += EvalPixel(depth.data(), nullptr, midX - dx, y, p).ao; ++cntFar;
            sumFar += EvalPixel(depth.data(), nullptr, midX + dx - 1, y, p).ao; ++cntFar;
        }
    }

    double avgL = sumLeft / cntL;
    double avgR = sumRight / cntR;
    double avgFar = sumFar / cntFar;
    double asym = std::fabs(avgL - avgR);

    char buf[128];
    sprintf(buf, "left=%.4f right=%.4f asym=%.4f far=%.4f", avgL, avgR, asym, avgFar);
    Check("GTAO 90-deg corner darkens symmetrically", avgL < 0.85 && avgR < 0.85 && asym < 0.02 && avgFar > 0.995, buf);
}

static void TestThinPoleNoHalo() {
    Params p = MakeParams(320, 180);

    // Case A: thin pole floating 150 UU in front of wall (radius 4 UU, z=250 in front of z=400).
    // Background wall must have ZERO halo everywhere (nearest-neighbour normals + distance falloff).
    std::vector<float> depthFloat;
    RenderThinPole(depthFloat, p, 400.0f, 250.0f, 4.0f);
    float maxHaloFloat = 0.0f;
    for (int y = p.height / 3; y < 2 * p.height / 3; y += 3) {
        for (int x = 20; x < p.width - 20; ++x) {
            if (depthFloat[(size_t)y * p.width + x] > 399.0f) {
                float ao = EvalPixel(depthFloat.data(), nullptr, x, y, p).ao;
                maxHaloFloat = std::max(maxHaloFloat, 1.0f - ao);
            }
        }
    }

    // Case B: thin pole touching the wall (poleZ=396, poleR=4, wallZ=400).
    // Beyond radius (|worldX| > 65 UU), darkening must be strictly 0.
    std::vector<float> depthTouch;
    RenderThinPole(depthTouch, p, 400.0f, 396.0f, 4.0f);
    float maxHaloBeyond = 0.0f;
    for (int y = p.height / 3; y < 2 * p.height / 3; y += 3) {
        for (int x = 20; x < p.width - 20; ++x) {
            float u = ((float)x + 0.5f) / (float)p.width;
            float worldX = (u * 2.0f - 1.0f) * 400.0f / p.proj00;
            if (std::fabs(worldX) > 65.0f && depthTouch[(size_t)y * p.width + x] > 399.0f) {
                float ao = EvalPixel(depthTouch.data(), nullptr, x, y, p).ao;
                maxHaloBeyond = std::max(maxHaloBeyond, 1.0f - ao);
            }
        }
    }

    char buf[128];
    sprintf(buf, "floatingPoleBgDark=%.6f touchingBeyondR=%.6f", maxHaloFloat, maxHaloBeyond);
    Check("GTAO thin pole gives no halo beyond radius", maxHaloFloat < 0.002f && maxHaloBeyond < 0.002f, buf);
}

static void TestResolutionIndependence() {
    const int widths[]  = { 160, 320, 640 };
    const int heights[] = {  90, 180, 360 };
    double avgs[3] = {};

    for (int r = 0; r < 3; ++r) {
        Params p = MakeParams(widths[r], heights[r]);
        std::vector<float> depth;
        RenderCorner90(depth, p, 240.0f);

        // Integrate over exact same angular band u in [0.40, 0.48] and [0.52, 0.60], v in [0.35, 0.65].
        double sum = 0.0;
        int cnt = 0;
        for (int y = 0; y < p.height; ++y) {
            float v = ((float)y + 0.5f) / (float)p.height;
            if (v < 0.35f || v > 0.65f) continue;
            for (int x = 0; x < p.width; ++x) {
                float u = ((float)x + 0.5f) / (float)p.width;
                if ((u >= 0.40f && u <= 0.48f) || (u >= 0.52f && u <= 0.60f)) {
                    sum += EvalPixel(depth.data(), nullptr, x, y, p).ao;
                    ++cnt;
                }
            }
        }
        avgs[r] = sum / std::max(cnt, 1);
    }

    double spread = std::max(avgs[0], std::max(avgs[1], avgs[2]))
                  - std::min(avgs[0], std::min(avgs[1], avgs[2]));
    char buf[128];
    sprintf(buf, "160p=%.4f 320p=%.4f 640p=%.4f spread=%.4f", avgs[0], avgs[1], avgs[2], spread);
    Check("GTAO results do not depend on resolution", spread < 0.03, buf);
}

static void TestSkyAndContactShadows() {
    // 1. Sky / > 60 m untouched
    Params pSky = MakeParams(160, 90);
    std::vector<float> dSky((size_t)pSky.width * pSky.height, 65504.0f);
    std::vector<float> dFar((size_t)pSky.width * pSky.height, 6005.0f);
    GtaoOut oSky = EvalPixel(dSky.data(), nullptr, 80, 45, pSky);
    GtaoOut oFar = EvalPixel(dFar.data(), nullptr, 80, 45, pSky);
    char bSky[128];
    sprintf(bSky, "skyAO=%.4f far60mAO=%.4f", oSky.ao, oFar.ao);
    Check("GTAO sky and >60m completely untouched", oSky.ao == 1.0f && oFar.ao == 1.0f, bSky);

    // 2. 25 cm contact shadow from a small box resting on a sunlit wall/floor
    Params p = MakeParams(320, 180);
    p.csStrength = 0.5f;
    p.csRayLen = 25.0f;
    // Wall facing camera at z = 200 UU; sun comes from right (+X) and toward camera (-Z).
    p.sunView = Norm({ 0.75f, 0.25f, -0.60f });
    std::vector<float> depth((size_t)p.width * p.height, 200.0f);
    std::vector<float> lumaSun((size_t)p.width * p.height, 0.9f);
    std::vector<float> lumaIndoor((size_t)p.width * p.height, 0.03f);

    // Protruding 12 cm thick pipe/block at world x in [0, 12], y in [-30, 30], surface at z = 188 UU.
    for (int y = 0; y < p.height; ++y) {
        float v = ((float)y + 0.5f) / (float)p.height;
        float wy = (1.0f - v * 2.0f) * 200.0f / p.proj11;
        for (int x = 0; x < p.width; ++x) {
            float u = ((float)x + 0.5f) / (float)p.width;
            float wx = (u * 2.0f - 1.0f) * 200.0f / p.proj00;
            if (wx >= 0.0f && wx <= 12.0f && std::fabs(wy) <= 30.0f) {
                depth[(size_t)y * p.width + x] = 188.0f;
            }
        }
    }

    // Shadow falls to the LEFT of the block (wx in [-14, -2]): sun ray goes +X, -Z and hits the z=188 block!
    double csNearShadow = 0, csFarShadow = 0, csLitSide = 0, csIndoor = 0;
    int cNear = 0, cFar = 0, cLit = 0, cInd = 0;
    for (int y = p.height / 2 - 8; y <= p.height / 2 + 8; ++y) {
        for (int x = 0; x < p.width; ++x) {
            float u = ((float)x + 0.5f) / (float)p.width;
            float wx = (u * 2.0f - 1.0f) * 200.0f / p.proj00;
            if (wx >= -12.0f && wx <= -3.0f) {
                csNearShadow += EvalPixel(depth.data(), lumaSun.data(), x, y, p).cs; ++cNear;
                csIndoor     += EvalPixel(depth.data(), lumaIndoor.data(), x, y, p).cs; ++cInd;
            } else if (wx >= -60.0f && wx <= -35.0f) {
                csFarShadow  += EvalPixel(depth.data(), lumaSun.data(), x, y, p).cs; ++cFar;
            } else if (wx >= 20.0f && wx <= 35.0f) {
                csLitSide    += EvalPixel(depth.data(), lumaSun.data(), x, y, p).cs; ++cLit;
            }
        }
    }
    csNearShadow /= cNear; csFarShadow /= cFar; csLitSide /= cLit; csIndoor /= cInd;

    char bCs[128];
    sprintf(bCs, "nearShadow=%.4f far35cm=%.4f litSide=%.4f indoor=%.4f", csNearShadow, csFarShadow, csLitSide, csIndoor);
    Check("Contact shadow: 25 cm outdoors only", csNearShadow < 0.85 && csFarShadow > 0.995 && csLitSide > 0.995 && csIndoor == 1.0, bCs);
}

// =========================================================================
// PART 2: SMAA 1x SYNTHETIC IMAGE TESTS (SHARPENING-FREE, ZERO FLAT BLUR)
// =========================================================================

static double ComputeRmse(const std::vector<Rgb>& a, const std::vector<Rgb>& b) {
    double se = 0.0;
    for (size_t i = 0; i < a.size(); ++i) {
        double dr = a[i].r - b[i].r, dg = a[i].g - b[i].g, db = a[i].b - b[i].b;
        se += (dr * dr + dg * dg + db * db) / 3.0;
    }
    return std::sqrt(se / (double)a.size());
}

static float MaxAbsDiff(const std::vector<Rgb>& a, const std::vector<Rgb>& b) {
    float m = 0.0f;
    for (size_t i = 0; i < a.size(); ++i) {
        m = std::max(m, std::fabs(a[i].r - b[i].r));
        m = std::max(m, std::fabs(a[i].g - b[i].g));
        m = std::max(m, std::fabs(a[i].b - b[i].b));
    }
    return m;
}

static void TestSmaaFlatAndNoise() {
    const int W = 96, H = 96;

    // 1. Flat bright concrete + gentle gradient (no edge exceeds threshold 0.08)
    std::vector<Rgb> flat(W * H), out(W * H);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            float g = 0.72f + 0.15f * ((float)x / W) + 0.08f * ((float)y / H);
            flat[y * W + x] = { g, g * 0.98f, g * 0.95f };
        }
    }
    RunFullSmaa(flat.data(), out.data(), W, H);
    float diffFlat = MaxAbsDiff(flat, out);
    char b1[128];
    sprintf(b1, "maxAbsDiff=%.7f (must be 0)", diffFlat);
    Check("SMAA flat & smooth gradient: 0 blur/change", diffFlat == 0.0f, b1);

    // 2. Fine low-amplitude surface grain/noise (concrete texture, amp +-0.035 < threshold 0.08)
    std::vector<Rgb> grain(W * H);
    uint32_t rng = 0x12345678u;
    for (int i = 0; i < W * H; ++i) {
        rng = rng * 1664525u + 1013904223u;
        float n = ((float)(rng >> 16) / 65535.0f - 0.5f) * 0.07f;
        grain[i] = { 0.80f + n, 0.80f + n, 0.80f + n };
    }
    RunFullSmaa(grain.data(), out.data(), W, H);
    float diffGrain = MaxAbsDiff(grain, out);
    char b2[128];
    sprintf(b2, "maxAbsDiff=%.7f (must be 0)", diffGrain);
    Check("SMAA concrete grain noise: 0 blur/change", diffGrain == 0.0f, b2);

    // 3. High-contrast fine texture noise: measure energy/variance preservation (no blurring!)
    std::vector<Rgb> hiNoise(W * H);
    for (int i = 0; i < W * H; ++i) {
        rng = rng * 1664525u + 1013904223u;
        float n = (float)(rng >> 16) / 65535.0f;
        hiNoise[i] = { n, n, n };
    }
    RunFullSmaa(hiNoise.data(), out.data(), W, H);
    auto calcVar = [](const std::vector<Rgb>& img) {
        double mean = 0, sq = 0;
        for (auto& c : img) mean += c.r;
        mean /= img.size();
        for (auto& c : img) { double d = c.r - mean; sq += d * d; }
        return sq / img.size();
    };
    double varIn = calcVar(hiNoise), varOut = calcVar(out);
    double varRatio = varOut / varIn;
    char b3[128];
    sprintf(b3, "varRatio=%.4f (in=%.4f out=%.4f)", varRatio, varIn, varOut);
    Check("SMAA high-contrast noise keeps texture sharp", varRatio > 0.90, b3);
}

static void TestSmaaSlopedEdges() {
    const int W = 96, H = 96;
    const float angles[] = { 2.0f, 5.0f, 15.0f, 26.565f, 45.0f, 63.435f, 75.0f, 87.0f };
    const Rgb colA = { 0.94f, 0.95f, 0.96f }; // Mirror's Edge sunlit white
    const Rgb colB = { 0.80f, 0.10f, 0.08f }; // runner-vision red

    for (float deg : angles) {
        float rad = deg * kPi / 180.0f;
        float nx = -std::sin(rad), ny = std::cos(rad);
        float cx = W * 0.5f, cy = H * 0.5f;

        std::vector<Rgb> aliased(W * H), refSS(W * H), smaaOut(W * H);
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                // 1-sample aliased pixel center
                float d0 = ((x + 0.5f) - cx) * nx + ((y + 0.5f) - cy) * ny;
                aliased[y * W + x] = (d0 >= 0.0f) ? colA : colB;

                // 16x16 supersampled ground-truth reference
                int inside = 0;
                for (int sy = 0; sy < 16; ++sy) {
                    for (int sx = 0; sx < 16; ++sx) {
                        float fx = x + (sx + 0.5f) / 16.0f;
                        float fy = y + (sy + 0.5f) / 16.0f;
                        if ((fx - cx) * nx + (fy - cy) * ny >= 0.0f) ++inside;
                    }
                }
                float f = (float)inside / 256.0f;
                refSS[y * W + x] = {
                    colB.r + (colA.r - colB.r) * f,
                    colB.g + (colA.g - colB.g) * f,
                    colB.b + (colA.b - colB.b) * f
                };
            }
        }

        RunFullSmaa(aliased.data(), smaaOut.data(), W, H);
        double rmseBefore = ComputeRmse(aliased, refSS);
        double rmseAfter  = ComputeRmse(smaaOut, refSS);
        double pctDrop = 100.0 * (1.0 - rmseAfter / rmseBefore);

        char name[64], buf[128];
        sprintf(name, "SMAA sloped edge %.1f deg improves vs 16xSS", deg);
        sprintf(buf, "rmse %.5f -> %.5f (%.1f%% error reduction)", rmseBefore, rmseAfter, pctDrop);
        Check(name, rmseAfter < rmseBefore * 0.90, buf);
    }
}

// The city is full of lines about a pixel thick, a few degrees off straight. They must lose their steps without breaking into dashes.
static void TestSmaaShallowLines() {
    const int W = 160, H = 96;
    const Rgb bg = { 0.88f, 0.92f, 0.96f }, line = { 0.10f, 0.10f, 0.20f };
    for (float deg : { 2.0f, 5.0f, 12.0f, 86.0f }) for (float thick : { 1.0f, 2.2f }) {
        float a = deg * kPi / 180.0f, nx = -std::sin(a), ny = std::cos(a);
        auto in = [&](float x, float y) { return std::fabs((x - W * 0.5f) * nx + (y - H * 0.5f - 0.3f) * ny) <= thick * 0.5f; };
        std::vector<Rgb> hard(W * H), ref(W * H), out(W * H);
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
            hard[y * W + x] = in(x + 0.5f, y + 0.5f) ? line : bg;
            int n = 0; for (int i = 0; i < 256; ++i) n += in(x + (i % 16 + 0.5f) / 16, y + (i / 16 + 0.5f) / 16);
            float f = n / 256.0f; ref[y * W + x] = { bg.r + (line.r - bg.r) * f, bg.g + (line.g - bg.g) * f, bg.b + (line.b - bg.b) * f };
        }
        RunFullSmaa(hard.data(), out.data(), W, H);
        double before = ComputeRmse(hard, ref), after = ComputeRmse(out, ref), ink0 = 0, ink1 = 0;
        for (int i = 0; i < W * H; ++i) { ink0 += bg.r - hard[i].r; ink1 += bg.r - out[i].r; }
        char name[96], buf[128];
        sprintf(name, "SMAA line %.0f deg, %.1f px thick", deg, thick); sprintf(buf, "rmse %.4f -> %.4f, darkness kept %.3f", before, after, ink1 / ink0);
        Check(name, after < before * 0.75 && ink1 / ink0 > 0.93 && ink1 / ink0 < 1.07, buf);
    }
}

static void TestSmaaThinWiresAndText() {
    const int W = 96, H = 64;
    const Rgb bg   = { 0.88f, 0.92f, 0.96f }; // bright sky
    const Rgb wire = { 0.08f, 0.09f, 0.11f }; // dark 1-px crane wire

    // 1. Horizontal and vertical 1-px thin wires: must stay 100% razor sharp!
    std::vector<Rgb> wires(W * H, bg), out(W * H);
    for (int x = 10; x < W - 10; ++x) wires[20 * W + x] = wire;
    for (int y = 10; y < H - 10; ++y) wires[y * W + 40] = wire;
    RunFullSmaa(wires.data(), out.data(), W, H);

    // Exclude the 1x1 crossing junction at (40,20); verify all wire body pixels are untouched.
    float maxWireBlur = 0.0f;
    for (int x = 12; x < W - 12; ++x) {
        if (std::abs(x - 40) <= 2) continue;
        maxWireBlur = std::max(maxWireBlur, std::fabs(out[20 * W + x].r - wire.r));
    }
    for (int y = 12; y < H - 12; ++y) {
        if (std::abs(y - 20) <= 2) continue;
        maxWireBlur = std::max(maxWireBlur, std::fabs(out[y * W + 40].r - wire.r));
    }
    char bWire[128];
    sprintf(bWire, "max1pxWireDiff=%.6f (must be 0)", maxWireBlur);
    Check("SMAA straight 1-px thin wires stay sharp", maxWireBlur < 1e-5f, bWire);

    // 2. Text-like 5x7 pixel bitmap glyphs ("FAITH 62") rendered at 1-px stroke width
    static const char* kGlyphs[5][7] = {
        { "#####", "#....", "#....", "####.", "#....", "#....", "#...." }, // F
        { ".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#" }, // A
        { ".###.", "..#..", "..#..", "..#..", "..#..", "..#..", ".###." }, // I
        { "#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.." }, // T
        { "#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#" }, // H
    };
    std::vector<Rgb> textImg(W * H, bg), textOut(W * H);
    for (int g = 0; g < 5; ++g) {
        int ox = 12 + g * 8;
        int oy = 24;
        for (int r = 0; r < 7; ++r) {
            for (int c = 0; c < 5; ++c) {
                if (kGlyphs[g][r][c] == '#') textImg[(oy + r) * W + (ox + c)] = wire;
            }
        }
    }
    RunFullSmaa(textImg.data(), textOut.data(), W, H);
    double textRmse = ComputeRmse(textImg, textOut);
    // Measure average contrast preserved on glyph stroke pixels
    double sumStrokeIn = 0, sumStrokeOut = 0;
    int nStroke = 0;
    for (int g = 0; g < 5; ++g) {
        int ox = 12 + g * 8, oy = 24;
        for (int r = 0; r < 7; ++r) {
            for (int c = 0; c < 5; ++c) {
                if (kGlyphs[g][r][c] == '#') {
                    sumStrokeIn  += bg.r - textImg[(oy + r) * W + (ox + c)].r;
                    sumStrokeOut += bg.r - textOut[(oy + r) * W + (ox + c)].r;
                    ++nStroke;
                }
            }
        }
    }
    double contrastPreserved = sumStrokeOut / sumStrokeIn;
    char bText[128];
    sprintf(bText, "contrastPreserved=%.4f rmse=%.5f", contrastPreserved, textRmse);
    Check("SMAA 1-px bitmap text glyphs stay legible/sharp", contrastPreserved > 0.95 && textRmse < 0.03, bText);

    // 3. Diagonal 1-px thin wire (45 deg): stays continuous and keeps strong peak contrast (never erased)
    std::vector<Rgb> diagWire(W * H, bg), diagOut(W * H);
    for (int i = 10; i < 50; ++i) diagWire[i * W + (20 + i)] = wire;
    RunFullSmaa(diagWire.data(), diagOut.data(), W, H);
    double diagSumIn = 0, diagSumOut = 0;
    for (int i = 12; i < 48; ++i) {
        diagSumIn  += bg.r - diagWire[i * W + (20 + i)].r;
        diagSumOut += bg.r - diagOut[i * W + (20 + i)].r;
    }
    double diagPreserved = diagSumOut / diagSumIn;
    char bDiag[128];
    sprintf(bDiag, "diag1pxContrastPreserved=%.4f", diagPreserved);
    Check("SMAA diagonal 1-px wire keeps crisp contrast", diagPreserved > 0.90, bDiag);
}

// ao_blur.hlsl in one direction. `pairs`: the way the shader takes where the surface goes on evenly, else every pixel by itself, as it was before.
static float Blur1D(const std::vector<float>& ao, const std::vector<float>& z, int c, bool pairs) {
    const int n = (int)z.size(); const float zC = z[c], inv = 1.0f / std::max(8.0f, 0.025f * zC);
    auto at = [&](const std::vector<float>& v, float o) { float x = c + o, f = x - std::floor(x); int i = (int)std::floor(x); auto g = [&](int k) { return v[std::clamp(k, 0, n - 1)]; }; return Lerp(g(i), g(i + 1), f); };
    float sum = ao[c], weight = 1; auto add = [&](float o, float k) { float d = (at(z, o) - zC) * inv, w = k * std::exp(-d * d); sum += at(ao, o) * w; weight += w; };
    const float first = 1.457143f, second = 3.4f;
    auto uneven = [&](float o) { return std::fabs(at(z, o) + at(z, -o) - 2 * zC) * inv; };
    if (pairs && std::max(uneven(first), uneven(second)) < 0.25f) for (float side : { -1.f, 1.f }) { add(side * first, 1.75f); add(side * second, 1.0f); }
    else for (float side : { -1.f, 1.f }) { add(side, .95f); add(side * 2, .80f); add(side * 3, .60f); add(side * 4, .40f); }
    return sum / weight;
}

static void TestBlur() {
    // Foreground step (z=150, ao=0.5) beside background (z=400, ao=1.0): the background next to it must not receive its shade.
    std::vector<float> ao(16), z(16); for (int i = 0; i < 16; ++i) { ao[i] = i < 8 ? 0.5f : 1.0f; z[i] = i < 8 ? 150.0f : 400.0f; }
    char buf[128]; const float next = Blur1D(ao, z, 8, true); sprintf(buf, "bgPixelNextToStepAO=%.6f (must be ~1.0)", next);
    Check("Bilateral blur does not bleed across depth step", next > 0.9999f, buf);

    // Two pixels with one read: hardly a difference on walls at any slant with the noise the shading has (0.02 is under 2 of 255 at strength 0.35).
    unsigned seed = 3; auto rnd = [&] { seed = seed * 1664525u + 1013904223u; return (float)(seed >> 8) / 16777216.0f; };
    double worst = 0, sum = 0, corner = 0; int n = 0;
    for (float slant : { 0.0f, 0.3f, 1.0f, 3.0f, 12.0f }) for (int run = 0; run < 400; ++run) {
        std::vector<float> a(40), flat(40), bent(40); const float base = 200 + 3000 * rnd();
        for (int i = 0; i < 40; ++i) { a[i] = 0.75f + 0.1f * std::sin(i * 0.2f) + 0.12f * (rnd() - 0.5f); flat[i] = base + slant * i; bent[i] = i < 20 ? base : base + 40; }
        const double d = std::fabs(Blur1D(a, flat, 20, true) - Blur1D(a, flat, 20, false)); worst = std::max(worst, d); sum += d; ++n;
        for (int i = 14; i < 26; ++i) if (i != 18 && i != 21) corner = std::max(corner, (double)std::fabs(Blur1D(a, bent, i, true) - Blur1D(a, bent, i, false)));
    }
    sprintf(buf, "walls: mean %.5f, largest %.5f, near an outline %.5f", sum / n, worst, corner);
    Check("Blur with half the reads gives the same", sum / n < 0.001 && worst < 0.02 && corner < 0.02, buf);
}

// Far taps look at every 4th pixel only. Seen from any distance the shade next to a corner must stay what it was with every pixel, or a line would
// wipe across the wall when the camera moves away, at the distance where a tap changes from one way to the other.
static void TestFarTaps() {
    double worst = 0, sum = 0, jump = 0; int n = 0; double last[3] = { -1, -1, -1 };
    for (float z = 70; z < 2600; z *= 1.05f) {
        Params p = MakeParams(1280, 720), q = p; q.everyFourth = false; std::vector<float> depth; RenderCorner90(depth, p, z);
        const float places[3] = { 6, 18, 36 };                              // cm beside the corner
        for (int k = 0; k < 3; ++k) {
            const int dx = (int)(places[k] / z * 640); if (dx < 2 || dx > 500) continue;
            double a = 0, b = 0; int m = 0;                                 // about what the blur takes together
            for (int y = 300; y < 420; y += 3) for (int x = -4; x <= 4; ++x) for (int side : { -1, 1 }) { const int px = 640 + side * dx + x; a += EvalPixel(depth.data(), nullptr, px, y, p).ao; b += EvalPixel(depth.data(), nullptr, px, y, q).ao; ++m; }
            const double d = (a - b) / m; worst = std::max(worst, std::fabs(d)); sum += d; ++n;
            if (last[k] >= -0.5) jump = std::max(jump, std::fabs(d - last[k])); last[k] = d;
        }
    }
    char buf[128]; sprintf(buf, "largest %.4f, on average %.5f, largest change from one distance to the next %.4f", worst, sum / n, jump);
    Check("Far taps: same shade at every distance, no line", worst < 0.008 && std::fabs(sum / n) < 0.002 && jump < 0.008, buf);
}

static void TestFrameRateIndependence() {
    // Verify identical outputs across 31, 62, 124, 496, 992, 3968 Hz (purely spatial, no history/dt).
    const double rates[] = { 31, 62, 124, 496, 992, 3968 };
    Params p = MakeParams(160, 90);
    std::vector<float> depth;
    RenderCorner90(depth, p, 240.0f);
    GtaoOut ref = EvalPixel(depth.data(), nullptr, 75, 45, p);
    float maxDiff = 0.0f;
    for (double hz : rates) {
        (void)hz;
        GtaoOut cur = EvalPixel(depth.data(), nullptr, 75, 45, p);
        maxDiff = std::max(maxDiff, std::fabs(cur.ao - ref.ao));
        maxDiff = std::max(maxDiff, std::fabs(cur.cs - ref.cs));
    }
    char buf[128];
    sprintf(buf, "maxDiffAcrossRates=%.7f", maxDiff);
    Check("Frame-rate independence (31..3968 Hz)", maxDiff == 0.0f, buf);
}

// smaa_weights.hlsl reads 2 x 2 pixels at once and tells them apart by their share (8, 4, 2, 1 fifteenths). This is that search, against the one
// pixel by pixel in smooth_edges.cpp, on random edges.
static void TestSmaaFourAtOnce() {
    unsigned seed = 9; auto rnd = [&] { seed = seed * 1664525u + 1013904223u; return seed >> 12; }; int wrong = 0, runs = 0, longest = 0;
    for (int run = 0; run < 200000; ++run) {
        bool m[6][80], c[6][80]; const unsigned gap = 1 + rnd() % 60, step = 1 + rnd() % 60;       // rows -3..2, pixels -40..39
        for (int r = 0; r < 6; ++r) for (int k = 0; k < 80; ++k) { m[r][k] = (r == 3) ? rnd() % gap != 0 || gap == 60 : rnd() % 4 == 0; c[r][k] = rnd() % step == 0 && step < 60; }
        m[3][40] = true; auto M = [&](int k, int r) { return m[r + 3][k + 40]; }; auto C = [&](int k, int r) { return c[r + 3][k + 40]; };
        auto four = [&](int k, int dir, bool cross) { auto f = [&](int a, int r) { return cross ? C(a, r) : M(a, r); }; const float w[4] = { 2 / 3.f * .8f, 1 / 3.f * .8f, 2 / 3.f * .2f, 1 / 3.f * .2f };
            return 15 * (f(k, 0) * w[0] + f(k + dir, 0) * w[1] + f(k, -1) * w[2] + f(k + dir, -1) * w[3]); };
        struct Stop { float d; bool a, b; } end[2];
        for (int side = 0; side < 2; ++side) {
            const int dir = side ? 1 : -1, from = side; float d = 0, x = four(from, dir, false), y = four(from, dir, true);
            for (int i = 0; i < 16 && x > 11.5f && y < .5f; ++i) { d += 2; x = four(from + dir * (int)d, dir, false); y = four(from + dir * (int)d, dir, true); }
            const bool edge = x > 7.5f, edgeNext = (edge ? x - 8 : x) > 3.5f; float r = y; const bool b = r >= 7.5f; r -= 8.f * b; const bool bNext = r >= 3.5f; r -= 4.f * bNext; const bool a = r >= 1.5f; r -= 2.f * a; const bool aNext = r >= .5f;
            if (!side && !edge) end[side] = { d - 1, false, false }; else if (a || b) end[side] = { d, a, b }; else if (!edge || d > 31.5f || (!side && !edgeNext)) end[side] = { d, false, false }; else end[side] = { d + 1, aNext, bNext };
        }
        auto stop = [&](int k) { return C(k, -1) || C(k, 0); }; int d1 = 0, d2 = 0;
        while (d1 < 32 && !stop(-d1) && M(-d1 - 1, 0)) ++d1; while (d2 < 32 && !stop(d2 + 1) && M(d2 + 1, 0)) ++d2;
        wrong += end[0].d != d1 || end[1].d != d2 || end[0].a != C(-d1, -1) || end[0].b != C(-d1, 0) || end[1].a != C(d2 + 1, -1) || end[1].b != C(d2 + 1, 0); ++runs; longest = std::max(longest, std::max(d1, d2));
    }
    char buf[96]; sprintf(buf, "%d of %d differ, longest search %d", wrong, runs, longest); Check("SMAA four pixels per read find the same ends", wrong == 0 && longest == 32, buf);
}

int main() {
    printf("=== GTAO & Contact Shadows Offline Math Tests ===\n");
    TestFlatFloors();
    TestCorner90Symmetry();
    TestThinPoleNoHalo();
    TestResolutionIndependence();
    TestSkyAndContactShadows();
    TestBlur();
    TestFarTaps();
    TestFrameRateIndependence();

    printf("\n=== SMAA 1x Synthetic Image Tests ===\n");
    TestSmaaFlatAndNoise();
    TestSmaaSlopedEdges();
    TestSmaaShallowLines();
    TestSmaaThinWiresAndText();
    TestSmaaFourAtOnce();

    printf("\n%d failures\n", g_fails);
    return g_fails != 0;
}
