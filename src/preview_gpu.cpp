// ============================================================================
//  preview_gpu.cpp — 预览区 Direct3D 11 加速渲染
//  - 动态加载 d3d11.dll / d3dcompiler_*.dll，不引入额外导入库；
//  - 优先硬件 D3D11（FL 11.0 / 10.1 / 10.0），失败再试 WARP，再失败由调用方回退 GDI+；
//  - 所有背景、判定线、音符（含 Hold 三段）、命中帧动画与四向粒子在 GPU 上合成到
//    离屏纹理，最后一整帧回读贴进窗口 DC（CPU 只做一次内存拷贝 + 文字 HUD）。
// ============================================================================
#include "preview_gpu.h"
#include "noteskin.h"

#include <d3d11.h>
#include <cmath>
#include <cstring>
#include <vector>

#ifndef D3DCOMPILE_OPTIMIZATION_LEVEL3
#define D3DCOMPILE_OPTIMIZATION_LEVEL3 0x8000
#endif

typedef HRESULT (WINAPI *PFN_D3D11_CREATE_DEVICE_LOCAL)(
    void* /*IDXGIAdapter*/, D3D_DRIVER_TYPE, HMODULE, UINT,
    const D3D_FEATURE_LEVEL*, UINT, UINT, ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);
typedef HRESULT (WINAPI *PFN_D3DCOMPILE_LOCAL)(
    LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR,
    UINT, UINT, ID3DBlob**, ID3DBlob**);

static const int PG_TEX_WHITE = 11;   // 纯白占位（0..10 是 SkinTex，12/13 保留给背景/叠加层）
static const int PG_TEX_BG = 12;
static const int PG_TEX_OVERLAY = 13;
static const int PG_TEX_COUNT = 14;
static const int PG_MAX_VERTS = 32768;

struct PGpuVert {
    float x, y, u, v;
    float r, g, b, a;
};
struct PGpuCmd { int start, count, tex; };

static HMODULE g_d3d11Dll = nullptr, g_d3dcompDll = nullptr;
static PFN_D3D11_CREATE_DEVICE_LOCAL g_pCreateDevice = nullptr;
static PFN_D3DCOMPILE_LOCAL g_pD3DCompile = nullptr;

static ID3D11Device* g_dev = nullptr;
static ID3D11DeviceContext* g_ctx = nullptr;
static ID3D11VertexShader* g_vs = nullptr;
static ID3D11PixelShader* g_ps = nullptr;
static ID3D11InputLayout* g_il = nullptr;
static ID3D11Buffer* g_vb = nullptr;
static ID3D11SamplerState* g_sampler = nullptr;
static ID3D11BlendState* g_blend = nullptr;
static ID3D11RasterizerState* g_rast = nullptr;
static ID3D11DepthStencilState* g_dss = nullptr;
static ID3D11Texture2D* g_rt = nullptr;
static ID3D11RenderTargetView* g_rtv = nullptr;
static ID3D11Texture2D* g_staging = nullptr;
static int g_rtW = 0, g_rtH = 0;

static ID3D11ShaderResourceView* g_srv[PG_TEX_COUNT] = {nullptr};
static ID3D11Texture2D* g_overlayTex = nullptr;
static int g_texW[PG_TEX_COUNT] = {0};
static int g_texH[PG_TEX_COUNT] = {0};
static int g_skinGenLoaded = -987654321;
static int g_bgGenLoaded = -987654321;

static bool g_tried = false;
static bool g_ok = false;
static bool g_hardware = false;

static int g_w = 0, g_h = 0;
static std::vector<PGpuVert> g_verts;
static std::vector<PGpuCmd> g_cmds;
static int g_curTex = -1;
static int g_curStart = 0;
static std::vector<unsigned char> g_readback;

static const char* kShaderVS =
    "struct VSIn { float2 p : POSITION; float2 t : TEXCOORD; float4 c : COLOR; };\n"
    "struct VSOut { float4 p : SV_POSITION; float2 t : TEXCOORD; float4 c : COLOR; };\n"
    "VSOut main(VSIn i) { VSOut o; o.p = float4(i.p, 0.0, 1.0); o.t = i.t; o.c = i.c; return o; }\n";
static const char* kShaderPS =
    "Texture2D tx : register(t0);\n"
    "SamplerState sm : register(s0);\n"
    "struct PSIn { float4 p : SV_POSITION; float2 t : TEXCOORD; float4 c : COLOR; };\n"
    "float4 main(PSIn i) : SV_Target {\n"
    "    float4 t = tx.Sample(sm, i.t);\n"
    "    return float4(t.rgb * i.c.rgb * i.c.a, t.a * i.c.a);\n"
    "}\n";

static void ReleaseSrv(int slot) {
    if (slot < 0 || slot >= PG_TEX_COUNT) return;
    if (g_srv[slot]) { g_srv[slot]->Release(); g_srv[slot] = nullptr; }
    g_texW[slot] = 0; g_texH[slot] = 0;
}

static bool CompileStage(const char* src, const char* entry, const char* target, ID3DBlob** out) {
    if (!g_pD3DCompile) return false;
    ID3DBlob* err = nullptr;
    HRESULT hr = g_pD3DCompile(src, strlen(src), "preview_gpu", nullptr, nullptr, entry, target,
                               D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, out, &err);
    if (err) err->Release();
    return SUCCEEDED(hr) && out && *out;
}

static bool CreateGpuTex(int slot, const unsigned char* pix, int w, int h) {
    if (!g_dev || !g_ctx || slot < 0 || slot >= PG_TEX_COUNT || w <= 0 || h <= 0 || !pix) return false;
    ReleaseSrv(slot);
    D3D11_TEXTURE2D_DESC td;
    memset(&td, 0, sizeof(td));
    td.Width = (UINT)w; td.Height = (UINT)h;
    td.MipLevels = 0; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    D3D11_SUBRESOURCE_DATA sd;
    memset(&sd, 0, sizeof(sd));
    sd.pSysMem = pix; sd.SysMemPitch = (UINT)(w * 4);
    ID3D11Texture2D* tex = nullptr;
    bool mip = true;
    HRESULT hr = g_dev->CreateTexture2D(&td, &sd, &tex);
    if (FAILED(hr) || !tex) {
        // 老驱动/特殊尺寸：退回单级纹理
        mip = false;
        td.MipLevels = 1;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        td.MiscFlags = 0;
        tex = nullptr;
        hr = g_dev->CreateTexture2D(&td, &sd, &tex);
        if (FAILED(hr) || !tex) return false;
    }
    D3D11_SHADER_RESOURCE_VIEW_DESC sv;
    memset(&sv, 0, sizeof(sv));
    sv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sv.Texture2D.MostDetailedMip = 0;
    sv.Texture2D.MipLevels = mip ? (UINT)-1 : 1;
    ID3D11ShaderResourceView* srv = nullptr;
    hr = g_dev->CreateShaderResourceView(tex, &sv, &srv);
    tex->Release();
    if (FAILED(hr) || !srv) return false;
    if (mip) g_ctx->GenerateMips(srv);
    g_srv[slot] = srv;
    g_texW[slot] = w; g_texH[slot] = h;
    return true;
}

static bool EnsureTarget(int w, int h) {
    if (g_rt && g_rtv && g_staging && g_rtW == w && g_rtH == h) return true;
    if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
    if (g_rt) { g_rt->Release(); g_rt = nullptr; }
    if (g_staging) { g_staging->Release(); g_staging = nullptr; }
    g_rtW = g_rtH = 0;
    D3D11_TEXTURE2D_DESC td;
    memset(&td, 0, sizeof(td));
    td.Width = (UINT)w; td.Height = (UINT)h;
    td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(g_dev->CreateTexture2D(&td, nullptr, &g_rt)) || !g_rt) return false;
    if (FAILED(g_dev->CreateRenderTargetView(g_rt, nullptr, &g_rtv)) || !g_rtv) return false;
    D3D11_TEXTURE2D_DESC sd = td;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    sd.MipLevels = 1;
    if (FAILED(g_dev->CreateTexture2D(&sd, nullptr, &g_staging)) || !g_staging) return false;
    g_rtW = w; g_rtH = h;
    return true;
}

static bool InitGpuOnce() {
    if (g_tried) return g_ok;
    g_tried = true;
    g_d3d11Dll = LoadLibraryW(L"d3d11.dll");
    if (!g_d3d11Dll) return false;
    g_pCreateDevice = (PFN_D3D11_CREATE_DEVICE_LOCAL)GetProcAddress(g_d3d11Dll, "D3D11CreateDevice");
    if (!g_pCreateDevice) return false;
    const wchar_t* comps[] = { L"d3dcompiler_47.dll", L"d3dcompiler_46.dll", L"d3dcompiler_43.dll" };
    for (int i = 0; i < 3 && !g_pD3DCompile; i++) {
        g_d3dcompDll = LoadLibraryW(comps[i]);
        if (g_d3dcompDll) g_pD3DCompile = (PFN_D3DCOMPILE_LOCAL)GetProcAddress(g_d3dcompDll, "D3DCompile");
    }
    if (!g_pD3DCompile) return false;

    D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    D3D_DRIVER_TYPE types[] = { D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP };
    D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_10_0;
    int picked = -1;
    for (int t = 0; t < 2 && !g_dev; t++) {
        for (int i = 0; i < 3 && !g_dev; i++) {
            HRESULT hr = g_pCreateDevice(nullptr, types[t], nullptr, 0, &levels[i], 1, D3D11_SDK_VERSION,
                                         &g_dev, &got, &g_ctx);
            if (SUCCEEDED(hr) && g_dev && g_ctx) { picked = t; break; }
            if (g_dev) { g_dev->Release(); g_dev = nullptr; }
            if (g_ctx) { g_ctx->Release(); g_ctx = nullptr; }
        }
    }
    if (!g_dev || !g_ctx || picked < 0) return false;
    g_hardware = (picked == 0);

    ID3DBlob* vsb = nullptr;
    ID3DBlob* psb = nullptr;
    if (!CompileStage(kShaderVS, "main", "vs_4_0", &vsb)) return false;
    if (!CompileStage(kShaderPS, "main", "ps_4_0", &psb)) { vsb->Release(); return false; }
    HRESULT hr = g_dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &g_vs);
    if (SUCCEEDED(hr)) hr = g_dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &g_ps);
    D3D11_INPUT_ELEMENT_DESC elems[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 }
    };
    if (SUCCEEDED(hr))
        hr = g_dev->CreateInputLayout(elems, 3, vsb->GetBufferPointer(), vsb->GetBufferSize(), &g_il);
    vsb->Release(); psb->Release();
    if (FAILED(hr) || !g_vs || !g_ps || !g_il) return false;

    D3D11_BUFFER_DESC bd;
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = PG_MAX_VERTS * sizeof(PGpuVert);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(g_dev->CreateBuffer(&bd, nullptr, &g_vb)) || !g_vb) return false;

    D3D11_SAMPLER_DESC smd;
    memset(&smd, 0, sizeof(smd));
    smd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    smd.AddressU = smd.AddressV = smd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    smd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    smd.MinLOD = 0; smd.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(g_dev->CreateSamplerState(&smd, &g_sampler)) || !g_sampler) return false;

    D3D11_BLEND_DESC bsd;
    memset(&bsd, 0, sizeof(bsd));
    bsd.RenderTarget[0].BlendEnable = TRUE;
    bsd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    bsd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bsd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bsd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bsd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bsd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bsd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(g_dev->CreateBlendState(&bsd, &g_blend)) || !g_blend) return false;

    D3D11_RASTERIZER_DESC rsd;
    memset(&rsd, 0, sizeof(rsd));
    rsd.FillMode = D3D11_FILL_SOLID;
    rsd.CullMode = D3D11_CULL_NONE;
    rsd.DepthClipEnable = TRUE;
    if (FAILED(g_dev->CreateRasterizerState(&rsd, &g_rast)) || !g_rast) return false;

    D3D11_DEPTH_STENCIL_DESC dsd;
    memset(&dsd, 0, sizeof(dsd));
    dsd.DepthEnable = FALSE;
    dsd.StencilEnable = FALSE;
    if (FAILED(g_dev->CreateDepthStencilState(&dsd, &g_dss)) || !g_dss) return false;

    unsigned char white[4] = { 255, 255, 255, 255 };
    if (!CreateGpuTex(PG_TEX_WHITE, white, 1, 1)) return false;
    g_verts.reserve((size_t)PG_MAX_VERTS);
    g_cmds.reserve(512);
    g_ok = true;
    return true;
}

static void SyncTextures() {
    if (!g_ok) return;
    int sg = SkinGeneration();
    if (g_skinGenLoaded != sg) {
        for (int i = 0; i < SKIN_COUNT; i++) {
            if (!SkinHas((SkinTex)i)) { ReleaseSrv(i); continue; }
            std::vector<unsigned char> pix;
            int w = 0, h = 0;
            if (SkinReadPixels((SkinTex)i, pix, w, h)) CreateGpuTex(i, pix.data(), w, h);
            else ReleaseSrv(i);
        }
        g_skinGenLoaded = SkinGeneration();
    }
    int bg = BgGeneration();
    if (g_bgGenLoaded != bg) {
        ReleaseSrv(PG_TEX_BG);
        if (BgLoaded()) {
            std::vector<unsigned char> pix;
            int w = 0, h = 0;
            if (BgReadPixels(pix, w, h)) CreateGpuTex(PG_TEX_BG, pix.data(), w, h);
        }
        g_bgGenLoaded = BgGeneration();
    }
}

static void FlushRun() {
    if (g_curTex >= 0 && (int)g_verts.size() > g_curStart) {
        PGpuCmd c;
        c.start = g_curStart; c.count = (int)g_verts.size() - g_curStart; c.tex = g_curTex;
        g_cmds.push_back(c);
    }
    g_curStart = (int)g_verts.size();
}
static void UseTex(int tex) {
    if (g_curTex != tex) {
        FlushRun();
        g_curTex = tex;
        g_curStart = (int)g_verts.size();
    }
}

// corners 顺序 TL, TR, BR, BL
static void AddQuadRaw(int tex, const float* xs, const float* ys, const float* us, const float* vs,
                       float r, float g, float b, float a) {
    if ((int)g_verts.size() + 6 > PG_MAX_VERTS) return;
    UseTex(tex);
    float invW = g_w > 0 ? 2.0f / (float)g_w : 0.0f;
    float invH = g_h > 0 ? 2.0f / (float)g_h : 0.0f;
    PGpuVert v[4];
    for (int i = 0; i < 4; i++) {
        v[i].x = xs[i] * invW - 1.0f;
        v[i].y = 1.0f - ys[i] * invH;
        v[i].u = us[i]; v[i].v = vs[i];
        v[i].r = r; v[i].g = g; v[i].b = b; v[i].a = a;
    }
    static const int order[6] = { 0, 1, 2, 0, 2, 3 };
    for (int i = 0; i < 6; i++) g_verts.push_back(v[order[i]]);
}

bool PreviewGpuBegin(int w, int h) {
    if (w < 4 || h < 4) return false;
    if (!InitGpuOnce()) return false;
    if (!EnsureTarget(w, h)) { g_ok = false; return false; }
    SyncTextures();
    g_w = w; g_h = h;
    g_verts.clear(); g_cmds.clear();
    g_curTex = -1; g_curStart = 0;

    g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
    D3D11_VIEWPORT vp;
    memset(&vp, 0, sizeof(vp));
    vp.TopLeftX = 0; vp.TopLeftY = 0;
    vp.Width = (float)w; vp.Height = (float)h;
    vp.MinDepth = 0.0f; vp.MaxDepth = 1.0f;
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->RSSetState(g_rast);
    float blendFactor[4] = { 0, 0, 0, 0 };
    g_ctx->OMSetBlendState(g_blend, blendFactor, 0xFFFFFFFF);
    g_ctx->OMSetDepthStencilState(g_dss, 0);
    g_ctx->VSSetShader(g_vs, nullptr, 0);
    g_ctx->PSSetShader(g_ps, nullptr, 0);
    g_ctx->IASetInputLayout(g_il);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->PSSetSamplers(0, 1, &g_sampler);
    float clearCol[4] = { 18.0f / 255.0f, 20.0f / 255.0f, 27.0f / 255.0f, 1.0f };
    g_ctx->ClearRenderTargetView(g_rtv, clearCol);
    return true;
}

void PreviewGpuBackground() {
    if (!g_ok || !g_srv[PG_TEX_BG] || g_texW[PG_TEX_BG] <= 0 || g_texH[PG_TEX_BG] <= 0) return;
    float iw = (float)g_texW[PG_TEX_BG], ih = (float)g_texH[PG_TEX_BG];
    float w = (float)g_w, h = (float)g_h;
    float scale = w / iw > h / ih ? w / iw : h / ih;
    if (scale <= 1e-6f) return;
    float srcW = w / scale, srcH = h / scale;
    float u0 = (iw - srcW) * 0.5f / iw, u1 = u0 + srcW / iw;
    float v0 = (ih - srcH) * 0.5f / ih, v1 = v0 + srcH / ih;
    float xs[4] = { 0.0f, w, w, 0.0f };
    float ys[4] = { 0.0f, 0.0f, h, h };
    float us[4] = { u0, u1, u1, u0 };
    float vs[4] = { v0, v0, v1, v1 };
    // 预览背景压暗：与旧版 GDI+ 预览的黑色蒙版强度一致（约 0.36），避免亮背景干扰读谱
    float dim = 0.36f;
    AddQuadRaw(PG_TEX_BG, xs, ys, us, vs, dim, dim, dim, 1.0f);
}

void PreviewGpuLine(float x1, float y1, float x2, float y2, float thick, float r, float g, float b, float a) {
    if (!g_ok || a <= 0.002f || thick <= 0.01f) return;
    float dx = x2 - x1, dy = y2 - y1;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 1e-4f) return;
    float nx = -dy / len * thick * 0.5f, ny = dx / len * thick * 0.5f;
    float xs[4] = { x1 + nx, x1 - nx, x2 - nx, x2 + nx };
    float ys[4] = { y1 + ny, y1 - ny, y2 - ny, y2 + ny };
    float us[4] = { 0, 0, 0, 0 }, vs[4] = { 0, 0, 0, 0 };
    AddQuadRaw(PG_TEX_WHITE, xs, ys, us, vs, r, g, b, a);
}

void PreviewGpuRect(float x0, float y0, float x1, float y1, float r, float g, float b, float a) {
    if (!g_ok || a <= 0.002f) return;
    float xs[4] = { x0, x1, x1, x0 };
    float ys[4] = { y0, y0, y1, y1 };
    float us[4] = { 0, 0, 0, 0 }, vs[4] = { 0, 0, 0, 0 };
    AddQuadRaw(PG_TEX_WHITE, xs, ys, us, vs, r, g, b, a);
}

void PreviewGpuSubSprite(int tex, float cx, float cy, float w, float h, float deg,
                         float u0, float v0, float u1, float v1, float r, float g, float b, float a) {
    if (!g_ok || tex < 0 || tex >= PG_TEX_COUNT || !g_srv[tex] || w <= 0.2f || h <= 0.2f || a <= 0.002f) return;
    float rad = deg * 0.017453292519943295f;
    float cs = cosf(rad), sn = sinf(rad);
    float lx[4] = { -w * 0.5f, w * 0.5f, w * 0.5f, -w * 0.5f };
    float ly[4] = { -h * 0.5f, -h * 0.5f, h * 0.5f, h * 0.5f };
    float xs[4], ys[4];
    for (int i = 0; i < 4; i++) {
        xs[i] = cx + lx[i] * cs - ly[i] * sn;
        ys[i] = cy + lx[i] * sn + ly[i] * cs;
    }
    float us[4] = { u0, u1, u1, u0 };
    float vs[4] = { v0, v0, v1, v1 };
    AddQuadRaw(tex, xs, ys, us, vs, r, g, b, a);
}

void PreviewGpuQuad(int tex, const float xs[4], const float ys[4], float r, float g, float b, float a) {
    int t = (tex < 0) ? PG_TEX_WHITE : tex;   // tex=-1：纯色四边形
    if (!g_ok || t < 0 || t >= PG_TEX_COUNT || !g_srv[t] || a <= 0.002f) return;
    float us[4] = { 0, 1, 1, 0 };
    float vs[4] = { 1, 1, 0, 0 };
    AddQuadRaw(t, xs, ys, us, vs, r, g, b, a);
}

void PreviewGpuOverlay(const unsigned char* premulBGRA, int w, int h) {
    if (!g_ok || !g_dev || !g_ctx || !premulBGRA || w <= 0 || h <= 0) return;
    if (!g_overlayTex || g_texW[PG_TEX_OVERLAY] != w || g_texH[PG_TEX_OVERLAY] != h) {
        ReleaseSrv(PG_TEX_OVERLAY);
        if (g_overlayTex) { g_overlayTex->Release(); g_overlayTex = nullptr; }
        D3D11_TEXTURE2D_DESC td;
        memset(&td, 0, sizeof(td));
        td.Width = (UINT)w; td.Height = (UINT)h;
        td.MipLevels = 1; td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DYNAMIC;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(g_dev->CreateTexture2D(&td, nullptr, &g_overlayTex)) || !g_overlayTex) return;
        D3D11_SHADER_RESOURCE_VIEW_DESC sv;
        memset(&sv, 0, sizeof(sv));
        sv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sv.Texture2D.MostDetailedMip = 0;
        sv.Texture2D.MipLevels = 1;
        ID3D11ShaderResourceView* srv = nullptr;
        if (FAILED(g_dev->CreateShaderResourceView(g_overlayTex, &sv, &srv)) || !srv) {
            g_overlayTex->Release(); g_overlayTex = nullptr; return;
        }
        g_srv[PG_TEX_OVERLAY] = srv;
        g_texW[PG_TEX_OVERLAY] = w;
        g_texH[PG_TEX_OVERLAY] = h;
    }
    D3D11_MAPPED_SUBRESOURCE mp;
    memset(&mp, 0, sizeof(mp));
    if (FAILED(g_ctx->Map(g_overlayTex, 0, D3D11_MAP_WRITE_DISCARD, 0, &mp)) || !mp.pData) return;
    for (int y = 0; y < h; y++) {
        memcpy((unsigned char*)mp.pData + (size_t)y * mp.RowPitch,
               premulBGRA + (size_t)y * w * 4, (size_t)w * 4);
    }
    g_ctx->Unmap(g_overlayTex, 0);
    float xs[4] = { 0.0f, (float)g_w, (float)g_w, 0.0f };
    float ys[4] = { 0.0f, 0.0f, (float)g_h, (float)g_h };
    float us[4] = { 0.0f, 1.0f, 1.0f, 0.0f };
    float vs[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    AddQuadRaw(PG_TEX_OVERLAY, xs, ys, us, vs, 1.0f, 1.0f, 1.0f, 1.0f);
}

void PreviewGpuSprite(int tex, float cx, float cy, float w, float h, float deg, float alpha) {
    PreviewGpuSubSprite(tex, cx, cy, w, h, deg, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, alpha);
}

static void AddHoldQuad(int tex, float ox, float oy, float deg, float hx, float hy, int dir,
                        float x0, float y0, float x1, float y1,
                        float u0, float v0, float u1, float v1, float alpha) {
    float rad = deg * 0.017453292519943295f;
    float cs = cosf(rad), sn = sinf(rad);
    float lx[4] = { x0, x1, x1, x0 };
    float ly[4] = { y0, y0, y1, y1 };
    float xs[4], ys[4];
    for (int i = 0; i < 4; i++) {
        float px = hx + lx[i];
        float py = hy + ly[i] * (float)dir;
        xs[i] = ox + px * cs - py * sn;
        ys[i] = oy + px * sn + py * cs;
    }
    float us[4] = { u0, u1, u1, u0 };
    float vs[4] = { v0, v0, v1, v1 };
    AddQuadRaw(tex, xs, ys, us, vs, 1.0f, 1.0f, 1.0f, alpha);
}

void PreviewGpuHold(float originX, float originY, float deg, float hx, float hy, float tx, float ty, float w,
                    float alpha, int tailPx, int headPx, bool showHead, int zeroDir, int tex) {
    if (!g_ok || tex < 0 || tex >= SKIN_COUNT || !g_srv[tex] || w <= 0.2f || alpha <= 0.002f) return;
    if (alpha > 1.0f) alpha = 1.0f;
    int imgW = g_texW[tex], imgH = g_texH[tex];
    if (imgW <= 0 || imgH <= 0) return;
    int tp = tailPx, hp = headPx;
    if (tp <= 0 && hp <= 0) {
        tp = (int)(imgH * 0.08f);
        hp = (int)(imgH * 0.08f);
    }
    if (tp < 0) tp = 0;
    if (hp < 0) hp = 0;
    if (tp + hp > imgH - 1) {
        int sum = tp + hp;
        tp = (int)((long long)tp * (imgH - 1) / (sum > 0 ? sum : 1));
        hp = imgH - 1 - tp;
    }
    float scale = w / (float)imgW;
    float tailHs = (float)tp * scale, headHs = (float)hp * scale;
    float bodyHs = (float)imgH * scale - tailHs - headHs;
    float length = fabsf(ty - hy);
    int dir = (length <= 0.0001f) ? (zeroDir < 0 ? -1 : 1) : (ty < hy ? 1 : -1);
    float vTail = (float)tp / (float)imgH;
    float vHead = (float)(imgH - hp) / (float)imgH;
    float halfW = w * 0.5f;
    if (length > 0.2f && bodyHs > 0.01f) {
        AddHoldQuad(tex, originX, originY, deg, hx, hy, dir,
                    -halfW, -length, halfW, 0.0f, 0.0f, vTail, 1.0f, vHead, alpha);
    }
    if (tp > 0 && tailHs > 0.01f) {
        AddHoldQuad(tex, originX, originY, deg, hx, hy, dir,
                    -halfW, -length - tailHs, halfW, -length, 0.0f, 0.0f, 1.0f, vTail, alpha);
    }
    if (showHead && hp > 0 && headHs > 0.01f) {
        AddHoldQuad(tex, originX, originY, deg, hx, hy, dir,
                    -halfW, 0.0f, halfW, headHs, 0.0f, vHead, 1.0f, 1.0f, alpha);
    }
}

void PreviewGpuHitEffect(float cx, float cy, float size, float deg, float alpha, double progress, unsigned int seed) {
    if (!g_ok || !g_srv[SKIN_HITFX] || g_skin.hitFxCols < 1 || g_skin.hitFxRows < 1 || size <= 0.5f) return;
    if (progress < 0.0) progress = 0.0;
    if (progress >= 1.0) return;
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;
    int imgW = g_texW[SKIN_HITFX], imgH = g_texH[SKIN_HITFX];
    if (imgW <= 0 || imgH <= 0) return;
    int cols = g_skin.hitFxCols, rows = g_skin.hitFxRows;
    int count = cols * rows;
    if (count < 1) count = 1;
    int fi = (int)floor(progress * count);
    if (fi < 0) fi = 0;
    if (fi >= count) fi = count - 1;
    int col = fi % cols;
    int row = fi / cols;
    float fw = (float)imgW / (float)cols;
    float fh = (float)imgH / (float)rows;
    if (fw > 0.5f && fh > 0.5f) {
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
            float sx = col * fw + 0.5f, sy = row * fh + 0.5f;
            float sw = fw - 1.0f, sh = fh - 1.0f;
            if (sw < 1.0f) { sx = col * fw; sw = fw; }
            if (sh < 1.0f) { sy = row * fh; sh = fh; }
            float degUsed = g_skin.hitFxRotate ? deg : 0.0f;
            PreviewGpuSubSprite(SKIN_HITFX, cx, cy, w, h, degUsed,
                                sx / imgW, sy / imgH, (sx + sw) / imgW, (sy + sh) / imgH,
                                tr, tg, tb, outA);
        }
    }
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
                for (int i = 0; i < 4; i++) {
                    double rnd = sin((double)seed * 12.9898 + (double)i * 78.233) * 43758.5453;
                    double angle = (rnd - floor(rnd)) * 6.283185307179586;
                    float px = (float)(cos(angle) * (double)pbase * 1.1 * amount);
                    float py = (float)(sin(angle) * (double)pbase * 1.1 * amount);
                    float rad = (float)((double)pbase * 0.075 * amount);
                    if (rad < 0.1f) continue;
                    PreviewGpuRect(cx + px - rad, cy + py - rad, cx + px + rad, cy + py + rad,
                                   r8 / 255.0f, g8 / 255.0f, b8 / 255.0f, pa);
                }
            }
        }
    }
}

bool PreviewGpuEnd(HDC dc, int dx, int dy, int w, int h) {
    if (!g_ok || !g_ctx || !g_rt || !g_staging || !g_vb || !dc) return false;
    if (g_curTex >= 0) { FlushRun(); g_curTex = -1; }
    if (!g_verts.empty() && g_cmds.size() > 0) {
        D3D11_MAPPED_SUBRESOURCE mapped;
        memset(&mapped, 0, sizeof(mapped));
        if (SUCCEEDED(g_ctx->Map(g_vb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)) && mapped.pData) {
            memcpy(mapped.pData, g_verts.data(), g_verts.size() * sizeof(PGpuVert));
            g_ctx->Unmap(g_vb, 0);
            UINT stride = sizeof(PGpuVert), offset = 0;
            ID3D11Buffer* vb = g_vb;
            g_ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
            int bound = -1;
            for (size_t i = 0; i < g_cmds.size(); i++) {
                int t = g_cmds[i].tex;
                if (t < 0 || t >= PG_TEX_COUNT || !g_srv[t]) t = PG_TEX_WHITE;
                ID3D11ShaderResourceView* srv = g_srv[t];
                g_ctx->PSSetShaderResources(0, 1, &srv);
                bound = t;
                g_ctx->Draw((UINT)g_cmds[i].count, (UINT)g_cmds[i].start);
            }
            if (bound >= 0) {
                ID3D11ShaderResourceView* nullsrv = nullptr;
                g_ctx->PSSetShaderResources(0, 1, &nullsrv);
            }
        }
    }
    g_ctx->CopyResource(g_staging, g_rt);
    D3D11_MAPPED_SUBRESOURCE sm;
    memset(&sm, 0, sizeof(sm));
    if (FAILED(g_ctx->Map(g_staging, 0, D3D11_MAP_READ, 0, &sm)) || !sm.pData) return false;
    g_readback.resize((size_t)w * h * 4);
    for (int y = 0; y < h; y++) {
        memcpy(&g_readback[(size_t)y * w * 4], (const unsigned char*)sm.pData + (size_t)y * sm.RowPitch, (size_t)w * 4);
    }
    g_ctx->Unmap(g_staging, 0);

    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;     // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    SetDIBitsToDevice(dc, dx, dy, (DWORD)w, (DWORD)h, 0, 0, 0, (UINT)h, g_readback.data(), &bmi, DIB_RGB_COLORS);
    return true;
}

void PreviewGpuShutdown() {
    for (int i = 0; i < PG_TEX_COUNT; i++) ReleaseSrv(i);
    if (g_overlayTex) { g_overlayTex->Release(); g_overlayTex = nullptr; }
    if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
    if (g_rt) { g_rt->Release(); g_rt = nullptr; }
    if (g_staging) { g_staging->Release(); g_staging = nullptr; }
    if (g_vb) { g_vb->Release(); g_vb = nullptr; }
    if (g_sampler) { g_sampler->Release(); g_sampler = nullptr; }
    if (g_blend) { g_blend->Release(); g_blend = nullptr; }
    if (g_rast) { g_rast->Release(); g_rast = nullptr; }
    if (g_dss) { g_dss->Release(); g_dss = nullptr; }
    if (g_il) { g_il->Release(); g_il = nullptr; }
    if (g_vs) { g_vs->Release(); g_vs = nullptr; }
    if (g_ps) { g_ps->Release(); g_ps = nullptr; }
    if (g_ctx) { g_ctx->Release(); g_ctx = nullptr; }
    if (g_dev) { g_dev->Release(); g_dev = nullptr; }
    g_rtW = g_rtH = 0;
    g_ok = false;
}

bool PreviewGpuIsHardware() { return g_ok && g_hardware; }
const wchar_t* PreviewGpuBackendName() {
    if (!g_ok) return L"GDI+";
    return g_hardware ? L"D3D11 GPU" : L"D3D11 WARP";
}