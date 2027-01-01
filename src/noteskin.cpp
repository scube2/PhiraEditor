// ============================================================================
//  noteskin.cpp — 材质包加载（GDI+ 解码 PNG）与旋转/透明度/切片贴图绘制
// ============================================================================
#include "noteskin.h"

#ifdef __GNUC__
#ifndef __STDC_LIMIT_MACROS
#define __STDC_LIMIT_MACROS
#endif
#endif
#include <objbase.h>
#include <objidl.h>
#include <propidl.h>
using std::min;     // gdiplus.h 内部使用未限定的 min / max（common.h 定义了 NOMINMAX）
using std::max;
#include <gdiplus.h>

NoteSkin g_skin;

static Gdiplus::Bitmap* g_tex[SKIN_COUNT] = {nullptr, nullptr, nullptr, nullptr, nullptr};
static Gdiplus::Bitmap* g_bg = nullptr;
static ULONG_PTR g_gdipToken = 0;
static bool g_gdipOn = false;
static int g_skinGen = 0;
static int g_bgGen = 0;

// ============================================================================
// v17：预览渲染加速
//   旧版每画一个音符都要：新建 GDI+ Graphics + 设 HighQualityBicubic + 新建 ImageAttributes
//   + 把 1000px 的原始贴图重新双三次缩放到几十像素 + Flush(Sync)；每帧几十个音符就是几十次
//   高质量重采样，播放/拖动时明显卡顿。曲绘背景也是每帧重新双三次缩放整张图。
//   现在：
//   1) 缩放后的贴图按 (贴图类型, 目标宽, 目标高) 缓存为 32bpp 位图（LRU 上限 160 项），
//      只在首次出现该尺寸时高质量缩放一次，之后 1:1 直接贴（不再重采样）。
//   2) Hold 整张图先按目标宽度缓存一份预缩放版本，头/尾段直接从缓存 1:1 取，只有身体从
//      预缩放小图沿竖向拉伸（双线性），不再每次拿 1000×1250 原图做重采样。
//   3) 预览音符绘制用同一个 GDI+ Graphics 批处理（SkinBatchBegin/End），整帧只 Flush 一次。
//   4) 曲绘背景按 (宽, 高) 缓存 cover 裁切缩放后的位图，每帧 1:1 贴缓存。
// ============================================================================
struct TexCacheEntry {
    int tex, w, h;
    Gdiplus::Bitmap* bmp;
    unsigned long long stamp;
};
static std::vector<TexCacheEntry> g_texCache;
static unsigned long long g_cacheClock = 0;
static Gdiplus::Graphics* g_batch = nullptr;

static Gdiplus::Bitmap* g_bgCacheBmp = nullptr;
static HDC g_bgCacheDC = nullptr;
static HBITMAP g_bgCacheHB = nullptr, g_bgCacheOldHB = nullptr;
static int g_bgCacheW = 0, g_bgCacheH = 0;

static void ClearTexCache() {
    for (size_t i = 0; i < g_texCache.size(); i++) delete g_texCache[i].bmp;
    g_texCache.clear();
}
static void ClearBgCache() {
    if (g_bgCacheBmp) { delete g_bgCacheBmp; g_bgCacheBmp = nullptr; }
    if (g_bgCacheDC) {
        if (g_bgCacheOldHB) SelectObject(g_bgCacheDC, g_bgCacheOldHB);
        DeleteDC(g_bgCacheDC);
        g_bgCacheDC = nullptr; g_bgCacheOldHB = nullptr;
    }
    if (g_bgCacheHB) { DeleteObject(g_bgCacheHB); g_bgCacheHB = nullptr; }
    g_bgCacheW = g_bgCacheH = 0;
}

NoteSkin::NoteSkin() : loaded(false), holdAtlasW(0), holdAtlasH(0), holdAtlasMHW(0), holdAtlasMHH(0), holdKeepHead(false),
    hitFxCols(0), hitFxRows(0), hitFxDuration(0.5), hitFxScale(1.0), hitFxRotate(false), hitFxTinted(true),
    hideParticles(false), colorPerfect(0xe1ffec9f) {}

static bool BoolW(const std::wstring& v) {
    return v == L"true" || v == L"True" || v == L"TRUE" || v == L"1";
}
static unsigned int HexW(std::wstring v) {
    if (v.size() >= 2 && ((v.front() == L'"' && v.back() == L'"') || (v.front() == L'\'' && v.back() == L'\'')))
        v = v.substr(1, v.size() - 2);
    if (v.size() > 2 && v[0] == L'0' && (v[1] == L'x' || v[1] == L'X')) v = v.substr(2);
    else if (!v.empty() && v[0] == L'#') v = v.substr(1);
    return (unsigned int)wcstoul(v.c_str(), nullptr, 16);
}

static void EnsureGdiplus() {
    if (g_gdipOn) return;
    Gdiplus::GdiplusStartupInput in;
    if (Gdiplus::GdiplusStartup(&g_gdipToken, &in, nullptr) == Gdiplus::Ok) g_gdipOn = true;
    else g_gdipToken = 0;
}

static void FreeSkinTex() {
    ClearTexCache();
    for (int i = 0; i < SKIN_COUNT; i++) {
        if (g_tex[i]) { delete g_tex[i]; g_tex[i] = nullptr; }
    }
    g_skinGen++;
}

static Gdiplus::Bitmap* TryLoadPng(const std::wstring& path) {
    Gdiplus::Bitmap* b = Gdiplus::Bitmap::FromFile(path.c_str(), FALSE);
    if (!b) return nullptr;
    if (b->GetLastStatus() != Gdiplus::Ok || b->GetWidth() == 0 || b->GetHeight() == 0) {
        delete b;
        return nullptr;
    }
    return b;
}

static std::wstring TrimW(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) a++;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) b--;
    return s.substr(a, b - a);
}

static std::wstring UnquoteW(const std::wstring& s) {
    if (s.size() >= 2 && ((s.front() == L'"' && s.back() == L'"') || (s.front() == L'\'' && s.back() == L'\'')))
        return s.substr(1, s.size() - 2);
    return s;
}

bool LoadNoteSkinDir(const std::wstring& dir) {
    EnsureGdiplus();
    if (!g_gdipOn) return false;

    static const wchar_t* kFiles[SKIN_COUNT] = {L"click.png", L"drag.png", L"flick.png", L"hold.png",
                                                 L"click_mh.png", L"drag_mh.png", L"flick_mh.png", L"hold_mh.png", L"hit_fx.png",
                                                 L"noise_on.png", L"noise_off.png"};
    Gdiplus::Bitmap* nb[SKIN_COUNT] = {nullptr};
    for (int i = 0; i < 4; i++) {   // 四种必需贴图
        nb[i] = TryLoadPng(dir + L"\\" + kFiles[i]);
        if (!nb[i]) {
            for (int k = 0; k < i; k++) delete nb[k];
            return false;
        }
    }
    for (int i = 4; i < 8; i++) nb[i] = TryLoadPng(dir + L"\\" + kFiles[i]);   // 可选 *_mh 高亮贴图
    nb[SKIN_HITFX] = TryLoadPng(dir + L"\\" + kFiles[SKIN_HITFX]);              // 可选
    nb[SKIN_NOISE_ON] = TryLoadPng(dir + L"\\" + kFiles[SKIN_NOISE_ON]);        // 可选噪域贴图
    nb[SKIN_NOISE_OFF] = TryLoadPng(dir + L"\\" + kFiles[SKIN_NOISE_OFF]);

    FreeSkinTex();
    for (int i = 0; i < SKIN_COUNT; i++) g_tex[i] = nb[i];
    g_skinGen++;

    g_skin.loaded = true;
    g_skin.dir = dir;
    g_skin.name = BaseNameNoExt(FileNameOf(dir));
    g_skin.author.clear();
    g_skin.holdAtlasW = g_skin.holdAtlasH = 0;
    g_skin.holdAtlasMHW = g_skin.holdAtlasMHH = 0;
    g_skin.holdKeepHead = false;
    g_skin.hitFxCols = g_skin.hitFxRows = 0;
    g_skin.hitFxDuration = 0.5;
    g_skin.hitFxScale = 1.0;
    g_skin.hitFxRotate = false;
    g_skin.hitFxTinted = true;
    g_skin.hideParticles = false;
    g_skin.colorPerfect = 0xe1ffec9f;

    std::vector<u8> bytes;
    if (ReadFileBytes(dir + L"\\info.yml", bytes) && !bytes.empty()) {
        while (!bytes.empty() && bytes.back() == 0) bytes.pop_back();
        std::wstring txt = WFromU8(std::string(bytes.begin(), bytes.end()));
        size_t pos = 0;
        while (pos < txt.size()) {
            size_t eol = txt.find(L'\n', pos);
            if (eol == std::wstring::npos) eol = txt.size();
            std::wstring line = txt.substr(pos, eol - pos);
            pos = eol + 1;
            size_t colon = line.find(L':');
            if (colon == std::wstring::npos) continue;
            std::wstring key = TrimW(line.substr(0, colon));
            std::wstring val = TrimW(line.substr(colon + 1));
            if (key == L"name") { val = UnquoteW(val); if (!val.empty()) g_skin.name = val; }
            else if (key == L"author") { g_skin.author = UnquoteW(val); }
            else if (key == L"holdKeepHead") { g_skin.holdKeepHead = BoolW(val); }
            else if (key == L"hitFx") {
                size_t lb = val.find(L'['), rb = val.find(L']');
                if (lb != std::wstring::npos && rb != std::wstring::npos && rb > lb) {
                    std::wstring inner = val.substr(lb + 1, rb - lb - 1);
                    int a = 0, b = 0;
                    if (swscanf(inner.c_str(), L"%d , %d", &a, &b) == 2 || swscanf(inner.c_str(), L"%d,%d", &a, &b) == 2) {
                        if (a < 1) a = 1;
                        if (b < 1) b = 1;
                        g_skin.hitFxCols = a; g_skin.hitFxRows = b;
                    }
                }
            }
            else if (key == L"hitFxDuration") { double v = wcstod(val.c_str(), nullptr); if (v > 0.02 && v < 10.0) g_skin.hitFxDuration = v; }
            else if (key == L"hitFxScale") { double v = wcstod(val.c_str(), nullptr); if (v > 0.05 && v < 10.0) g_skin.hitFxScale = v; }
            else if (key == L"hitFxRotate") { g_skin.hitFxRotate = BoolW(val); }
            else if (key == L"hitFxTinted") { g_skin.hitFxTinted = BoolW(val); }
            else if (key == L"hideParticles") { g_skin.hideParticles = BoolW(val); }
            else if (key == L"colorPerfect") { unsigned int c = HexW(val); if (c != 0) { if (c <= 0xFFFFFFu) c |= 0xFF000000u; g_skin.colorPerfect = c; } }
            else if (key == L"holdAtlas" || key == L"holdAtlasMH") {   // [尾段像素(顶部), 头段像素(底部)]
                size_t lb = val.find(L'['), rb = val.find(L']');
                if (lb != std::wstring::npos && rb != std::wstring::npos && rb > lb) {
                    std::wstring inner = val.substr(lb + 1, rb - lb - 1);
                    int a = 0, b = 0;
                    if (swscanf(inner.c_str(), L"%d , %d", &a, &b) == 2 || swscanf(inner.c_str(), L"%d,%d", &a, &b) == 2) {
                        if (a < 0) a = 0;
                        if (b < 0) b = 0;
                        if (key == L"holdAtlas") { g_skin.holdAtlasW = a; g_skin.holdAtlasH = b; }
                        else { g_skin.holdAtlasMHW = a; g_skin.holdAtlasMHH = b; }
                    }
                }
            }
        }
    }
    return true;
}

bool AutoLoadNoteSkin() {
    std::wstring root = ExeDir() + L"\\skins";
    if (LoadNoteSkinDir(root)) return true;
    WIN32_FIND_DATAW fd;
    memset(&fd, 0, sizeof(fd));
    HANDLE h = FindFirstFileW((root + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        std::vector<std::wstring> dirs;
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
                wcscmp(fd.cFileName, L".") != 0 && wcscmp(fd.cFileName, L"..") != 0) {
                dirs.push_back(root + L"\\" + fd.cFileName);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        std::sort(dirs.begin(), dirs.end());
        for (size_t i = 0; i < dirs.size(); i++) {
            if (LoadNoteSkinDir(dirs[i])) return true;
        }
    }
    return false;
}

void ShutdownNoteSkin() {
    FreeSkinTex();
    BgUnload();
    if (g_gdipOn) {
        Gdiplus::GdiplusShutdown(g_gdipToken);
        g_gdipToken = 0;
        g_gdipOn = false;
    }
    g_skin.loaded = false;
}

bool SkinHas(SkinTex t) { return t >= 0 && t < SKIN_COUNT && g_tex[t] != nullptr; }
int SkinW(SkinTex t) { return SkinHas(t) ? (int)g_tex[t]->GetWidth() : 0; }
int SkinH(SkinTex t) { return SkinHas(t) ? (int)g_tex[t]->GetHeight() : 0; }

static void MakeAlphaIA(Gdiplus::ImageAttributes& ia, float alpha) {
    Gdiplus::ColorMatrix cm;
    memset(&cm, 0, sizeof(cm));
    cm.m[0][0] = 1.0f; cm.m[1][1] = 1.0f; cm.m[2][2] = 1.0f;
    cm.m[3][3] = alpha; cm.m[4][4] = 1.0f;
    ia.SetColorMatrix(&cm);
}

// 取一张缩放到 (w,h) 的缓存位图（首次高质量缩放，之后直接复用；LRU 淘汰）
static Gdiplus::Bitmap* GetScaledTex(SkinTex t, int w, int h) {
    if (!SkinHas(t) || w < 1 || h < 1) return nullptr;
    if (w > 2048) w = 2048;
    if (h > 4096) h = 4096;
    g_cacheClock++;
    for (size_t i = 0; i < g_texCache.size(); i++) {
        if (g_texCache[i].tex == (int)t && g_texCache[i].w == w && g_texCache[i].h == h) {
            g_texCache[i].stamp = g_cacheClock;
            return g_texCache[i].bmp;
        }
    }
    Gdiplus::Bitmap* nb = new Gdiplus::Bitmap(w, h, PixelFormat32bppPARGB);
    if (!nb || nb->GetLastStatus() != Gdiplus::Ok) { delete nb; return nullptr; }
    {
        Gdiplus::Graphics g(nb);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.SetCompositingMode(Gdiplus::CompositingModeSourceOver);
        Gdiplus::Rect dst(0, 0, w, h);
        g.DrawImage(g_tex[t], dst, 0, 0, (INT)g_tex[t]->GetWidth(), (INT)g_tex[t]->GetHeight(), Gdiplus::UnitPixel);
        g.Flush(Gdiplus::FlushIntentionSync);
    }
    if (g_texCache.size() >= 160) {
        size_t oldest = 0;
        for (size_t i = 1; i < g_texCache.size(); i++) if (g_texCache[i].stamp < g_texCache[oldest].stamp) oldest = i;
        delete g_texCache[oldest].bmp;
        g_texCache.erase(g_texCache.begin() + oldest);
    }
    TexCacheEntry e; e.tex = (int)t; e.w = w; e.h = h; e.bmp = nb; e.stamp = g_cacheClock;
    g_texCache.push_back(e);
    return nb;
}

void SkinBatchBegin(HDC dc) {
    if (g_batch) return;
    g_batch = new Gdiplus::Graphics(dc);
    g_batch->SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
    g_batch->SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    g_batch->SetCompositingMode(Gdiplus::CompositingModeSourceOver);
    g_batch->SetCompositingQuality(Gdiplus::CompositingQualityHighSpeed);
}

void SkinBatchEnd() {
    if (g_batch) {
        g_batch->Flush(Gdiplus::FlushIntentionSync);
        delete g_batch;
        g_batch = nullptr;
    }
}

void SkinDrawRot(HDC dc, SkinTex t, float cx, float cy, float w, float h, float deg, float alpha) {
    if (!SkinHas(t) || w <= 0.2f || h <= 0.2f || alpha <= 0.002f) return;
    if (alpha > 1.0f) alpha = 1.0f;
    int iw = (int)floor(w + 0.5f), ih = (int)floor(h + 0.5f);
    if (iw < 1) iw = 1;
    if (ih < 1) ih = 1;
    Gdiplus::Bitmap* cached = GetScaledTex(t, iw, ih);
    if (!cached) return;
    Gdiplus::Graphics own(dc);
    Gdiplus::Graphics& gr = g_batch ? *g_batch : own;
    bool ownGr = (g_batch == nullptr);
    if (ownGr) {
        gr.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
        gr.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        gr.SetCompositingMode(Gdiplus::CompositingModeSourceOver);
        gr.SetCompositingQuality(Gdiplus::CompositingQualityHighSpeed);
    }
    gr.ResetTransform();
    gr.TranslateTransform(cx, cy);
    if (fabs(deg) > 0.01f) gr.RotateTransform(deg);
    Gdiplus::RectF dst(-iw * 0.5f, -ih * 0.5f, (float)iw, (float)ih);
    if (alpha < 0.999f) {
        Gdiplus::ImageAttributes ia;
        MakeAlphaIA(ia, alpha);
        gr.DrawImage(cached, dst, 0.0f, 0.0f, (float)iw, (float)ih, Gdiplus::UnitPixel, &ia);
    } else {
        gr.DrawImage(cached, dst, 0.0f, 0.0f, (float)iw, (float)ih, Gdiplus::UnitPixel);
    }
    if (ownGr) gr.Flush(Gdiplus::FlushIntentionSync);
}

// 按 RePhiEdit Next resource-note-skin.mjs drawHit + editor-display.mjs hitParticles 绘制命中特效
void SkinDrawHitEffect(HDC dc, float cx, float cy, float size, float deg, float alpha, double progress, unsigned int seed) {
    if (!SkinHas(SKIN_HITFX) || g_skin.hitFxCols < 1 || g_skin.hitFxRows < 1 || size <= 0.5f) return;
    if (progress < 0.0) progress = 0.0;
    if (progress >= 1.0) return;
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;
    const double dur = g_skin.hitFxDuration > 0.02 ? g_skin.hitFxDuration : 0.5;
    (void)dur;

    Gdiplus::Graphics own(dc);
    Gdiplus::Graphics& gr = g_batch ? *g_batch : own;
    bool ownGr = (g_batch == nullptr);
    if (ownGr) {
        gr.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
        gr.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        gr.SetCompositingMode(Gdiplus::CompositingModeSourceOver);
        gr.SetCompositingQuality(Gdiplus::CompositingQualityHighSpeed);
    }
    gr.ResetTransform();

    // RPE：noteSkinFrame(age) 将总时长均分为 cols*rows 帧
    int count = g_skin.hitFxCols * g_skin.hitFxRows;
    if (count < 1) count = 1;
    int fi = (int)floor(progress * count);
    if (fi < 0) fi = 0;
    if (fi >= count) fi = count - 1;
    int col = fi % g_skin.hitFxCols;
    int row = fi / g_skin.hitFxCols;

    Gdiplus::Bitmap* sheet = g_tex[SKIN_HITFX];
    float fw = (float)sheet->GetWidth() / (float)g_skin.hitFxCols;
    float fh = (float)sheet->GetHeight() / (float)g_skin.hitFxRows;
    if (fw > 0.5f && fh > 0.5f) {
        // RPE：progress<0.5 时 1-0.6p，否则 1.4(1-p)；着色时再乘 colorPerfect 的 alpha
        float fa = (progress < 0.5) ? (1.0f - (float)progress * 0.6f) : (1.4f * (1.0f - (float)progress));
        unsigned int cp = g_skin.colorPerfect;
        float cr = (float)((cp >> 16) & 255) / 255.0f;
        float cg = (float)((cp >> 8) & 255) / 255.0f;
        float cb = (float)(cp & 255) / 255.0f;
        float ca = (float)((cp >> 24) & 255) / 255.0f;
        float tr = g_skin.hitFxTinted ? cr : 1.0f;
        float tg = g_skin.hitFxTinted ? cg : 1.0f;
        float tb = g_skin.hitFxTinted ? cb : 1.0f;
        float outA = alpha * fa * (g_skin.hitFxTinted ? ca : 1.0f);
        if (outA > 0.002f) {
            float w = size * (float)g_skin.hitFxScale;
            float h = w * fh / fw;
            if (g_skin.hitFxRotate && fabs(deg) > 0.01f) {
                gr.TranslateTransform(cx, cy);
                gr.RotateTransform(deg);
            } else {
                gr.TranslateTransform(cx, cy);
            }
            Gdiplus::ImageAttributes ia;
            Gdiplus::ColorMatrix cm;
            memset(&cm, 0, sizeof(cm));
            cm.m[0][0] = tr; cm.m[1][1] = tg; cm.m[2][2] = tb;
            cm.m[3][3] = outA; cm.m[4][4] = 1.0f;
            ia.SetColorMatrix(&cm);
            ia.SetWrapMode(Gdiplus::WrapModeTileFlipXY);
            // 源矩形内缩 0.5px，避免双线性采样到相邻帧边缘
            float sx = col * fw + 0.5f, sy = row * fh + 0.5f;
            float sw = fw - 1.0f, sh = fh - 1.0f;
            if (sw < 1.0f) { sx = col * fw; sw = fw; }
            if (sh < 1.0f) { sy = row * fh; sh = fh; }
            Gdiplus::RectF dst(-w * 0.5f, -h * 0.5f, w, h);
            gr.DrawImage(sheet, dst, sx, sy, sw, sh, Gdiplus::UnitPixel, &ia);
        }
    }

    // 四向方形粒子（editor-display.mjs hitParticles(progress*2/3, seed, size/1.4*hitFxScale)）
    gr.ResetTransform();
    if (!g_skin.hideParticles) {
        double hitProgress = progress;
        double amount = (pow(2.0, 10.0 * hitProgress - 10.0) - 1.0 / 1024.0) / (1.0 - 1.0 / 1024.0);
        if (amount > 0.0) {
            float pbase = size / 1.4f * (float)g_skin.hitFxScale;
            float fa = (progress < 0.5) ? (1.0f - (float)progress * 0.6f) : (1.4f * (1.0f - (float)progress));
            unsigned int cp = g_skin.colorPerfect;
            int r8 = (int)((cp >> 16) & 255), g8 = (int)((cp >> 8) & 255), b8 = (int)(cp & 255);
            float ca = (float)((cp >> 24) & 255) / 255.0f;
            float pa = alpha * fa * (g_skin.hitFxTinted ? ca : 1.0f);
            if (!g_skin.hitFxTinted) { r8 = g8 = b8 = 255; }
            if (pa > 0.002f) {
                int a8 = (int)floor(pa * 255.0f + 0.5f);
                if (a8 < 0) a8 = 0;
                if (a8 > 255) a8 = 255;
                Gdiplus::SolidBrush br(Gdiplus::Color((BYTE)a8, (BYTE)r8, (BYTE)g8, (BYTE)b8));
                for (int i = 0; i < 4; i++) {
                    double rnd = sin((double)seed * 12.9898 + (double)i * 78.233) * 43758.5453;
                    double angle = (rnd - floor(rnd)) * 6.283185307179586;
                    float px = (float)(cos(angle) * (double)pbase * 1.1 * amount);
                    float py = (float)(sin(angle) * (double)pbase * 1.1 * amount);
                    float rad = (float)((double)pbase * 0.075 * amount);
                    if (rad < 0.1f) continue;
                    gr.FillRectangle(&br, cx + px - rad, cy + py - rad, rad * 2.0f, rad * 2.0f);
                }
            }
        }
    }
    gr.ResetTransform();
    if (ownGr) gr.Flush(Gdiplus::FlushIntentionSync);
}

void SkinDraw(HDC dc, SkinTex t, int x, int y, int w, int h, int clipTop, int clipBot) {
    if (!SkinHas(t) || w <= 0 || h <= 0) return;
    Gdiplus::Graphics gr(dc);
    gr.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    gr.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    gr.SetCompositingMode(Gdiplus::CompositingModeSourceOver);
    gr.SetCompositingQuality(Gdiplus::CompositingQualityHighQuality);
    if (clipBot > clipTop) {
        Gdiplus::Rect c(x - 4, clipTop, w + 8, clipBot - clipTop);
        gr.SetClip(c, Gdiplus::CombineModeIntersect);
    }
    Gdiplus::Rect dst(x, y, w, h);
    gr.DrawImage(g_tex[t], dst, 0, 0, (INT)g_tex[t]->GetWidth(), (INT)g_tex[t]->GetHeight(), Gdiplus::UnitPixel);
    gr.Flush(Gdiplus::FlushIntentionSync);
}

// v16：严格按 RePhiEdit Next / Phira 的 note-skin 规范（core/note-skin.mjs holdSkinLayout + resource-note-skin.mjs hold）：
//   hold.png 是一张竖向长条贴图：顶部 tailPx 行 = 尾段，底部 headPx 行 = 头段，中间 = 身体。
//   在判定线旋转坐标系里：先 translate(判定线原点) → rotate(判定线角度) → translate(头部局部坐标) → scale(1, direction)，
//   再在“头在上、尾朝 -y（画布上方）”的局部系里绘制：
//     body: 源中间段，目标 (-w/2, -length, w, length)（只有身体沿上下拉伸）
//     tail: 源顶部 tp 行，目标 (-w/2, -length - tailH, w, tailH)
//     head: 源底部 hp 行，目标 (-w/2, 0, w, headH)（音符位置=头段上边缘，向下延伸）
//   direction：tail < head（正常上方音符）为 +1；tail > head 为 -1（下方音符整体镜像）；length==0 用 zeroDir。
//   不论是否到点击时刻都画整条长条；按住中是否画头由 showHead（= holdKeepHead）决定。
void SkinDrawHold(HDC dc, float originX, float originY, float deg, float hx, float hy, float tx, float ty, float w, float alpha,
                  int tailPx, int headPx, bool showHead, int zeroDir, SkinTex holdTex) {
    if (!SkinHas(holdTex) || w <= 0.2f || alpha <= 0.002f) return;
    if (alpha > 1.0f) alpha = 1.0f;
    Gdiplus::Bitmap* img = g_tex[holdTex];
    float imgW = (float)img->GetWidth(), imgH = (float)img->GetHeight();
    if (imgW <= 0.5f || imgH <= 0.5f) return;
    int tp = tailPx, hp = headPx;
    if (tp <= 0 && hp <= 0) {          // info.yml 没写 holdAtlas：按常见比例默认头/尾各 8%
        tp = (int)(imgH * 0.08f);
        hp = (int)(imgH * 0.08f);
    }
    if (tp < 0) tp = 0;
    if (hp < 0) hp = 0;
    if (tp + hp > (int)imgH - 1) {     // 防御：头尾不能把身体挤成负数
        int sum = tp + hp;
        tp = (int)((long long)tp * ((int)imgH - 1) / (sum > 0 ? sum : 1));
        hp = (int)imgH - 1 - tp;
    }
    // v17：取按目标宽度预缩放好的整张 hold 缓存（只在宽度变化时重采样一次）
    int iw = (int)floor(w + 0.5f);
    if (iw < 1) iw = 1;
    int scaledH = (int)floor(imgH * iw / imgW + 0.5f);
    if (scaledH < 2) scaledH = 2;
    Gdiplus::Bitmap* cached = GetScaledTex(holdTex, iw, scaledH);
    if (!cached) return;
    float sc = (float)scaledH / imgH;
    float tailHs = tp * sc, headHs = hp * sc, bodyHs = (float)scaledH - tailHs - headHs;
    float length = fabsf(ty - hy);
    int dir = (length <= 0.0001f) ? (zeroDir < 0 ? -1 : 1) : (ty < hy ? 1 : -1);
    Gdiplus::Graphics own(dc);
    Gdiplus::Graphics& gr = g_batch ? *g_batch : own;
    bool ownGr = (g_batch == nullptr);
    if (ownGr) {
        gr.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
        gr.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        gr.SetCompositingMode(Gdiplus::CompositingModeSourceOver);
        gr.SetCompositingQuality(Gdiplus::CompositingQualityHighSpeed);
    }
    gr.ResetTransform();
    gr.TranslateTransform(originX, originY);
    if (fabsf(deg) > 0.01f) gr.RotateTransform(deg);
    gr.TranslateTransform(hx, hy);
    gr.ScaleTransform(1.0f, (float)dir);
    Gdiplus::ImageAttributes ia;
    MakeAlphaIA(ia, alpha);
    float fw = (float)iw;
    // 1) 身体：预缩放图的中间段，目标高度 = length（只有身体沿长条方向拉伸）
    if (length > 0.2f && bodyHs > 0.01f) {
        Gdiplus::RectF dst(-fw * 0.5f, -length, fw, length);
        gr.DrawImage(cached, dst, 0.0f, tailHs, fw, bodyHs, Gdiplus::UnitPixel, &ia);
    }
    // 2) 尾段：预缩放图顶部 tailHs，1:1 贴，贴在 -length 之外
    if (tp > 0 && tailHs > 0.01f) {
        Gdiplus::RectF dst(-fw * 0.5f, -length - tailHs, fw, tailHs);
        gr.DrawImage(cached, dst, 0.0f, 0.0f, fw, tailHs, Gdiplus::UnitPixel, &ia);
    }
    // 3) 头段：预缩放图底部 headHs，1:1 贴，上边缘对齐音符位置
    if (showHead && hp > 0 && headHs > 0.01f) {
        Gdiplus::RectF dst(-fw * 0.5f, 0.0f, fw, headHs);
        gr.DrawImage(cached, dst, 0.0f, (float)scaledH - headHs, fw, headHs, Gdiplus::UnitPixel, &ia);
    }
    if (ownGr) gr.Flush(Gdiplus::FlushIntentionSync);
}

void SkinDrawHoldHead(HDC dc, float cx, float cy, float w, float alpha, float deg, int headPx) {
    if (!SkinHas(SKIN_HOLD) || w <= 0.2f || alpha <= 0.002f) return;
    if (alpha > 1.0f) alpha = 1.0f;
    Gdiplus::Bitmap* img = g_tex[SKIN_HOLD];
    float imgW = (float)img->GetWidth(), imgH = (float)img->GetHeight();
    if (imgW <= 0.5f || imgH <= 0.5f) return;
    int hp = headPx;
    if (hp <= 0) hp = (int)(imgH * 0.08f);
    if (hp > (int)imgH) hp = (int)imgH;
    float h = w * hp / imgW;           // 头段：取贴图底部 hp 行，等比缩放（居中）
    Gdiplus::Graphics gr(dc);
    gr.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
    gr.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    gr.SetCompositingMode(Gdiplus::CompositingModeSourceOver);
    gr.SetCompositingQuality(Gdiplus::CompositingQualityHighQuality);
    gr.TranslateTransform(cx, cy);
    if (fabs(deg) > 0.01f) gr.RotateTransform(deg);
    Gdiplus::ImageAttributes ia;
    MakeAlphaIA(ia, alpha);
    Gdiplus::RectF dst(-w * 0.5f, -h * 0.5f, w, h);
    gr.DrawImage(img, dst, 0.0f, imgH - (float)hp, imgW, (float)hp, Gdiplus::UnitPixel, &ia);
    gr.Flush(Gdiplus::FlushIntentionSync);
}

// ---------------------------------------------------------------- 曲绘背景
bool BgLoad(const std::wstring& path) {
    EnsureGdiplus();
    BgUnload();
    if (!g_gdipOn || path.empty()) return false;
    Gdiplus::Bitmap* b = TryLoadPng(path);
    if (!b) return false;
    g_bg = b;
    g_bgGen++;
    return true;
}

void BgUnload() {
    ClearBgCache();
    if (g_bg) { delete g_bg; g_bg = nullptr; g_bgGen++; }
}

bool BgLoaded() { return g_bg != nullptr; }

int SkinGeneration() { return g_skinGen; }
int BgGeneration() { return g_bgGen; }

static bool ReadBitmapPixels(Gdiplus::Bitmap* bmp, std::vector<unsigned char>& bgra, int& w, int& h) {
    if (!bmp) return false;
    w = (int)bmp->GetWidth(); h = (int)bmp->GetHeight();
    if (w <= 0 || h <= 0) return false;
    Gdiplus::Rect rect(0, 0, w, h);
    Gdiplus::BitmapData bd;
    memset(&bd, 0, sizeof(bd));
    if (bmp->LockBits(&rect, Gdiplus::ImageLockModeRead, PixelFormat32bppPARGB, &bd) == Gdiplus::Ok) {
        bgra.resize((size_t)w * h * 4);
        for (int y = 0; y < h; y++) {
            const unsigned char* src = (const unsigned char*)bd.Scan0 + (ptrdiff_t)y * bd.Stride;
            memcpy(&bgra[(size_t)y * w * 4], src, (size_t)w * 4);
        }
        bmp->UnlockBits(&bd);
        return true;
    }
    // 某些 PNG 不能直接转换到 PARGB：退回 ARGB 并手动预乘
    memset(&bd, 0, sizeof(bd));
    if (bmp->LockBits(&rect, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &bd) != Gdiplus::Ok) return false;
    bgra.resize((size_t)w * h * 4);
    for (int y = 0; y < h; y++) {
        const unsigned char* src = (const unsigned char*)bd.Scan0 + (ptrdiff_t)y * bd.Stride;
        unsigned char* dst = &bgra[(size_t)y * w * 4];
        for (int x = 0; x < w; x++) {
            unsigned int a = src[x * 4 + 3];
            dst[x * 4 + 0] = (unsigned char)((src[x * 4 + 0] * a + 127) / 255);
            dst[x * 4 + 1] = (unsigned char)((src[x * 4 + 1] * a + 127) / 255);
            dst[x * 4 + 2] = (unsigned char)((src[x * 4 + 2] * a + 127) / 255);
            dst[x * 4 + 3] = (unsigned char)a;
        }
    }
    bmp->UnlockBits(&bd);
    return true;
}

bool SkinReadPixels(SkinTex t, std::vector<unsigned char>& bgra, int& w, int& h) {
    w = h = 0;
    if (!SkinHas(t)) return false;
    return ReadBitmapPixels(g_tex[t], bgra, w, h);
}

bool BgReadPixels(std::vector<unsigned char>& bgra, int& w, int& h) {
    w = h = 0;
    if (!g_bg) return false;
    return ReadBitmapPixels(g_bg, bgra, w, h);
}

void BgDraw(HDC dc, int x, int y, int w, int h) {
    if (!g_bg || w <= 0 || h <= 0) return;
    float iw = (float)g_bg->GetWidth(), ih = (float)g_bg->GetHeight();
    if (iw <= 0 || ih <= 0) return;
    // v17：cover 裁切 + 缩放结果按尺寸缓存，每帧直接 1:1 贴缓存位图
    if (!g_bgCacheDC || !g_bgCacheHB || g_bgCacheW != w || g_bgCacheH != h) {
        ClearBgCache();
        HDC scr = GetDC(nullptr);
        g_bgCacheDC = CreateCompatibleDC(scr);
        g_bgCacheHB = CreateCompatibleBitmap(scr, w, h);
        ReleaseDC(nullptr, scr);
        if (!g_bgCacheDC || !g_bgCacheHB) { ClearBgCache(); return; }
        g_bgCacheOldHB = (HBITMAP)SelectObject(g_bgCacheDC, g_bgCacheHB);
        float scale = std::max((float)w / iw, (float)h / ih);
        float srcW = (float)w / scale, srcH = (float)h / scale;
        float sx = (iw - srcW) * 0.5f, sy = (ih - srcH) * 0.5f;
        {
            // 游玩背景：与 Phira 一致，单张封面图作为背景时先重度模糊（缩小再放大）并压暗、按画布居中裁切
            int sw = w / 24, sh = h / 24;
            if (sw < 8) sw = 8;
            if (sh < 8) sh = 8;
            Gdiplus::Bitmap small(sw, sh, PixelFormat32bppPARGB);
            {
                Gdiplus::Graphics gs(&small);
                gs.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
                gs.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
                Gdiplus::RectF sd(0.0f, 0.0f, (float)sw, (float)sh);
                gs.DrawImage(g_bg, sd, sx, sy, srcW, srcH, Gdiplus::UnitPixel);
                gs.Flush(Gdiplus::FlushIntentionSync);
            }
            Gdiplus::Graphics g(g_bgCacheDC);
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
            Gdiplus::RectF dst(0.0f, 0.0f, (float)w, (float)h);
            g.DrawImage(&small, dst);
            Gdiplus::SolidBrush dim(Gdiplus::Color(165, 0, 0, 0));
            g.FillRectangle(&dim, dst);
            g.Flush(Gdiplus::FlushIntentionSync);
        }
        g_bgCacheW = w;
        g_bgCacheH = h;
    }
    BitBlt(dc, x, y, w, h, g_bgCacheDC, 0, 0, SRCCOPY);
}