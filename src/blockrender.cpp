// ============================================================================
//  blockrender.cpp — 按 Phigros 4.x 解包材质/Shader 复刻噪域渲染
//  逐 pass 对应 phigros-noise-field（社区逆向）：
//    BlockCompose pass0（1/8 屏位移场 + 对称差）→ EdgeMask（2x 3x3 膨胀 - compose）
//    → DisabledBlock 预告/失效层（淡红 + 星屑）
//    → ActiveBlock（位移场、6px 马赛克 _SceneColor、PointNoise 星屑 HSV、填充/描边/白扫光）
//  贴图为 APK 解包的原始纹理（skins\noise\*.bin），坐标一律 GLSL uv（v 向上）。
// ============================================================================
#include "blockrender.h"
#include "common.h"
#include "eval.h"
#include <cmath>
#include <cstring>
#include <cstdio>
#include <algorithm>
#include <thread>

namespace {

static const int LOW_SCALE = 8;          // 块 RT = 1/8 屏（官方 BlockRender.Start）
static const int SCENE_SCALE = 6;        // _SceneColor = Screen/6
static const float TIME_X_SCALE = 1.0f / 20.0f;   // Unity _Time.x = t/20

static std::vector<float> gBN;   // BlockNoise1（_DisplaceMap），运行时在堆上分配
static std::vector<float> gPN;   // PointNoise（_SparkMap）
static std::vector<float> gFD;   // FD_Noise_00000（_NoiseMap，当前管线未用）
static bool gTexTried = false;
static bool gTexOk = false;

static bool ReadRawBin(const std::wstring& path, unsigned char* dst, size_t n) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    size_t got = fread(dst, 1, n, f);
    fclose(f);
    return got == n;
}

static bool LoadNoiseTex() {
    if (gTexTried) return gTexOk;
    gTexTried = true;
    std::wstring dir = ExeDir() + L"\\skins\\noise\\";
    gBN.resize(256 * 256);
    gFD.resize(256 * 256);
    gPN.resize(128 * 128);
    std::vector<unsigned char> tmp;
    tmp.resize(256 * 256);
    if (!ReadRawBin(dir + L"BlockNoise1.bin", tmp.data(), tmp.size())) return false;
    for (int i = 0; i < 256 * 256; i++) gBN[i] = tmp[(size_t)i] / 255.0f;
    if (!ReadRawBin(dir + L"FD_Noise_00000.bin", tmp.data(), tmp.size())) return false;
    for (int i = 0; i < 256 * 256; i++) gFD[i] = tmp[(size_t)i] / 255.0f;
    if (!ReadRawBin(dir + L"PointNoise.bin", tmp.data(), 128 * 128)) return false;
    for (int i = 0; i < 128 * 128; i++) gPN[i] = tmp[(size_t)i] / 255.0f;
    tmp.resize(32 * 32);
    if (!ReadRawBin(dir + L"Block.bin", tmp.data(), tmp.size())) return false;
    gTexOk = true;
    return true;
}

static inline float Clamp01(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }
static inline float MirrorCoord(float x) {
    float m = x - 2.0f * floorf(x * 0.5f);
    return m > 1.0f ? 2.0f - m : m;
}

// 最近邻采样，u/v 为 GLSL uv（v 向上）
static inline float SampleMirrorV(const float* tex, int size, float u, float v) {
    float mu = MirrorCoord(u), mv = MirrorCoord(v);
    int x = (int)floorf(mu * (float)size);
    int y = (int)floorf((1.0f - mv) * (float)size);
    if (x < 0) x = 0; if (x >= size) x = size - 1;
    if (y < 0) y = 0; if (y >= size) y = size - 1;
    return tex[(size_t)y * size + x];
}
static inline float SampleRepeatV(const float* tex, int size, float u, float v) {
    float fu = u - floorf(u);
    float fv = (1.0f - v) - floorf(1.0f - v);
    int x = (int)floorf(fu * (float)size);
    int y = (int)floorf(fv * (float)size);
    if (x < 0) x = 0; if (x >= size) x = size - 1;
    if (y < 0) y = 0; if (y >= size) y = size - 1;
    return tex[(size_t)y * size + x];
}

struct P2 { float x, y; };
static inline bool PointInQuad(float px, float py, const P2 q[4]) {
    int sign = 0;
    for (int i = 0; i < 4; i++) {
        const P2& a = q[i];
        const P2& b = q[(i + 1) & 3];
        float cr = (b.x - a.x) * (py - a.y) - (b.y - a.y) * (px - a.x);
        int s = cr > 0 ? 1 : (cr < 0 ? -1 : 0);
        if (s != 0) {
            if (sign == 0) sign = s;
            else if (sign != s) return false;
        }
    }
    return true;
}

static inline void RgbToHsv(float r, float g, float b, float* h, float* s, float* v) {
    float mx = std::max(r, std::max(g, b));
    float mn = std::min(r, std::min(g, b));
    float d = mx - mn;
    const float e = 1.0e-10f;
    float rc = d > e ? (mx - r) / (d + e) : 0.0f;
    float gc = d > e ? (mx - g) / (d + e) : 0.0f;
    float bc = d > e ? (mx - b) / (d + e) : 0.0f;
    float hue;
    if (mx == r) hue = bc - gc;
    else if (mx == g) hue = 2.0f + rc - bc;
    else hue = 4.0f + gc - rc;
    hue /= 6.0f;
    hue -= floorf(hue);
    *h = hue;
    *s = mx > e ? d / (mx + e) : 0.0f;
    *v = mx;
}
// 官方 hsv2rgb 变体：返回未乘 v 的 rgb_h（调用方再乘 v）
static inline void HsvHueToRgb(float h, float s, float* r, float* g, float* b) {
    float hs[3] = { h + 1.0f, h + 0.666666687f, h + 0.333333343f };
    float* out[3] = { r, g, b };
    for (int i = 0; i < 3; i++) {
        float t = hs[i] - floorf(hs[i]);
        t = fabsf(t * 6.0f - 3.0f) - 1.0f;
        t = Clamp01(t);
        *out[i] = (t - 1.0f) * s + 1.0f;
    }
}

// 采样 6px 马赛克 uv：floor(uv*S/B)*B + B*0.5，再除回 uv
static inline void SnapUV(float u, float v, int w, int h, float block, float* ou, float* ov) {
    if (block < 1.0f) block = 1.0f;
    float px = floorf(u * (float)w / block) * block + block * 0.5f;
    float py = floorf(v * (float)h / block) * block + block * 0.5f;
    *ou = px / (float)w;
    *ov = py / (float)h;
}

struct SceneTex {
    int w, h;
    std::vector<float> rgb;   // r,g,b float 0..1
};

} // namespace

static bool RenderBlockOverlayCore(const std::vector<BlockArea>& blocks, double sec, int w, int h,
                                   const unsigned char* bgBGRA, std::vector<unsigned char>& outPremulBGRA) {
    if (w <= 0 || h <= 0) return false;
    outPremulBGRA.assign((size_t)w * (size_t)h * 4, 0);
    if (blocks.empty()) return false;
    if (!LoadNoiseTex()) return false;

    const float t = (float)sec;
    const float aspect = (float)w / (float)h;
    int lw = (int)floor((double)w / (double)LOW_SCALE + 0.5);
    int lh = (int)floor((double)h / (double)LOW_SCALE + 0.5);
    if (lw < 8) lw = 8;
    if (lh < 8) lh = 8;

    // ---- 收集本帧各阶段的块四边形（官方 9 组 RT 语义）----
    enum { ST_APPEAR = 1, ST_READY = 2, ST_ENABLE = 3, ST_DISABLE = 4 };
    struct Quad { P2 p[4]; bool sub; int stage; };
    std::vector<Quad> qs;
    for (size_t bi = 0; bi < blocks.size(); bi++) {
        const BlockArea& b = blocks[bi];
        BlockEvalState bs = EvalBlockArea(b, sec, aspect);
        if (!bs.visible) continue;
        Quad q;
        q.sub = b.isSubtract;
        q.stage = bs.state;
        for (int k = 0; k < 4; k++) { q.p[k].x = (float)bs.x[k]; q.p[k].y = (float)bs.y[k]; }
        qs.push_back(q);
    }
    if (qs.empty()) return false;
    // 只处理可见四边形包围盒（留出位移场采样外扩余量），避免整屏逐像素空转
    int rx0 = w, rx1 = 0, ry0 = h, ry1 = 0;
    for (size_t qi = 0; qi < qs.size(); qi++) {
        for (int k = 0; k < 4; k++) {
            int xs = (int)floorf(qs[qi].p[k].x * (float)w);
            int ys = (int)floorf((1.0f - qs[qi].p[k].y) * (float)h);
            if (xs < rx0) rx0 = xs; if (xs > rx1) rx1 = xs;
            if (ys < ry0) ry0 = ys; if (ys > ry1) ry1 = ys;
        }
    }
    int marginX = (int)(w * 0.12f) + 8, marginY = (int)(h * 0.12f) + 8;
    rx0 -= marginX; rx1 += marginX; ry0 -= marginY; ry1 += marginY;
    if (rx0 < 0) rx0 = 0; if (ry0 < 0) ry0 = 0;
    if (rx1 > w - 1) rx1 = w - 1; if (ry1 > h - 1) ry1 = h - 1;
    if (rx0 > rx1 || ry0 > ry1) return false;

    const size_t lowN = (size_t)lw * (size_t)lh;
    std::vector<unsigned char> mNormal(lowN, 0), mSubtract(lowN, 0);
    std::vector<unsigned char> mDisN(lowN, 0), mDisS(lowN, 0);
    std::vector<unsigned char> mReadyN(lowN, 0), mReadyS(lowN, 0);
    std::vector<unsigned char> mAppearN(lowN, 0), mAppearS(lowN, 0);
    for (int y = 0; y < lh; y++) {
        float py = 1.0f - ((float)y + 0.5f) / (float)lh;
        for (int x = 0; x < lw; x++) {
            float px = ((float)x + 0.5f) / (float)lw;
            size_t idx = (size_t)y * (size_t)lw + (size_t)x;
            for (size_t qi = 0; qi < qs.size(); qi++) {
                const Quad& q = qs[qi];
                if (!PointInQuad(px, py, q.p)) continue;
                switch (q.stage) {
                    case ST_ENABLE:
                        if (q.sub) mSubtract[idx] = 1; else mNormal[idx] = 1;
                        break;
                    case ST_READY:
                        if (q.sub) mReadyS[idx] = 1; else mReadyN[idx] = 1;
                        break;
                    case ST_DISABLE:
                        if (q.sub) mDisS[idx] = 1; else mDisN[idx] = 1;
                        break;
                    case ST_APPEAR:
                    default:
                        if (q.sub) mAppearS[idx] = 1; else mAppearN[idx] = 1;
                        break;
                }
            }
        }
    }

    // ---- BlockCompose pass0：双 tap 位移场 + 对称差 |subtract - normal| ----
    std::vector<float> composeL(lowN, 0.0f);
    {
        const float dirx = 0.707106781f, diry = 0.707106781f;
        const float A = t * TIME_X_SCALE * 2.59f;
        const float stx = 2.13f, sty = 1.02f;
        for (int y = 0; y < lh; y++) {
            float v = 1.0f - ((float)y + 0.5f) / (float)lh;
            for (int x = 0; x < lw; x++) {
                float u = ((float)x + 0.5f) / (float)lw;
                float t1u = u * stx, t1v = v * sty;
                float dA = SampleMirrorV(gBN.data(), 256, t1u + dirx * A, t1v + diry * A);
                float dB = SampleMirrorV(gBN.data(), 256, t1u + 0.83f * (-diry) * A, t1v + 0.83f * dirx * A);
                float ea = dA - 0.5f, eb = dB - 0.5f;
                float parx = dirx * ea + (-diry) * eb;
                float pary = diry * ea + dirx * eb;
                float su = u + parx * 0.10f, sv = v + pary * 0.10f;
                int ix = (int)floorf(su * (float)lw);
                int iy = (int)floorf((1.0f - sv) * (float)lh);
                if (ix < 0) ix = 0; if (ix >= lw) ix = lw - 1;
                if (iy < 0) iy = 0; if (iy >= lh) iy = lh - 1;
                size_t ii = (size_t)iy * (size_t)lw + (size_t)ix;
                float n = mNormal[ii] ? 1.0f : 0.0f;
                float s = mSubtract[ii] ? 1.0f : 0.0f;
                composeL[(size_t)y * (size_t)lw + (size_t)x] = fabsf(s - n);
            }
        }
    }

    // ---- EdgeMask：compose 最近邻放大 4x（内部 2x 超采样下 = 输出 1px 网格），再做 3x3 max 膨胀（edgeSize=1），clamp(dilate - compose) ----
    int ew = lw * 4, eh = lh * 4;
    std::vector<float> ec((size_t)ew * (size_t)eh, 0.0f), effectL((size_t)ew * (size_t)eh, 0.0f);
    for (int y = 0; y < eh; y++) {
        int sy = y >> 2; if (sy >= lh) sy = lh - 1;
        for (int x = 0; x < ew; x++) {
            int sx = x >> 2; if (sx >= lw) sx = lw - 1;
            ec[(size_t)y * (size_t)ew + (size_t)x] = composeL[(size_t)sy * (size_t)lw + (size_t)sx];
        }
    }
    for (int y = 0; y < eh; y++) {
        for (int x = 0; x < ew; x++) {
            float mx = 0.0f;
            for (int dy = -1; dy <= 1; dy++) {
                int yy = y + dy; if (yy < 0) yy = 0; if (yy >= eh) yy = eh - 1;
                for (int dx = -1; dx <= 1; dx++) {
                    int xx = x + dx; if (xx < 0) xx = 0; if (xx >= ew) xx = ew - 1;
                    float val = ec[(size_t)yy * (size_t)ew + (size_t)xx];
                    if (val > mx) mx = val;
                }
            }
            float c = ec[(size_t)y * (size_t)ew + (size_t)x];
            effectL[(size_t)y * (size_t)ew + (size_t)x] = Clamp01(mx - c);
        }
    }

    // ---- 是否还有任何可见内容 ----
    bool hasPreview = false, hasAnyCompose = false, hasAnyEffect = false, hasAnyReady = false;
    for (size_t i = 0; i < lowN; i++) {
        if (mReadyN[i] || mReadyS[i] || mDisN[i] || mDisS[i] || mAppearN[i] || mAppearS[i]) hasPreview = true;
        if (mReadyN[i] || mReadyS[i]) hasAnyReady = true;
        if (composeL[i] > 1e-4f) hasAnyCompose = true;
    }
    for (size_t i = 0; i < effectL.size(); i++) if (effectL[i] > 1e-4f) { hasAnyEffect = true; break; }
    if (!hasPreview && !hasAnyCompose && !hasAnyEffect && !hasAnyReady) return false;

    // ================= 常量（APK 材质真值）=================
    const float fillR = 0.71320748f, fillG = 0.23549296f, fillB = 0.23549296f;
    const float edgeR = 1.0f, edgeG = 0.33018857f, edgeB = 0.33018857f;
    const float edgeOpacity = 0.80f, fillOpacity = 0.667f, fillStrength = 0.667f;
    const float blendI = 0.411f, sparkOpacity = 5.69f, sparkInten = 2.39f, hueShift = 0.2f;
    const float dispSpeed = 1.5f, dispStrength = 0.15f;
    const float sparkTintR = 1.0f, sparkTintG = 0.28490567f, sparkTintB = 0.28490567f;
    const float pvFillR = 0.497f, pvFillG = 0.13766898f, pvFillB = 0.13766898f;
    const float pvFillOpacity = 0.40f;
    const float pvTintR = 0.31132078f, pvTintG = 0.07783020f, pvTintB = 0.07783020f;
    const float dirx = 0.707106781f, diry = 0.707106781f;
    const float A = t * TIME_X_SCALE * dispSpeed;
    const float halfLimit = (float)h * 0.888888896f;

    // _SceneColor：整帧 Point 下采样到 Screen/6
    SceneTex scene;
    scene.w = std::max(4, (int)floor((double)w / (double)SCENE_SCALE + 0.5));
    scene.h = std::max(4, (int)floor((double)h / (double)SCENE_SCALE + 0.5));
    scene.rgb.assign((size_t)scene.w * (size_t)scene.h * 3, 0.0f);
    for (int j = 0; j < scene.h; j++) {
        int sy = (int)floor(((double)j + 0.5) * (double)h / (double)scene.h);
        if (sy < 0) sy = 0; if (sy >= h) sy = h - 1;
        for (int i = 0; i < scene.w; i++) {
            int sx = (int)floor(((double)i + 0.5) * (double)w / (double)scene.w);
            if (sx < 0) sx = 0; if (sx >= w) sx = w - 1;
            float br = 0.0f, bg = 0.0f, bb = 0.0f;
            if (bgBGRA) {
                const unsigned char* bp = &bgBGRA[((size_t)sy * (size_t)w + (size_t)sx) * 4];
                bb = bp[0] / 255.0f; bg = bp[1] / 255.0f; br = bp[2] / 255.0f;
            }
            size_t k = ((size_t)j * (size_t)scene.w + (size_t)i) * 3;
            scene.rgb[k + 0] = br; scene.rgb[k + 1] = bg; scene.rgb[k + 2] = bb;
        }
    }
    // 预计算场景格 HSV，避免每个像素重复做 RGB->HSV
    std::vector<float> sceneH((size_t)scene.w * scene.h), sceneS((size_t)scene.w * scene.h), sceneVv((size_t)scene.w * scene.h);
    for (size_t si = 0; si < sceneH.size(); si++) {
        float hh, ss, vv;
        RgbToHsv(scene.rgb[si * 3 + 0], scene.rgb[si * 3 + 1], scene.rgb[si * 3 + 2], &hh, &ss, &vv);
        sceneH[si] = hh; sceneS[si] = ss; sceneVv[si] = vv;
    }
    // 预计算逐列/逐行索引：低分辨率 compose、effect、位移场采样、6px snap，全部从像素循环中提出来
    auto midx = [](float u) -> int { float m = MirrorCoord(u); int v = (int)floorf(m * 256.0f); if (v < 0) v = 0; if (v > 255) v = 255; return v; };
    auto midy = [](float v) -> int { float m = MirrorCoord(v); int q = (int)floorf((1.0f - m) * 256.0f); if (q < 0) q = 0; if (q > 255) q = 255; return q; };
    auto snapComp = [](float val, float dim, float block) -> float { float q = floorf(val * dim / block) * block + block * 0.5f; return q / dim; };
    std::vector<int> lowX(w), effX(w), pAX(w), pBX(w), aX(w), bX(w), lowY(h), effY(h), pAY(h), pBY(h), aY(h), bY(h);
    std::vector<float> showUx(w), showVy(h);
    for (int x = 0; x < w; x++) {
        float u = ((float)x + 0.5f) / (float)w;
        int lx = (int)floorf(u * (float)lw); if (lx >= lw) lx = lw - 1; if (lx < 0) lx = 0;
        int ex = (int)floorf(u * (float)ew); if (ex >= ew) ex = ew - 1; if (ex < 0) ex = 0;
        lowX[x] = lx; effX[x] = ex;
        float Ad = t * TIME_X_SCALE * 0.30f;
        float u2x = u * 0.50f;
        pAX[x] = midx(u2x + dirx * Ad);
        pBX[x] = midx(u2x - diry * Ad);
        float baseU = u * 0.80f;
        showUx[x] = snapComp(u, (float)w, 6.0f);
        aX[x] = midx(snapComp(baseU + dirx * A, (float)w, 6.0f));
        bX[x] = midx(snapComp(baseU + (-diry) * A, (float)w, 6.0f));
    }
    for (int y = 0; y < h; y++) {
        float v = 1.0f - ((float)y + 0.5f) / (float)h;
        int ly = (int)floorf(((float)y + 0.5f) * (float)lh / (float)h); if (ly >= lh) ly = lh - 1; if (ly < 0) ly = 0;
        int ey = (int)floorf(((float)y + 0.5f) * (float)eh / (float)h); if (ey >= eh) ey = eh - 1; if (ey < 0) ey = 0;
        lowY[y] = ly; effY[y] = ey;
        float Ad = t * TIME_X_SCALE * 0.30f;
        float u2y = v * 0.20f;
        pAY[y] = midy(u2y + diry * Ad);
        pBY[y] = midy(u2y + dirx * Ad);
        float baseV = v * 0.30f;
        showVy[y] = snapComp(v, (float)h, 6.0f);
        aY[y] = midy(snapComp(baseV + diry * A, (float)h, 6.0f));
        bY[y] = midy(snapComp(baseV + dirx * A, (float)h, 6.0f));
    }

    auto processRows = [&](int yStart, int yEnd) {
    for (int y = yStart; y < yEnd; y++) {
        int ly = lowY[y];
        int ey = effY[y];
        float v = 1.0f - ((float)y + 0.5f) / (float)h;   // GLSL uv，v 向上
        for (int x = rx0; x <= rx1; x++) {
            int lx = lowX[x];
            int ex = effX[x];
            size_t li = (size_t)ly * (size_t)lw + (size_t)lx;
            float compose = composeL[li];
            float effect = effectL[(size_t)ey * (size_t)ew + (size_t)ex];
            float ready = (mReadyN[li] || mReadyS[li]) ? 1.0f : 0.0f;
            float disN = (mDisN[li] || mAppearN[li] || mReadyN[li]) ? 1.0f : 0.0f;
            float disS = (mDisS[li] || mAppearS[li] || mReadyS[li]) ? 1.0f : 0.0f;
            bool pvMask = (ready > 0.5f || disN > 0.5f || disS > 0.5f ||
                           mDisN[li] || mDisS[li] || mAppearN[li] || mAppearS[li] ||
                           mReadyN[li] || mReadyS[li]);
            bool drawf = (compose > 1e-4f || effect > 1e-4f || ready > 1e-4f);
            if (!pvMask && !drawf) continue;

            float u = ((float)x + 0.5f) / (float)w;

            // 背景颜色（base）
            float baseR = 0.0f, baseG = 0.0f, baseB = 0.0f;
            if (bgBGRA) {
                const unsigned char* bp = &bgBGRA[((size_t)y * (size_t)w + (size_t)x) * 4];
                baseB = bp[0] / 255.0f; baseG = bp[1] / 255.0f; baseR = bp[2] / 255.0f;
            }

            // ---- 预告/失效层 DisabledBlock：半透明淡红 + 运动星屑（屏幕 uv）----
            if (pvMask) {
                float Ad = t * TIME_X_SCALE * 0.30f;
                float dA = gBN[(size_t)pAY[y] * 256 + (size_t)pAX[x]];
                float dB = gBN[(size_t)pBY[y] * 256 + (size_t)pBX[x]];
                float disp = (dA + dB) * 0.5f;
                float parx = dirx * (dA - 0.5f) + (-diry) * (dB - 0.5f);
                float pary = diry * (dA - 0.5f) + dirx * (dB - 0.5f);
                float addR = 0.0f, addG = 0.0f, addB = 0.0f;
                if (disp > 0.0f) {
                    float spk = SampleRepeatV(gPN.data(), 128, u * 3.0f + parx * 2.29f, v * 1.2f + pary * 2.29f);
                    float k = disp * spk * 3.5f;
                    addR = k * pvTintR; addG = k * pvTintG; addB = k * pvTintB;
                }
                float cR = pvFillR + addR, cG = pvFillG + addG, cB = pvFillB + addB;
                float a = pvFillOpacity;
                baseR = baseR * (1.0f - a) + cR * a;
                baseG = baseG * (1.0f - a) + cG * a;
                baseB = baseB * (1.0f - a) + cB * a;
            }

            bool keep = true;
            float outR = baseR, outG = baseG, outB = baseB;
            if (drawf) {
                // ============ ActiveBlock ============
                float diff_r = fabsf(disS - disN);
                float baseSum = effect + compose;
                float cover = std::max(diff_r * ready, ready) + baseSum - 1e-5f;
                bool inBand = cover >= 0.0f;
                bool hasFill = baseSum > 1e-5f;
                float edgeI = effect * edgeOpacity;

                // 位移场（_DisplaceMap_ST = (0.8, 0.3)，6px 马赛克 snap，双 tap）——逐行/列索引已预计算
                float dA = gBN[(size_t)aY[y] * 256 + (size_t)aX[x]];
                float dB = gBN[(size_t)bY[y] * 256 + (size_t)bX[x]];
                float dispAvg = (dA + dB) * 0.5f;
                float ea = dA - 0.5f, eb = dB - 0.5f;
                float parU = (dirx * ea + (-diry) * eb) * dispStrength;
                float parV = (diry * ea + dirx * eb) * dispStrength;

                // _SparkMap：屏幕 uv * SPARK_ST + par * SparkDisplaceIntensity
                float spark = SampleRepeatV(gPN.data(), 128, u * 3.0f + parU * sparkInten, v * 1.2f + parV * sparkInten);

                // _SceneColor：6px 马赛克 uv + par，clamp 最近邻
                float showU = showUx[x], showV = showVy[y];
                float su = ClampF(showU + parU, 0.0f, 1.0f);
                float sv = ClampF(showV + parV, 0.0f, 1.0f);
                int sxi = (int)floorf(su * (float)scene.w); if (sxi >= scene.w) sxi = scene.w - 1; if (sxi < 0) sxi = 0;
                int syi = (int)floorf((1.0f - sv) * (float)scene.h); if (syi >= scene.h) syi = scene.h - 1; if (syi < 0) syi = 0;
                size_t sk = ((size_t)syi * (size_t)scene.w + (size_t)sxi) * 3;
                float sceneR = scene.rgb[sk + 0], sceneG = scene.rgb[sk + 1], sceneB = scene.rgb[sk + 2];

                float s2r = Clamp01(2.0f * sceneR - 1.0f);
                float s2g = Clamp01(2.0f * sceneG - 1.0f);
                float s2b = Clamp01(2.0f * sceneB - 1.0f);
                float layR = 0.0f, layG = 0.0f, layB = 0.0f;
                if (spark > 0.0f && dispAvg > 0.0f) {
                    float k = spark * dispAvg * sparkOpacity;
                    layR = k * sparkTintR; layG = k * sparkTintG; layB = k * sparkTintB;
                    size_t sci = (size_t)syi * (size_t)scene.w + (size_t)sxi;
                    float h = sceneH[sci], s = sceneS[sci], val = sceneVv[sci];
                    float hh = layR * hueShift + fabsf(h);
                    float ss = layG * hueShift + s;
                    float vv = layB * hueShift + val;
                    float hr, hg, hb;
                    HsvHueToRgb(hh, ss, &hr, &hg, &hb);
                    float mr = hr * vv, mg = hg * vv, mb = hb * vv;
                    float twoR = mr + mr, twoG = mg + mg, twoB = mb + mb;
                    float a10R = layR * twoR, a10G = layG * twoG, a10B = layB * twoB;
                    float b7R = (1.0f - vv * hr) * 2.0f, b7G = (1.0f - vv * hg) * 2.0f, b7B = (1.0f - vv * hb) * 2.0f;
                    float dvR = 1.0f - layR, dvG = 1.0f - layG, dvB = 1.0f - layB;
                    float dv2R = 1.0f - b7R * dvR, dv2G = 1.0f - b7G * dvG, dv2B = 1.0f - b7B * dvB;
                    float resR = (mr >= 0.5f ? dv2R - twoR * layR : 0.0f) + a10R;
                    float resG = (mg >= 0.5f ? dv2G - twoG * layG : 0.0f) + a10G;
                    float resB = (mb >= 0.5f ? dv2B - twoB * layB : 0.0f) + a10B;
                    s2r = Clamp01(resR); s2g = Clamp01(resG); s2b = Clamp01(resB);
                }

                // fill + edge
                float fillR2 = fillR - dispAvg * blendI;
                float fillG2 = fillG - dispAvg * blendI;
                float fillB2 = fillB - dispAvg * blendI;
                float cR = fillR2 + (s2r - fillR2) * fillStrength;
                float cG = fillG2 + (s2g - fillG2) * fillStrength;
                float cB = fillB2 + (s2b - fillB2) * fillStrength;
                cR *= compose; cG *= compose; cB *= compose;
                cR += edgeR * edgeI; cG += edgeG * edgeI; cB += edgeB * edgeI;

                float alpha = Clamp01(compose * fillOpacity + edgeI);

                // 白扫光（ready 阶段；在 has_fill 分支之外，最后再乘一次 ready → ∝ ready²）
                float kShine = sinf(t * 37.9f) * 0.5f + 1.0f;
                float shineScale = 0.12f * kShine;
                float shineR = shineScale * ready;   // white * scale * ready
                shineR *= ready;                      // 第二次乘 ready

                if (!hasFill) { cR = 0.0f; cG = 0.0f; cB = 0.0f; alpha = 0.0f; }
                float rgbR = cR + shineR, rgbG = cG + shineR, rgbB = cB + shineR;
                alpha = Clamp01(alpha);

                // 16:9 裁边 discard
                float halfPx = fabsf(u - 0.5f) * (float)w;
                keep = inBand && (halfPx < halfLimit);
                if (!keep) { rgbR = rgbG = rgbB = 0.0f; alpha = 0.0f; }

                // Blend One OneMinusSrcAlpha（预乘）合到 base（含预告层）
                outR = rgbR + baseR * (1.0f - alpha);
                outG = rgbG + baseG * (1.0f - alpha);
                outB = rgbB + baseB * (1.0f - alpha);
            }

            bool changed = pvMask || (drawf && keep && (outR != baseR || outG != baseG || outB != baseB || true));
            if (!changed) continue;
            unsigned char* op = &outPremulBGRA[((size_t)y * (size_t)w + (size_t)x) * 4];
            op[0] = (unsigned char)(Clamp01(outB) * 255.0f + 0.5f);
            op[1] = (unsigned char)(Clamp01(outG) * 255.0f + 0.5f);
            op[2] = (unsigned char)(Clamp01(outR) * 255.0f + 0.5f);
            op[3] = 255;
        }
    }
    };
    int nthreads = std::min(4, std::max(1, (int)std::thread::hardware_concurrency()));
    int rows = ry1 - ry0 + 1;
    if (rows < 16 || nthreads <= 1) {
        processRows(ry0, ry1 + 1);
    } else {
        std::vector<std::thread> ths;
        ths.reserve(nthreads);
        int chunk = (rows + nthreads - 1) / nthreads;
        for (int ti = 0; ti < nthreads; ti++) {
            int a = ry0 + ti * chunk;
            int b = std::min(ry1 + 1, a + chunk);
            if (a < b) ths.emplace_back([&, a, b]() { processRows(a, b); });
        }
        for (size_t ti = 0; ti < ths.size(); ti++) ths[ti].join();
    }
    return true;
}
// 2x 超采样包装：内部按 2 倍分辨率走官方 1/8→1/4 管线，再 2x2 平均降采样。
// 效果：720p 预览下描边由 4px 硬阶梯变为约 2px 抗锯齿细边，颗粒/星屑同步变细，观感对齐实机高分辨率截图。
bool RenderBlockOverlay(const std::vector<BlockArea>& blocks, double sec, int w, int h,
                        const unsigned char* bgBGRA, std::vector<unsigned char>& outPremulBGRA) {
    if (w <= 0 || h <= 0) return false;
    outPremulBGRA.assign((size_t)w * (size_t)h * 4, 0);
    if (blocks.empty()) return false;
    // 快速剔除：当前时刻没有任何可见 block 时不分配/填 2x 缓冲，避免每帧做无意义超采样
    {
        const float aspect = (float)w / (float)h;
        bool anyVis = false;
        for (size_t i = 0; i < blocks.size(); i++) {
            BlockEvalState st = EvalBlockArea(blocks[i], sec, aspect);
            if (st.visible) { anyVis = true; break; }
        }
        if (!anyVis) return false;
    }
    const int SS = 2;
    const int sw = w * SS, sh = h * SS;
    std::vector<unsigned char> bgHi;
    if (bgBGRA) {
        bgHi.resize((size_t)sw * (size_t)sh * 4);
        for (int y = 0; y < sh; y++) {
            int sy = y / SS; if (sy >= h) sy = h - 1;
            for (int x = 0; x < sw; x++) {
                int sx = x / SS; if (sx >= w) sx = w - 1;
                const unsigned char* s = &bgBGRA[((size_t)sy * (size_t)w + (size_t)sx) * 4];
                unsigned char* d = &bgHi[((size_t)y * (size_t)sw + (size_t)x) * 4];
                d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = 255;
            }
        }
    }
    std::vector<unsigned char> hi;
    bool ok = RenderBlockOverlayCore(blocks, sec, sw, sh, bgHi.empty() ? nullptr : bgHi.data(), hi);
    if (!ok) return false;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            unsigned int b = 0, g = 0, r = 0, a = 0;
            for (int dy = 0; dy < SS; dy++) {
                const unsigned char* srow = &hi[((size_t)(y * SS + dy) * (size_t)sw + (size_t)(x * SS)) * 4];
                for (int dx = 0; dx < SS; dx++) {
                    b += srow[dx * 4 + 0]; g += srow[dx * 4 + 1];
                    r += srow[dx * 4 + 2]; a += srow[dx * 4 + 3];
                }
            }
            unsigned char* d = &outPremulBGRA[((size_t)y * (size_t)w + (size_t)x) * 4];
            d[0] = (unsigned char)((b + 2) / 4);
            d[1] = (unsigned char)((g + 2) / 4);
            d[2] = (unsigned char)((r + 2) / 4);
            d[3] = (unsigned char)((a + 2) / 4);
        }
    }
    return true;
}
