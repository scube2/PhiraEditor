// ============================================================================
//  ui.cpp — 界面布局 + GDI 绘制
//  · 自适应布局（左：判定线列表；中：预览 + 时间轴；右：添加/属性面板）
//  · 输入框与 mp3_analyzer.exe 同款：右对齐、编辑态原地不变、蓝底白字拖选、
//    ▲▼ 步进小方块、编辑态超长左滚
//  · 时间轴：拍尺 + 音符行 + 5 轨事件行（含缓动曲线预览）+ 底部横向滚动条（不呈现音频波形）
//    + 水平滚动条 + 标题栏细框快捷键提示
//  · 预览：音符贴图按原图宽高比绘制（不再上下拉长）
//  · 按钮悬停 ~0.7 s 显示约 10 字功能说明 tooltip
// ============================================================================
#include "app.h"
#include "ui.h"
#include "preview_gpu.h"
#include "blockrender.h"
#include <unordered_map>

// ---------------------------------------------------------------- 颜色与字体（对齐 mp3_analyzer 配色）
static const COLORREF C_BG      = RGB(15, 21, 30);
static const COLORREF C_PANEL   = RGB(19, 26, 37);
static const COLORREF C_PANEL2  = RGB(23, 31, 44);
static const COLORREF C_BORDER  = RGB(38, 52, 68);
static const COLORREF C_TEXT    = RGB(230, 240, 250);
static const COLORREF C_DIM     = RGB(132, 148, 168);
static const COLORREF C_ACCENT  = RGB(96, 165, 250);
static const COLORREF C_ACCENT2 = RGB(255, 214, 120);
static const COLORREF C_BTN     = RGB(32, 43, 58);
static const COLORREF C_BTNH    = RGB(48, 64, 86);
static const COLORREF C_BTNA    = RGB(34, 82, 140);
static const COLORREF C_EDIT    = RGB(14, 19, 27);
static const COLORREF C_WARN    = RGB(255, 140, 110);
static const COLORREF C_EDIT_TXT = RGB(230, 240, 250);
static const COLORREF C_EDIT_ACT = RGB(255, 226, 150);
static const COLORREF C_SELBLUE  = RGB(37, 99, 235);

static HFONT g_fUi = nullptr, g_fB = nullptr, g_fS = nullptr, g_fT = nullptr, g_fXS = nullptr;
static bool g_rpeFontLoaded = false;
static std::wstring g_rpeFontPath;

void InitGdi() {
    if (g_fUi) return;
    // 预览 HUD 字体：与 RPE Next 相同的 RPEGame（文件内族名 cmdysj），仅本进程私有加载
    g_rpeFontPath = ExeDir() + L"\\fonts\\cmdysj.ttf";
    if (GetFileAttributesW(g_rpeFontPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (AddFontResourceExW(g_rpeFontPath.c_str(), FR_PRIVATE, 0) > 0) g_rpeFontLoaded = true;
    }
    g_fUi = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    g_fB = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    g_fS = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    g_fT = CreateFontW(-18, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    g_fXS = CreateFontW(-11, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
}

void ShutdownGdi() {
    if (g_fXS) { DeleteObject(g_fXS); g_fXS = nullptr; }
    if (g_fUi) { DeleteObject(g_fUi); g_fUi = nullptr; }
    if (g_fB) { DeleteObject(g_fB); g_fB = nullptr; }
    if (g_fS) { DeleteObject(g_fS); g_fS = nullptr; }
    if (g_fT) { DeleteObject(g_fT); g_fT = nullptr; }
}

// ---------------------------------------------------------------- 绘图小工具
// GDI 画刷缓存：FillC/FrameC 在 66fps 重绘里调用极多，逐次 CreateSolidBrush 会造成明显卡顿
static std::unordered_map<COLORREF, HBRUSH> g_brushCache;
static HBRUSH CachedBrush(COLORREF c) {
    auto it = g_brushCache.find(c);
    if (it != g_brushCache.end()) return it->second;
    if (g_brushCache.size() > 512) {
        for (auto& kv : g_brushCache) DeleteObject(kv.second);
        g_brushCache.clear();
    }
    HBRUSH b = CreateSolidBrush(c);
    g_brushCache[c] = b;
    return b;
}
static void FillC(HDC dc, const RECT& r, COLORREF c) {
    if (r.right <= r.left || r.bottom <= r.top) return;
    FillRect(dc, &r, CachedBrush(c));
}
static void FrameC(HDC dc, const RECT& r, COLORREF c) {
    if (r.right <= r.left || r.bottom <= r.top) return;
    RECT rr = r;
    FrameRect(dc, &rr, CachedBrush(c));
}
static void RectC(HDC dc, const RECT& r, COLORREF fill, COLORREF frame) {
    FillC(dc, r, fill);
    FrameC(dc, r, frame);
}
static void DrawT(HDC dc, const RECT& r, const std::wstring& s, COLORREF col, UINT fmt, HFONT f) {
    if (s.empty()) return;
    HFONT old = (HFONT)SelectObject(dc, f ? f : g_fUi);
    SetTextColor(dc, col);
    SetBkMode(dc, TRANSPARENT);
    RECT rr = r;
    DrawTextW(dc, s.c_str(), (int)s.size(), &rr, fmt);
    SelectObject(dc, old);
}
// ---- 单行文字超宽时的横向拖动条 ----
// 所有 DrawTextClip 的文本若超出所在矩形，会自动在底部画一条细横条；
// 拖动横条即可左右查看被遮住的完整文字（不改变原来的单行布局）。
struct TextScrollItem {
    u64 key;
    RECT bar;          // 底条实际绘制区域
    RECT hit;          // 放宽后的命中区域
    int thumbL, thumbW, trackL, trackW;
    double maxScroll;
};
static std::vector<TextScrollItem> g_tsItems;
static std::vector<std::pair<u64,double> > g_tsOffsets;
static bool g_tsDrag = false;
static u64 g_tsDragKey = 0;
static int g_tsGrab = 0;
static int g_tsTrackL = 0, g_tsTrackW = 0, g_tsThumbW = 0;
static double g_tsMaxScroll = 0;

static u64 TextScrollKey(const RECT& r, const std::wstring& s) {
    u64 h = 1469598103934665603ULL;
    int v[4] = { r.left, r.top, r.right, r.bottom };
    for (int i = 0; i < 4; i++) {
        u64 x = (u64)(unsigned int)v[i];
        for (int k = 0; k < 4; k++) { h ^= (x & 0xFF); h *= 1099511628211ULL; x >>= 8; }
    }
    for (size_t i = 0; i < s.size(); i++) {
        h ^= (u64)(unsigned short)s[i];
        h *= 1099511628211ULL;
    }
    return h;
}
static double* TextScrollOffsetPtr(u64 key) {
    for (size_t i = 0; i < g_tsOffsets.size(); i++)
        if (g_tsOffsets[i].first == key) return &g_tsOffsets[i].second;
    if (g_tsOffsets.size() > 2048) g_tsOffsets.clear();
    g_tsOffsets.push_back(std::make_pair(key, 0.0));
    return &g_tsOffsets.back().second;
}
static void RegisterTextScroll(const TextScrollItem& it) {
    for (size_t i = 0; i < g_tsItems.size(); i++) {
        if (g_tsItems[i].key == it.key) { g_tsItems[i] = it; return; }
    }
    g_tsItems.push_back(it);
}
static void ClearTextScrollItems() { g_tsItems.clear(); }

// 裁剪到矩形内绘制；超宽时左对齐并可拖动底部横条查看被遮住的部分
static void DrawTextClip(HDC dc, const RECT& r, const std::wstring& s, COLORREF col, UINT fmt, HFONT f) {
    if (s.empty() || r.right <= r.left || r.bottom <= r.top) return;
    HFONT old = (HFONT)SelectObject(dc, f ? f : g_fUi);
    int w = r.right - r.left;
    SIZE sz; sz.cx = 0; sz.cy = 0;
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
    if (!(fmt & DT_SINGLELINE) || sz.cx <= w) {
        SetTextColor(dc, col);
        SetBkMode(dc, TRANSPARENT);
        int saved = SaveDC(dc);
        IntersectClipRect(dc, r.left, r.top, r.right, r.bottom);
        RECT rr = r;
        DrawTextW(dc, s.c_str(), (int)s.size(), &rr, fmt);
        RestoreDC(dc, saved);
        SelectObject(dc, old);
        return;
    }
    // 超宽：记录横条，按当前偏移绘制（保留原矩形高度，底条叠在底部 3px）
    u64 key = TextScrollKey(r, s);
    double* offp = TextScrollOffsetPtr(key);
    double maxS = (double)(sz.cx - w + 6);
    if (*offp < 0) *offp = 0;
    if (*offp > maxS) *offp = maxS;
    double off = *offp;
    SetTextColor(dc, col);
    SetBkMode(dc, TRANSPARENT);
    int saved = SaveDC(dc);
    IntersectClipRect(dc, r.left, r.top, r.right, r.bottom);
    UINT dfmt = DT_SINGLELINE | DT_NOPREFIX | ((fmt & DT_VCENTER) ? DT_VCENTER : DT_TOP);
    RECT tr = { r.left - (int)floor(off + 0.5), r.top, r.left - (int)floor(off + 0.5) + sz.cx + 8, r.bottom };
    DrawTextW(dc, s.c_str(), (int)s.size(), &tr, dfmt);
    RestoreDC(dc, saved);

    RECT bar = { r.left + 2, r.bottom - 4, r.right - 2, r.bottom - 1 };
    if (bar.right - bar.left >= 10) {
        FillC(dc, bar, RGB(20, 29, 41));
        int trackW = bar.right - bar.left;
        int thumbW = (int)floor((double)trackW * (double)w / (double)sz.cx + 0.5);
        if (thumbW < 14) thumbW = 14;
        if (thumbW > trackW) thumbW = trackW;
        double travel = (double)(trackW - thumbW);
        int thumbL = bar.left + (maxS > 0 ? (int)floor(travel * off / maxS + 0.5) : 0);
        RECT thumb = { thumbL, bar.top, thumbL + thumbW, bar.bottom };
        FillC(dc, thumb, (g_tsDrag && g_tsDragKey == key) ? C_ACCENT2 : RGB(92, 134, 190));
        TextScrollItem it;
        it.key = key;
        it.bar = bar;
        it.hit = RECT{ bar.left - 2, bar.top - 4, bar.right + 2, bar.bottom + 4 };
        it.thumbL = thumbL; it.thumbW = thumbW;
        it.trackL = bar.left; it.trackW = trackW; it.maxScroll = maxS;
        RegisterTextScroll(it);
    }
    SelectObject(dc, old);
}

bool TextScrollDragging() { return g_tsDrag; }
bool TextScrollMouseDown(POINT pt) {
    for (int i = (int)g_tsItems.size() - 1; i >= 0; i--) {
        const TextScrollItem& it = g_tsItems[(size_t)i];
        if (pt.x < it.hit.left || pt.x >= it.hit.right || pt.y < it.hit.top || pt.y >= it.hit.bottom) continue;
        g_tsDrag = true;
        g_tsDragKey = it.key;
        g_tsTrackL = it.trackL; g_tsTrackW = it.trackW; g_tsThumbW = it.thumbW;
        g_tsMaxScroll = it.maxScroll;
        if (pt.x >= it.thumbL && pt.x <= it.thumbL + it.thumbW) {
            g_tsGrab = pt.x - it.thumbL;
        } else {
            g_tsGrab = it.thumbW / 2;
        }
        SetCapture(g.hwnd);
        TextScrollMouseMove(pt);
        return true;
    }
    return false;
}
void TextScrollMouseMove(POINT pt) {
    if (!g_tsDrag) return;
    int travel = g_tsTrackW - g_tsThumbW;
    double sc = 0;
    if (travel > 0) {
        int rel = pt.x - g_tsGrab - g_tsTrackL;
        if (rel < 0) rel = 0;
        if (rel > travel) rel = travel;
        sc = g_tsMaxScroll * (double)rel / (double)travel;
    }
    double* offp = TextScrollOffsetPtr(g_tsDragKey);
    if (fabs(*offp - sc) > 1e-9) { *offp = sc; Refresh(); }
}
void TextScrollMouseUp() { g_tsDrag = false; }
// 在矩形内自动换行绘制文字（按像素宽度贪心折行，支持 '\n'），返回绘制结束后的 y 坐标。
// 用于 modal 提示 / 点描述窗口信息等，避免长文字被单行裁掉或压到按钮上。
static int DrawWrapText(HDC dc, const RECT& r, const std::wstring& s, COLORREF col, HFONT f, int lineH) {
    if (s.empty() || r.right <= r.left || r.bottom <= r.top || lineH <= 0) return r.top;
    int saved = SaveDC(dc);
    IntersectClipRect(dc, r.left, r.top, r.right, r.bottom);
    HFONT old = (HFONT)SelectObject(dc, f ? f : g_fUi);
    SetTextColor(dc, col);
    SetBkMode(dc, TRANSPARENT);
    const int maxW = r.right - r.left;
    int y = r.top;
    std::wstring line;
    size_t i = 0;
    auto flush = [&]() {
        if (!line.empty()) TextOutW(dc, r.left, y, line.c_str(), (int)line.size());
        line.clear();
        y += lineH;
    };
    while (i < s.size() && y + lineH <= r.bottom) {
        wchar_t ch = s[i];
        if (ch == L'\n') { flush(); i++; continue; }
        std::wstring test = line;
        test.push_back(ch);
        SIZE sz;
        sz.cx = sz.cy = 0;
        GetTextExtentPoint32W(dc, test.c_str(), (int)test.size(), &sz);
        if (sz.cx > maxW && !line.empty()) {
            flush();
            if (y + lineH > r.bottom) break;
        } else {
            line.push_back(ch);
            i++;
        }
    }
    if (i >= s.size() && !line.empty() && y + lineH <= r.bottom) {
        TextOutW(dc, r.left, y, line.c_str(), (int)line.size());
        y += lineH;
    }
    SelectObject(dc, old);
    RestoreDC(dc, saved);
    return y;
}

static int TextW(HDC dc, const std::wstring& s, HFONT f) {
    HFONT old = (HFONT)SelectObject(dc, f ? f : g_fUi);
    SIZE sz;
    sz.cx = sz.cy = 0;
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
    SelectObject(dc, old);
    return sz.cx;
}

static COLORREF NoteColor(int type) {
    switch (type) {
        case 1: return RGB(80, 170, 255);    // Tap 蓝
        case 2: return RGB(90, 220, 235);    // Hold 青
        case 3: return RGB(255, 110, 120);   // Flick 红
        case 4: return RGB(250, 215, 90);    // Drag 黄
        default: return RGB(160, 160, 160);
    }
}
static COLORREF TrackColor(int t) {
    switch (t) {
        case TR_ALPHA: return RGB(120, 200, 130);
        case TR_MOVEX: return RGB(90, 170, 255);
        case TR_MOVEY: return RGB(110, 220, 220);
        case TR_ROTATE: return RGB(255, 160, 100);
        case TR_SPEED: return RGB(230, 120, 220);
        default: return RGB(160, 160, 160);
    }
}

static Btn& AddB(std::vector<Btn>& v, int id, int x, int y, int w, int h, const wchar_t* label, const wchar_t* tip, bool active = false) {
    Btn b;
    b.r.left = x; b.r.top = y; b.r.right = x + w; b.r.bottom = y + h;
    b.id = id; b.label = label; b.tip = tip; b.active = active;
    v.push_back(b);
    return v.back();
}

// ---------------------------------------------------------------- 右栏布局坐标
struct RightLayout {
    int rx, rw;
    int yCap1, yAdd, yTip1;
    int yCap2, yAct, yAct2, yTip2;
    int yCap3, yEvC, yTip3;
    int yCap4, yLineNav, yLineAct, yLayer, yInfo;
};
static RightLayout RL;

static void ComputeRight() {
    RL.rx = g.rcRight.left + 8;
    RL.rw = g.rcRight.right - g.rcRight.left - 16;
    int y = g.rcRight.top + 4;
    // 右栏只保留只读信息与“打开编辑对话框”的按钮；参数修改全部在弹窗里进行
    RECT z; memset(&z, 0, sizeof(z));
    g.rcBoxFrameRight = g.rcBoxX = g.rcBoxLen = g.rcBoxSpeed = z;
    g.rcBoxNStart = g.rcBoxNEnd = g.rcBoxNX = g.rcBoxNSize = z;
    g.rcBoxNAlpha = g.rcBoxNYOff = g.rcBoxNSpeed = z;
    g.rcBoxEStart = g.rcBoxEEnd = g.rcBoxES = g.rcBoxEE = g.rcBoxEEasing = z;
    RL.yCap1 = y; y += 19;
    RL.yAdd = y; y += 32;
    RL.yTip1 = y; y += 22;
    RL.yCap2 = y; y += 18;
    RL.yAct = y; y += 29;
    RL.yAct2 = y; y += 29;
    RL.yTip2 = y; y += 22;
    RL.yCap3 = y; y += 18;
    RL.yEvC = y; y += 30;
    RL.yTip3 = y; y += 22;
    RL.yCap4 = y; y += 18;
    RL.yLineNav = y; y += 29;
    RL.yLineAct = y; y += 29;
    RL.yLayer = y; y += 29;
    RL.yInfo = y;
    memset(&g.rcBoxFrameTop, 0, sizeof(RECT));
}

// ---------------------------------------------------------------- 按钮收集
static void CollectBtns() {
    g.btns.clear();
    // ---- 顶栏第 1 行：文件与谱面 ----
    int x = 8, y = 4, h = 27;
    AddB(g.btns, B_NEW, x, y, 52, h, L"新建", L"新建空白谱面 (Ctrl+N)"); x += 56;
    AddB(g.btns, B_OPEN, x, y, 52, h, L"打开", L"打开谱面/PEZ (Ctrl+O)"); x += 56;
    AddB(g.btns, B_AUDIO, x, y, 76, h, L"导入音频", L"导入歌曲用于预览播放"); x += 80;
    AddB(g.btns, B_SAVEJ, x, y, 48, h, L"保存", L"保存当前谱面 (Ctrl+S)；未创建文件则创建并保存"); x += 52;
    AddB(g.btns, B_SAVEASJ, x, y, 76, h, L"另存为…", L"把当前谱面另存为 PEZ / ZIP / JSON（不改当前打开文件）"); x += 80;
    AddB(g.btns, B_META, x, y, 76, h, L"谱面信息", L"编辑曲名/曲师/谱师等"); x += 80;
    AddB(g.btns, B_BPM, x, y, 50, h, L"BPM", L"编辑 BPM 速度列表"); x += 54;
    AddB(g.btns, B_LOUD, x, y, 76, h, L"音频响度", L"改变帧或全曲的音频响度"); x += 80;
    AddB(g.btns, B_HITVOL, x, y, 76, h, L"打击音量", L"调整预览时按键打击音效的音量"); x += 80;
    AddB(g.btns, B_HELP, x, y, 52, h, L"帮助", L"查看快捷键与使用说明"); x += 56;
    {
        std::wstring analyzeLabel = g.kfBusy ? L"分析关键帧…" :
                                    (KeyFramesNeedAnalysis() ? L"分析关键帧*" : L"分析关键帧");
        AddB(g.btns, B_ANALYZEKEYS, x, y, 96, h, analyzeLabel.c_str(),
             L"只重新分析频谱相对上次分析有变化的帧（有修改时按钮显示 *）");
        x += 100;
    }
    AddB(g.btns, B_KEYS, x, y, 86, h, L"关键帧列表", L"打开关键帧（采音帧）列表：显示 PEr 与 AAr 共用的关键帧结果"); x += 90;
    AddB(g.btns, B_FIT, x, y, 86, h, WFormat(L"拟合 %.2g%%", g.fitTolPct).c_str(),
         L"导出 chart.json 时把表达式/点描述曲线拆成标准事件的拟合误差上限（点击调整精度）"); x += 90;
    AddB(g.btns, B_SHOWKEYS, x, y, 116, h, g.showKeyFrames ? L"☑ 显示关键帧" : L"☐ 显示关键帧",
         L"在时间轴上用线框住关键帧（采音帧）位置；开启时统一分析音频", g.showKeyFrames);

    // ---- 顶栏第 2 行：播放/帧/读数 ----
    x = 8; y = 39; h = 26;
    AddB(g.btns, B_PLAY, x, y, 118, h, g.playing ? L"■ 暂停 (空格)" : L"▶ 播放 (空格)", L"播放或暂停预览(空格；未导入音频时静音预览)"); x += 122;
    AddB(g.btns, B_SPDN, x, y, 28, h, L"−", L"降低播放倍速0.05"); x += 31;
    x += 54;   // 倍速读数区间（由 PaintAll 绘制）
    AddB(g.btns, B_SPDP, x, y, 28, h, L"＋", L"提高播放倍速0.05"); x += 32;
    AddB(g.btns, B_FOLLOW, x, y, 78, h, g.follow ? L"跟随：开" : L"跟随：关", L"播放时光标自动跟随", g.follow); x += 84;
    x += 30;   // “帧”标签（右对齐画在 rcFrameTop 左侧）
    g.rcFrameTop = RECT{ x, y + 1, x + 104, y + h - 1 }; x += 108;   // 可直接点击键入帧号
    AddB(g.btns, B_FRAME_DEC, x, y, 30, h, L"◀", L"光标后退一帧"); x += 34;
    AddB(g.btns, B_FRAME_INC, x, y, 30, h, L"▶", L"光标前进一帧"); x += 38;
    // 时间读数从最后一个按钮之后开始，绝不与按钮重叠
    g.rcTop2Info = RECT{ x, y, g.W - 8, y + h };

    // ---- 左栏按钮 ----
    {
        int lx = 8, lw = g.rcLeft.right - 16;
        int ly = g.rcLeftBtns.top + 2;
        int w3 = (lw - 8) / 3;
        AddB(g.btns, B_LINE_ADD, lx, ly, w3, 26, L"新线", L"添加一条新判定线");
        AddB(g.btns, B_LINE_DUP, lx + w3 + 4, ly, w3, 26, L"复制线", L"复制当前判定线(含内容)");
        AddB(g.btns, B_LINE_DEL, lx + (w3 + 4) * 2, ly, w3, 26, L"删除线", L"删除当前判定线");
        int w2 = (lw - 4) / 2;
        AddB(g.btns, B_LINE_PROP, lx, ly + 30, w2, 26, L"属性 (T)", L"编辑判定线属性 (T)");
        AddB(g.btns, B_LINE_COPYNOTES, lx + w2 + 4, ly + 30, w2, 26, L"音符→新线", L"把当前线音符复制到新线");
        AddB(g.btns, B_NOISE, lx, ly + 60, lw, 26, L"噪域事件…", L"打开噪域事件模块：列表选择/新建/复制/删除噪域，编辑基础属性与移动/缩放/旋转事件");
    }

    // ---- 右栏按钮 ----
    {
        int rx = RL.rx, rw = RL.rw;
        // 添加音符：点按钮或 Q/W/E/R 打开“添加音符”弹窗，在弹窗里填写并确定
        int bw4 = (rw - 18) / 4;
        AddB(g.btns, B_ADD_TAP,   rx, RL.yAdd, bw4, 28, L"Tap Q",   L"打开添加Tap音符弹窗(Q)");
        AddB(g.btns, B_ADD_DRAG,  rx + (bw4 + 6), RL.yAdd, bw4, 28, L"Drag W",  L"打开添加Drag音符弹窗(W)");
        AddB(g.btns, B_ADD_FLICK, rx + (bw4 + 6) * 2, RL.yAdd, bw4, 28, L"Flick E", L"打开添加Flick音符弹窗(E)");
        AddB(g.btns, B_ADD_HOLD,  rx + (bw4 + 6) * 3, RL.yAdd, bw4, 28, L"Hold R",  L"打开添加Hold音符弹窗(R)");
        // 音符操作 6 个（编辑打开属性弹窗；类型/上下方/假键都在弹窗内修改）
        static const wchar_t* al[6] = { L"编辑属性", L"复制", L"剪切", L"粘贴", L"克隆", L"删除" };
        static const wchar_t* at[6] = { L"打开编辑选中音符属性弹窗(Enter)", L"复制选中音符到剪贴板", L"剪切选中音符到剪贴板", L"粘贴剪贴板音符到当前帧", L"克隆选中音符到当前帧", L"删除选中的音符或事件" };
        // 两行三列：每格宽度充足，保证“编辑属性”完整显示（字体大小不变）
        int aw = (rw - 8) / 3;
        for (int k = 0; k < 6; k++) {
            int row = k / 3, col = k % 3;
            AddB(g.btns, (k == 0 ? B_N_EDIT : (k == 1 ? B_N_COPY : (k == 2 ? B_N_CUT : (k == 3 ? B_N_PASTE : (k == 4 ? B_N_DUP : B_N_DEL))))),
                 rx + (aw + 4) * col, row == 0 ? RL.yAct : RL.yAct2, aw, 25, al[k], at[k]);
        }
        // 判定线事件 4 个按钮并排（在弹窗内编辑起止帧/数值/缓动）
        int ew = (rw - 12) / 4;
        AddB(g.btns, B_E_ADD,  rx, RL.yEvC, ew, 25, L"添加", L"在当前帧添加判定线事件(N)");
        AddB(g.btns, B_E_EDIT, rx + (ew + 4), RL.yEvC, ew, 25, L"编辑属性", L"打开编辑选中事件属性弹窗(Enter)");
        AddB(g.btns, B_E_DUP,  rx + (ew + 4) * 2, RL.yEvC, ew, 25, L"克隆", L"克隆选中事件到当前帧");
        AddB(g.btns, B_E_DEL,  rx + (ew + 4) * 3, RL.yEvC, ew, 25, L"删除", L"删除选中的事件");

        // 判定线 / 事件层
        int nw2 = (rw - 4) / 2;
        AddB(g.btns, B_LINE_PREV, rx, RL.yLineNav, nw2, 25, L"◀ 上一条线", L"切换到上一条判定线");
        AddB(g.btns, B_LINE_NEXT, rx + nw2 + 4, RL.yLineNav, nw2, 25, L"下一条线 ▶", L"切换到下一条判定线");
        int lw4 = (rw - 12) / 4;
        AddB(g.btns, B_LINE_ADD, rx, RL.yLineAct, lw4, 25, L"新线", L"添加一条新判定线");
        AddB(g.btns, B_LINE_DUP, rx + (lw4 + 4), RL.yLineAct, lw4, 25, L"复制", L"复制当前判定线(含内容)");
        AddB(g.btns, B_LINE_DEL, rx + (lw4 + 4) * 2, RL.yLineAct, lw4, 25, L"删除", L"删除当前判定线");
        AddB(g.btns, B_LINE_PROP, rx + (lw4 + 4) * 3, RL.yLineAct, lw4, 25, L"属性", L"编辑判定线属性(T)");
        AddB(g.btns, B_LAYER_PREV, rx, RL.yLayer, lw4, 25, L"◀ 上层", L"切换到上一个事件层");
        AddB(g.btns, B_LAYER_NEXT, rx + (lw4 + 4), RL.yLayer, lw4, 25, L"下层 ▶", L"切换到下一个事件层");
        AddB(g.btns, B_LAYER_ADD, rx + (lw4 + 4) * 2, RL.yLayer, lw4, 25, L"加层", L"添加一个空事件层");
        AddB(g.btns, B_LAYER_DEL, rx + (lw4 + 4) * 3, RL.yLayer, lw4, 25, L"删层", L"删除当前事件层");
    }

    // ---- 时间轴标题栏按钮 ----
    {
        int hx = g.rcTimeline.left + 58, hy = g.rcTlHead.top + 1, hh = g.rcTlHead.bottom - g.rcTlHead.top - 2;
        AddB(g.btns, B_SNAP, hx, hy, 56, hh, g.snapOn ? L"吸附:开" : L"吸附:关", L"拖拽时对齐到1/4拍(S)", g.snapOn); hx += 60;
        AddB(g.btns, B_ZOOM_OUT, hx, hy, 26, hh, L"−", L"缩小时间轴视图(−)"); hx += 29;
        AddB(g.btns, B_ZOOM_IN, hx, hy, 26, hh, L"＋", L"放大时间轴视图(＋)"); hx += 29;
        AddB(g.btns, B_ZOOM_FIT, hx, hy, 50, hh, L"适应", L"缩放显示整首音频(F)"); hx += 54;
        g.tlRowH = 22;
    }
    // ---- 事件行头 “＋” 按钮 ----
    {
        int bx = g.rcTimeline.left + 74;
        for (int t = 0; t < TR_COUNT; t++) {
            AddB(g.btns, B_EV_ADD0 + t, bx, g.rcTlRows[t].top + 1, 24, g.rcTlRows[t].bottom - g.rcTlRows[t].top - 2, L"＋", L"在此轨道添加事件(对话框)", false);
        }
    }
}

// ---------------------------------------------------------------- 布局
void LayoutAll() {
    if (g.hwnd) {
        RECT rc;
        GetClientRect(g.hwnd, &rc);
        if (rc.right > 100 && rc.bottom > 100) { g.W = rc.right; g.H = rc.bottom; }
    }
    int W = g.W, H = g.H;
    g.rcTop = RECT{ 0, 0, W, 36 };
    g.rcTop2 = RECT{ 0, 36, W, 70 };
    int statH = 30;
    g.rcStatus = RECT{ 0, H - statH, W, H };
    {
        // 页面滑钮独占状态栏中央，不再覆盖任何文字
        int tw = 252, th = 22;
        int tx = W / 2 - tw / 2 + 56 + 72, ty = H - statH + 4;   // 用户要求再右移约 5 个汉字宽度（72px）；右侧文字自动让位
        g.rcPageToggle = RECT{ tx, ty, tx + tw, ty + th };
        g.rcPagePEr = RECT{ tx, ty, tx + tw / 2, ty + th };
        g.rcPageAAr = RECT{ tx + tw / 2, ty, tx + tw, ty + th };
    }
    int leftW = (W < 1200) ? 156 : 176;
    int rightW = (W < 1200) ? 300 : 330;
    g.rcLeft = RECT{ 0, 70, leftW, H - statH };
    g.rcRight = RECT{ W - rightW, 70, W, H - statH };

    int midL = leftW, midR = W - rightW, midT = 70, midB = H - statH;
    int midW = midR - midL, midH = midB - midT;
    if (midW < 320) midW = 320;
    int timelineNeed = 36 + 20 + 34 + 10 + 5 * 22 + 19;   // 标题（含文字横拖条）+ 拍尺 + 音符行 + 关键帧条 + 5 事件行 + 滚动条（不再有波形行）
    int previewH = midH - timelineNeed - 4;
    int maxPH = (int)(midW * 9.0 / 16.0) + 8;
    if (previewH > maxPH) previewH = maxPH;
    if (previewH < 110) previewH = 110;
    g.rcPreview = RECT{ midL + 4, midT + 4, midR - 4, midT + previewH };
    g.rcTimeline = RECT{ midL, midT + previewH, midR, midB };

    int tlL = g.rcTimeline.left, tlT = g.rcTimeline.top, tlR = g.rcTimeline.right, tlB = g.rcTimeline.bottom;
    g.rcTlHead = RECT{ tlL, tlT + 3, tlR, tlT + 33 };
    g.rcTlPlot.left = tlL + 124; g.rcTlPlot.top = g.rcTlHead.bottom + 2;
    g.rcTlPlot.right = tlR - 8;
    g.rcTlPlot.bottom = tlB - 18;
    g.rcTlRuler = RECT{ g.rcTlPlot.left, g.rcTlPlot.top, g.rcTlPlot.right, g.rcTlPlot.top + 20 };
    // 不呈现音频：没有波形/起音行，拍尺下面直接是音符行
    g.rcTlNotes = RECT{ g.rcTlPlot.left, g.rcTlRuler.bottom + 3, g.rcTlPlot.right, g.rcTlRuler.bottom + 3 + 32 };
    // 独立的关键帧条：1px 细竖线只画在这一条带里，不压住音符行和事件轨道
    g.rcTlKeys = RECT{ g.rcTlPlot.left, g.rcTlNotes.bottom + 2, g.rcTlPlot.right, g.rcTlNotes.bottom + 2 + 8 };
    int rowsTop = g.rcTlKeys.bottom + 3;
    int avail = g.rcTlPlot.bottom - rowsTop;
    int rowH = avail / TR_COUNT - 2;
    if (rowH > 30) rowH = 30;
    if (rowH < 14) rowH = 14;
    g.tlRowH = rowH;
    for (int t = 0; t < TR_COUNT; t++) {
        g.rcTlRows[t].left = g.rcTlPlot.left;
        g.rcTlRows[t].right = g.rcTlPlot.right;
        g.rcTlRows[t].top = rowsTop + t * (rowH + 2);
        g.rcTlRows[t].bottom = g.rcTlRows[t].top + rowH;
    }
    g.rcTlHScroll = RECT{ g.rcTlPlot.left, tlB - 15, g.rcTlPlot.right, tlB - 2 };

    g.rcLineList = RECT{ 8, g.rcLeft.top + 26, leftW - 8, g.rcLeft.bottom - 104 };
    g.rcLeftBtns = RECT{ 8, g.rcLeft.bottom - 98, leftW - 8, g.rcLeft.bottom - 6 };

    // 预览缩放比例
    RECT in = PreviewInnerRect();
    g.ivX = in.left; g.ivY = in.top; g.ivW = in.right - in.left; g.ivH = in.bottom - in.top;
    g.previewScale = g.ivW > 10 ? (double)g.ivW / 1350.0 : 1.0;

    ComputeRight();
    CollectBtns();
    LayoutModal();
    ClampView();
    RebuildBoxHits();
}

// ---------------------------------------------------------------- 构建输入框命中区
static void AddBoxHit(int id, const RECT& r, bool arrows) {
    BoxHit b;
    b.id = id;
    b.r = r;
    b.arrows = arrows;
    if (arrows) {
        b.up = RECT{ r.right - 17, r.top + 1, r.right - 1, (r.top + r.bottom) / 2 };
        b.down = RECT{ r.right - 17, (r.top + r.bottom) / 2, r.right - 1, r.bottom - 1 };
    }
    g.boxHits.push_back(b);
}

void RebuildBoxHits() {
    g.boxHits.clear();
    if (g.modal != M_NONE) {
        if (g.modal == M_HELP) return;
        int n = (int)g.fields.size();
        for (int i = 0; i < n && i < (BX_FIELD_MAX - BX_FIELD0); i++) {
            const Field& f = g.fields[(size_t)i];
            if (f.r.right <= f.r.left) continue;
            AddBoxHit(BX_FIELD0 + i, f.r, f.mode != BM_TEXT);
        }
        return;
    }
    AddBoxHit(BX_FRAME_TOP, g.rcFrameTop, true);   // 顶栏帧号框：仅用于定位光标（不修改谱面内容）
}

// ---------------------------------------------------------------- 模态框布局
static const wchar_t* kHelpLines[] = {
    L"【帮助窗口】正文会按窗口宽度自动折行；内容比窗口高时右侧出现纵向滚动条：拖滑块、点轨道空白翻页、滚轮上下滚，或键盘 ↑ ↓（一次 2 行）、PgUp / PgDn、Home / End。按 Esc / Enter / F1、点“关闭”按钮或点窗口外区域退出帮助。",
    L"",
    L"【快捷键（与音频分析器 audio_analyzer 保持一致）】",
    L"空格：播放 / 暂停预览（从光标帧起播；有音频时播到音频结尾自动停，未导入音频时播到最后一个事件或音符（取最大帧）为止）",
    L"← / →：光标 −1 / +1 帧（1 帧 = 1 ms；Shift：±10 帧）      ↑ / ↓：光标 ±5 秒（Shift：±1 秒）",
    L"Home / End：光标到首帧 / 末帧      PgUp / PgDn：时间轴翻页",
    L"F：时间轴适应整首    A：播放跟随 开/关    + / −：缩放 1.25× / 0.8×    滚轮：平移    Ctrl+滚轮：缩放",
    L"Q / W / E / R：在当前音符处打开“添加音符”弹窗（类型依次为 Tap / Drag / Flick / Hold），在弹窗里填帧号与各项属性后确定",
    L"N：按帧号打开“添加事件”弹窗     M：谱面信息     B：BPM 列表     T：判定线属性     S：吸附 开/关",
    L"Tab：切换判定线 / 输入框内跳到下一个框    Enter：在框内提交 / 打开选中音符或事件的属性弹窗    Del：删除选中",
    L"Ctrl+Z / Ctrl+Y（或 Ctrl+Shift+Z）：撤销 / 重做（底部会说明刚才撤销/重做了什么，如“已撤销：添加 Tap（帧 1514）”）     Ctrl+C/X/V/D/A：复制/剪切/粘贴/克隆/全选",
    L"Ctrl+S：保存当前谱面（文件未创建时弹出另存为并创建保存；已打开文件时原地保存为原格式）     Ctrl+O：打开     Ctrl+N：新建     Ctrl+H / F1：帮助     另存为只能用顶栏“另存为…”按钮（PEZ / ZIP / JSON，另存后仍停留在当前打开的原文件）",
    L"",
    L"【输入框（与 AAr 音频分析器同款自绘输入框）】",
    L"主页面只保留导航与只读信息，不直接修改谱面内容：顶栏帧号框仅用于定位光标；所有修改都在对应弹窗里完成——",
    L"提示框/弹窗里的输入框都支持：点击落光标、按住拖动蓝底选字、双击全选；只收一个负号和一个小数点；Tab 跳到下一框；空格先应用再播放；Esc 取消。",
    L"输入框编辑时会屏蔽所有页面级快捷键（Ctrl+C/V/S/Z 等不会误触发复制音符、保存等操作），可正常输入字符。",
    L"",
    L"【鼠标与修改界面】",
    L"主页面只负责定位与选择：时间轴/预览区左键点击音符或事件只是选中（不直接拖动改时间、尾帧、X）；Shift+左键多选；",
    L"双击音符/事件，或按 Enter、点右栏“编辑属性”按钮，打开属性弹窗，在里面改帧号、X、Hold 尾帧、大小、透明、假键、上下方、事件起止帧/数值/缓动/贝塞尔/表达式。",
    L"时间轴空白处 Ctrl+左键：打开“添加音符”（音符行）或“添加事件”（事件行）弹窗并预填该帧；右栏 Tap(Q)/Drag(W)/Flick(E)/Hold(R) 按钮也打开添加音符弹窗。",
    L"预览区 Ctrl+左键：打开添加音符弹窗并预填鼠标投影处的 X（类型 = 最近一次添加的类型；若遇冲突也可 Ctrl+双击左键）；双击音符打开属性弹窗；右键事件条也可打开菜单。",
    L"底部横向滚动条可拖动滑块或点轨道跳转。",
    L"",
    L"【时间单位与谱面范围：1 帧 = 1 ms 固定帧】",
    L"1 帧 = 1 ms（不可调）。有音频时谱面时间轴 = 所选音频 [0, 时长]：第 0 帧即音频 0 s，末帧即音频结尾（同起同止）；未导入音频时也能直接播放静音预览，范围到最后一个事件或音符（取最大帧）结束为止。",
    L"添加音符一律按“指定帧数”：顶栏帧号/←→/滚动条定位后，按 Q W E R、点右栏按钮、或时间轴/预览区 Ctrl+左键都会打开“添加音符（指定帧数）”弹窗，填好再确定。",
    L"标题栏的 * 表示“当前谱面内容与上次打开/保存时不同”：用内容指纹判断，把某个值改了又改回原样（或撤销回刚打开的状态）时 * 会自动消失。",
    L"谱面编辑器不分析音频、不显示波形：导入音频用于预览播放并在音符到判定线时播放打击音效；没有音频也能静音预览（播到最后一个事件或音符（取最大帧）为止）。",
    L"改变响度（Ctrl+L 或顶栏“音频响度”）：给 1 ms 帧号范围内的 PCM 乘一个增益（dB：+ 更响、− 更轻，不设上下限；超出 16 位 PCM 的样本会饱和截断）；可只改某帧、某段（起止帧都含）或点“填入全曲”改整首。支持 Ctrl+Z 撤销 / Ctrl+Y 重做并标明操作；改过响度后导出 PEZ 会内嵌重新编码的 WAV（info.yml 的 music 自动指向它），存为 JSON 时会在同目录写 <JSON名>_edited.wav 并把谱面的 music 指向该文件。",
    L"曲线导出拟合精度（顶栏“拟合 0.5%”按钮）：决定导出 chart.json / PEZ 时把表达式 / 点描述曲线烘焙成多少段标准线性事件；误差上限越小越精确、分段越多（默认 0.5%，范围 0.01~10%，单事件最多 512 段）。",
    L"打击音量（顶栏“打击音量”按钮）：打开弹窗调整预览时按键的打击音效音量（0~200%，默认 100%）；确定后立即试听一次，不会修改谱面或音频。",
    L"",
    L"【判定线事件 · 变化曲线（内置缓动 / 表达式 / 点描述）】",
    L"事件描述“某个值在一段时间里从起始值 s 变到结束值 e”，变化曲线决定中间怎么走。把这段时间归一化为时间进度 p =（当前时刻 − 起始帧）/（结束帧 − 起始帧）∈ [0,1]，曲线得到变化进度 amt，实际值 = s + (e − s) × amt。事件弹窗用三个勾选框选择描述方式；右侧预览图横轴 x 是时间 0~100%，纵轴 y 是变化进度 0~100%。",
    L"① 内置缓动（easingType，1~29）：谱面内置的 29 种预设曲线。1 线性；2 正弦缓出 / 3 正弦缓入 / 6 正弦缓入缓出；4、5、7 二次；8~13 三次、四次；14、15 五次；16、17 指数；18、19、22 圆形；20、21、23 回弹；24、25、29 弹性；26、27、28 弹跳。",
    L"② 贝塞尔：只有选中“内置缓动”且缓动填 0 时才出现一行“贝塞尔 x1, y1, x2, y2”。P0=(0%,0%)、P3=(100%,100%) 固定，P1/P2 控制弯曲；x1,x2 一般在 0~1，y1,y2 可超出 0~1 做过冲。例：0.25,0.1,0.25,1 是 CSS ease；0.42,0,1,1 是 ease-in；0.5,0,0.5,1 是对称 S 形。导出为 bezier=1 与 bezierPoints，Phira 可识别。",
    L"③ 表达式：x 为时间（0~100%），式子结果 y 为变化进度（0~100%），实际进度 amt = y / 100。支持 + − * / % ^（也可写 **）、括号、隐式乘法 2x、一元 + − !、比较 < <= > >= == !=、逻辑 && ||、三元 cond?a:b。",
    L"　· 常量 pi/tau/e/phi/true/false；函数 sin cos tan asin acos atan atan2 sinh cosh tanh exp ln log lg log10 log2 sqrt cbrt abs sign floor ceil round trunc fract tri deg rad min max pow mod hypot step smoothstep lerp clamp if。",
    L"　· 例：x；100*(1-(1-x/100)^3)；100*sin(x/100*pi/2)；50-50*cos(pi*x/100)；smoothstep(0,100,x)；100。旧谱面用 p/t（0→1 时间、0→1 结果）的写法仍兼容。",
    L"④ 点描述：点“编辑点曲线…”在单独窗口里编辑，左侧为正方形预览画布（两轴 0~100%，25% 倍数刻度）。固定端点为 (0%,0%) 与 (100%,100%)，添加 n 个中间点（最多 32 个），共 n+2 个点；鼠标点中间点可选中并拖动（右侧也能改 X/Y 数值）。点“添加点”按钮亮起后，鼠标移到画布显示灰色虚点和虚线预示结果，点击添加一个点后按钮自动关闭，再点按钮取消；按住 Ctrl 在画布空白处左键也可进入添加状态并连续加点，松开 Ctrl 自动退出。连法可选“折线连接”（默认，点间直线相连）或“多项式曲线”（唯一的 n+1 次多项式穿过全部点）。窗口内 Ctrl+Z / Ctrl+Y 可撤销 / 重做加点、删点、拖点、改数值和切换连法。",
    L"　· 实时预览：改起始值、结束值、勾选方式或任一曲线参数时右侧立刻重画；表达式出错会在预览下方红字提示，按“确定”会被拦下。两个预览框（事件对话框与点曲线窗口）内都可用鼠标滚轮连续平滑地上下平移纵轴（普通滚轮一格约 4%，不限制范围），查看超出 0~100% 的回弹/过冲曲线。时间轴事件条上的小曲线预览也同步。",
    L"　· 导出为标准格式：chart.json / PEZ 不会写出任何私有扩展字段。表达式、点描述曲线在导出时自动烘焙成多段线性标准事件（easingType=1、bezier=0，时间按 1/9600 拍对齐），折线点描述按原始折点精确拆段，多项式/表达式按顶栏“拟合精度”的误差上限自适应分段；所有事件只包含 Phira 标准事件字段。流速事件标准不支持贝塞尔，也会被烘焙成标准分段（不会导出 bezier / bezierPoints）。导出后原曲线变为标准分段事件，PEr 重新打开看到的是分段后的关键帧。",
    L"",
    L"【Phira 谱面文件与谱面信息】",
    L"本项目编辑并导出的是 Phira 谱面文件（chart.json / .pez 谱面包）；字段约定沿用 RPE 这一前辈编辑器的格式。Phigros 是原游戏，本项目附带的材质包来自 Phigros 官方资源包；旧版 Phigros 谱面只作为导入兼容来源，导入后统一转换成 Phira 谱面。",
    L"“谱面信息 (M)”包括：曲名/曲师/谱师/画师/等级/偏移，以及 封面 illustration（曲目选择页封面图）和 游玩背景 background（预览与游玩时铺在判定线后的背景图）。",
    L"RPEVersion 是 Phira / RPE 谱面 JSON 的格式版本标记（不是 Phira 或程序版本，也不用用户手填）；本编辑器固定导出 Phira 稳定识别的 150。",
    L"导入兼容：.pez / .zip 谱面包不要求固定文件名——info.yml 或 info.txt（键名不区分大小写，Song/Picture 等旧写法也认）、谱面 JSON、音频、封面图都按声明名查找，找不到时按类型兜底；同时支持 Phira chart.json 与旧版 Phigros 谱面格式（formatVersion 3/1，notesAbove/notesBelow、[0,1] 移动坐标、1/32 拍时间）。",
    L"初始封面与游玩背景都使用程序目录的 default_picture.png（1×1 纯黑 PNG）；点“选择…图片”换自定义图，点“恢复默认”回到它。导出时两个文件都会打进 .pez，info.yml 写 illustration: <封面> 与 background: <背景>，chart.json 的 META.background 也写背景文件名。",
    L"导出为 Phira 谱面包 .pez（info.yml + chart.json + 音乐 + 封面 illustration + 游玩背景 background），也可只保存 Phira 谱面 chart.json。",
    L"支持：多判定线（父线/锚点/遮罩/zOrder/BPM 倍率）、事件层（透明度/MoveX/MoveY/旋转/流速）、29 种缓动 + 贝塞尔 + 表达式 + 点描述曲线、",
    L"Tap/Hold/Flick/Drag 全部属性、实时预览（音符材质包 + 原比例贴图 + 游玩背景）、到线打击音效；Hold 完整过线后才计入连击。",
};

// ---------------- v14：自定义变化曲线表达式的小缓存（时间轴每帧重绘用） ----------------
static const ExprProgram* CachedExprProgram(const std::wstring& text) {
    static std::vector<std::pair<std::wstring, ExprProgram> > cache;
    for (size_t i = 0; i < cache.size(); i++)
        if (cache[i].first == text) return &cache[i].second;
    if (cache.size() >= 96) cache.clear();
    ExprProgram pr;
    CompileExpr(text, pr);
    cache.push_back(std::make_pair(text, pr));
    return &cache.back().second;
}

// ---------------- v14：帮助文本折行（按模态框宽度测量） ----------------
static void WrapHelpLogicalLine(HDC dc, HFONT f, const std::wstring& s, int maxW, bool head) {
    if (s.empty()) { g.helpLines.push_back(L""); g.helpHead.push_back(0); return; }
    size_t n = s.size();
    size_t pos = 0;
    bool first = true;
    while (pos < n) {
        int lim = maxW - (first ? 0 : TextW(dc, L"  ", f));
        if (lim < 30) lim = 30;
        size_t end = pos;
        size_t lastSpace = std::wstring::npos;
        while (end < n) {
            if (s[end] == L' ') lastSpace = end;
            std::wstring cand = s.substr(pos, end - pos + 1);
            if (end > pos && TextW(dc, cand, f) > lim) break;
            end++;
        }
        if (end >= n) end = n;
        else if (lastSpace != std::wstring::npos && lastSpace > pos + (end - pos) / 2) end = lastSpace;
        if (end <= pos) end = pos + 1;
        std::wstring piece = s.substr(pos, end - pos);
        while (!piece.empty() && piece.back() == L' ') piece.pop_back();
        if (first) { g.helpLines.push_back(piece); g.helpHead.push_back(head ? 1 : 0); }
        else { g.helpLines.push_back(L"  " + piece); g.helpHead.push_back(0); }
        first = false;
        pos = end;
        while (pos < n && s[pos] == L' ') pos++;
    }
}

void LayoutModal() {
    g.mbtns.clear();
    g.rcHelpView = RECT{ 0, 0, 0, 0 };
    g.rcHelpTrack = g.rcHelpView;
    g.rcHelpThumb = g.rcHelpView;
    g.rcEvPrev = g.rcHelpView;
    memset(&g.rcMetaCoverLabel, 0, sizeof(RECT));
    memset(&g.rcMetaCoverText, 0, sizeof(RECT));
    memset(&g.rcMetaBgLabel, 0, sizeof(RECT));
    memset(&g.rcMetaBgText, 0, sizeof(RECT));
    g.helpMaxScroll = 0;
    if (g.modal == M_NONE) return;
    int kHelpLineCount = (int)(sizeof(kHelpLines) / sizeof(kHelpLines[0]));
    bool evDlg = (g.modal == M_EVENT_ADD || g.modal == M_EVENT_EDIT);
    int ptSide = 384;
    int mw = 620;
    if (evDlg) mw = 1120;
    if (g.modal == M_EVPOINTS) {
        // 点描述窗口尽量给大画布（默认 640×640；小屏按窗口宽高自动收缩）
        ptSide = 640;
        int capW = (g.W - 20) - 528;
        int capH = (g.H - 16) - 124;
        if (capW < ptSide) ptSide = capW;
        if (capH < ptSide) ptSide = capH;
        if (ptSide < 240) ptSide = 240;
        if (ptSide > 680) ptSide = 680;
        mw = ptSide + 528;
    }
    if (g.modal == M_BPM) mw = 640;
    if (g.modal == M_META) mw = 680;
    if (g.modal == M_LOUD) mw = 620;
    if (g.modal == M_HITVOL) mw = 540;
    if (g.modal == M_FIT) mw = 680;
    if (g.modal == M_HELP) mw = 960;
    if (mw > g.W - 20) mw = g.W - 20;
    int rowH = 32;
    int n = (int)g.fields.size();
    int visN = 0;
    for (int i = 0; i < n; i++) if (g.fields[(size_t)i].visible) visN++;
    int bodyH = 0;
    if (g.modal == M_HELP) bodyH = 0;
    else if (g.modal == M_BPM) bodyH = ((n + 1) / 2) * rowH + 44;
    else if (g.modal == M_META) bodyH = n * rowH + 78;   // v18：两行图片（封面 / 游玩背景）
    else if (g.modal == M_LOUD) bodyH = n * rowH + 94;  // 快捷按钮 + 可折成两行的说明
    else if (g.modal == M_HITVOL) bodyH = n * rowH + 60;  // 说明可折行
    else if (g.modal == M_FIT) bodyH = n * rowH + 196;   // 说明分多行自动换行
    else if (g.modal == M_EVPOINTS) bodyH = ptSide + 16;
    else if (evDlg) bodyH = ((visN * rowH + 40 > 384) ? (visN * rowH + 40) : 384) + 182;
    else bodyH = n * rowH + ((g.modal == M_NOTE_ADD || g.modal == M_NOTE_EDIT) ? 42 : 0);
    int mh;
    if (g.modal == M_HELP) { mh = g.H - 16; if (mh < 240) mh = g.H - 4; }
    else { mh = 52 + bodyH + 56; if (mh > g.H - 16) mh = g.H - 16; }
    int mx = (g.W - mw) / 2;
    int my = (g.H - mh) / 2;
    if (my < 4) my = 4;
    g.rcModal = RECT{ mx, my, mx + mw, my + mh };

    int fy = my + 52;
    if (g.modal == M_HELP) {
        // v14：帮助正文按宽度折行 + 右侧纵向滚动条（内容装不下才显示）
        g.rcHelpView = RECT{ mx + 20, fy, mx + mw - 40, my + mh - 50 };
        g.helpLines.clear();
        g.helpHead.clear();
        int maxW = (g.rcHelpView.right - 10) - (g.rcHelpView.left + 12) - 16;   // 实际文本区宽 − 余量，避免刚好贴边触发省略号
        if (g.hwnd) {
            HDC dc0 = GetDC(g.hwnd);
            if (dc0) {
                for (int i = 0; i < kHelpLineCount; i++) {
                    std::wstring s = kHelpLines[i];
                    bool head = (!s.empty() && s[0] == L'【');
                    WrapHelpLogicalLine(dc0, head ? g_fB : g_fUi, s, maxW, head);
                }
                ReleaseDC(g.hwnd, dc0);
            }
        }
        g.helpLineH = 21;
        int contentH = (int)g.helpLines.size() * g.helpLineH + 6;
        int viewH = g.rcHelpView.bottom - g.rcHelpView.top;
        g.helpMaxScroll = contentH - viewH;
        if (g.helpMaxScroll < 0) g.helpMaxScroll = 0;
        if (g.helpScroll < 0) g.helpScroll = 0;
        if (g.helpScroll > g.helpMaxScroll) g.helpScroll = g.helpMaxScroll;
        g.rcHelpTrack = RECT{ mx + mw - 30, g.rcHelpView.top, mx + mw - 18, g.rcHelpView.bottom };
        if (g.helpMaxScroll > 0) {
            int trackH = g.rcHelpTrack.bottom - g.rcHelpTrack.top;
            int thumbH = (int)((double)trackH * viewH / contentH + 0.5);
            if (thumbH < 28) thumbH = 28;
            if (thumbH > trackH) thumbH = trackH;
            int ty = g.rcHelpTrack.top + (int)((double)(trackH - thumbH) * g.helpScroll / g.helpMaxScroll + 0.5);
            g.rcHelpThumb = RECT{ g.rcHelpTrack.left, ty, g.rcHelpTrack.right, ty + thumbH };
        }
        AddB(g.mbtns, B_MODAL_CANCEL, mx + mw / 2 - 70, my + mh - 42, 140, 30, L"关闭 (Esc)", L"关闭帮助窗口");
        return;
    }
    if (g.modal == M_BPM) {
        for (int i = 0; i < n; i++) {
            int row = i / 2, col = i % 2;
            int cx = (col == 0) ? (mx + 16) : (mx + 300);
            int ry = fy + row * rowH;
            g.fields[(size_t)i].r.left = cx + 96; g.fields[(size_t)i].r.right = cx + 216;
            g.fields[(size_t)i].r.top = ry; g.fields[(size_t)i].r.bottom = ry + 24;
        }
        int rows = (n + 1) / 2;
        int ay = fy + rows * rowH + 4;
        if (ay + 26 > my + mh - 44) ay = my + mh - 74;
        AddB(g.mbtns, B_BPM_ADD, mx + 16, ay, 130, 26, L"＋ 添加 BPM", L"在列表末尾加一项BPM");
        for (int i = 0; i < (int)g.bpmEdit.size(); i++) {
            int ry = fy + i * rowH;
            if (ry + 24 > ay - 4) break;
            AddB(g.mbtns, B_BPM_DEL0 + i, mx + mw - 60, ry, 44, 24, L"删除", L"删除这一行BPM");
        }
    } else if (g.modal == M_EVPOINTS) {
        // 左侧正方形预览画布（选点 / 拖点 / 开启“添加点”后点击加点），右侧操作与选中点数值
        g.rcPtPrev = RECT{ mx + 24, my + 56, mx + 24 + ptSide, my + 56 + ptSide };
        int rx = g.rcPtPrev.right + 24;
        int ry = my + 64;
        AddB(g.mbtns, B_PT_LINE, rx, ry, 136, 28,
             g.ptInterp != 0 ? L"☑ 折线连接" : L"☐ 折线连接", L"点与点之间直接用直线连接（默认）", g.ptInterp != 0);
        AddB(g.mbtns, B_PT_POLY, rx + 144, ry, 140, 28,
             g.ptInterp == 0 ? L"☑ 多项式曲线" : L"☐ 多项式曲线", L"用 n+1 次多项式穿过全部 n+2 个点", g.ptInterp == 0);
        ry += 42;
        AddB(g.mbtns, B_PT_ADD, rx, ry, 224, 28,
             g.ptAddMode ? L"添加点（已开启）" : L"添加点（点击预览加点）",
             L"点击一次进入添加状态（按钮亮起），加完一个点自动关闭；误点再按一次取消。按住 Ctrl 在预览左键可连续加点，松开 Ctrl 退出",
             g.ptAddMode);
        AddB(g.mbtns, B_PT_DEL_SEL, rx + 232, ry, 150, 28, L"删除选中点", L"删除当前选中的中间点（Ctrl+Z 可撤销）");
        ry += 46;
        if (g.ptSel >= 0 && g.ptSel < (int)g.ptEdit.size() && n >= 2) {
            g.fields[0].r = RECT{ rx + 104, ry, rx + 244, ry + 24 };
            g.fields[1].r = RECT{ rx + 104, ry + 36, rx + 244, ry + 60 };
        }
    } else {
        int editX = mx + 232;
        int editW;
        if (evDlg) {
            // 右侧 384×384 正方形预览框（内部绘图区也是正方形，带 25% 倍数坐标轴）；字段下方一行放三种曲线方式勾选
            int prevLeft = mx + mw - 20 - 384;
            editW = prevLeft - 16 - editX;
            if (editW < 160) editW = 160;
            g.rcEvPrev = RECT{ prevLeft, fy, mx + mw - 20, fy + 384 };
        } else {
            editW = mw - 232 - 24;
        }
        int row = 0;
        for (int i = 0; i < n; i++) {
            if (!g.fields[(size_t)i].visible) { memset(&g.fields[(size_t)i].r, 0, sizeof(RECT)); continue; }
            int ry = fy + row * rowH;
            row++;
            g.fields[(size_t)i].r.left = editX; g.fields[(size_t)i].r.right = editX + editW;
            g.fields[(size_t)i].r.top = ry; g.fields[(size_t)i].r.bottom = ry + 24;
        }
        if (evDlg) {
            int cy = fy + visN * rowH + 6;
            int cm = g.editingEvTmp.curve;
            int bwn = 110, gap = 4;
            AddB(g.mbtns, B_CURVE_EASE, editX, cy, bwn, 28, cm == CM_EASE ? L"☑ 内置缓动" : L"☐ 内置缓动", L"用 1~29 内置缓动（0 = 贝塞尔）", cm == CM_EASE);
            AddB(g.mbtns, B_CURVE_EXPR, editX + (bwn + gap), cy, bwn, 28, cm == CM_EXPR ? L"☑ 表达式" : L"☐ 表达式", L"用表达式 y=f(x) 描述变化曲线", cm == CM_EXPR);
            AddB(g.mbtns, B_CURVE_POINTS, editX + (bwn + gap) * 2, cy, bwn, 28, cm == CM_POINTS ? L"☑ 点描述" : L"☐ 点描述", L"用若干个点描述变化曲线（单独窗口编辑）", cm == CM_POINTS);
            if (cm == CM_POINTS) {
                // 严格限制在左侧字段区内，不越过右侧正方形预览框
                int bx = editX + (bwn + gap) * 3;
                int bw = editX + editW - bx;
                if (bw > 130) bw = 130;
                if (bw >= 76) AddB(g.mbtns, B_EV_PT_EDIT, bx, cy, bw, 28, L"编辑点曲线…", L"打开点描述曲线窗口");
            }
        }
        if (g.modal == M_NOTE_ADD || g.modal == M_NOTE_EDIT) {
            int ty = fy + n * rowH + 8;
            static const wchar_t* tn[4] = { L"Tap", L"Hold", L"Flick", L"Drag" };
            static const wchar_t* tt[4] = { L"类型：Tap 蓝键", L"类型：Hold 长条", L"类型：Flick 红键", L"类型：Drag 黄键" };
            for (int k = 0; k < 4; k++) {
                AddB(g.mbtns, B_TYPE0 + k, editX + k * 96, ty, 88, 28, tn[k], tt[k], g.noteTypeSel == k);
            }
        }
        if (g.modal == M_META) {   // v18：封面 illustration / 游玩背景 background 两行
            int iy = fy + n * rowH + 6;
            g.rcMetaCoverLabel = RECT{ mx + 16, iy + 1, mx + 188, iy + 25 };
            g.rcMetaCoverText  = RECT{ mx + 192, iy + 1, mx + 432, iy + 25 };
            g.rcMetaBgLabel    = RECT{ mx + 16, iy + 37, mx + 188, iy + 61 };
            g.rcMetaBgText     = RECT{ mx + 192, iy + 37, mx + 432, iy + 61 };
            AddB(g.mbtns, B_META_COVER, mx + 438, iy, 122, 26, L"选择封面图片…", L"选择封面图片文件");
            AddB(g.mbtns, B_META_COVER_DEF, mx + 566, iy, 98, 26, L"恢复默认", L"封面恢复默认纯黑图");
            AddB(g.mbtns, B_META_BG, mx + 438, iy + 36, 122, 26, L"选择背景图片…", L"选择游玩背景图片");
            AddB(g.mbtns, B_META_BG_DEF, mx + 566, iy + 36, 98, 26, L"恢复默认", L"背景恢复默认纯黑图");
        }
        if (g.modal == M_LOUD) {   // v19：快捷填入 当前帧 / 全曲 + 说明
            int ty = fy + n * rowH + 6;
            AddB(g.mbtns, B_LOUD_CUR, editX, ty, 108, 26, L"填入当前帧", L"起止帧填入光标当前帧");
            AddB(g.mbtns, B_LOUD_ALL, editX + 116, ty, 108, 26, L"填入全曲", L"起止帧填0到音频末帧");
            g.rcLoudHint = RECT{ mx + 16, ty + 34, mx + mw - 16, ty + 76 };
        }
    }
    // 底部按钮
    int by = my + mh - 42;
    AddB(g.mbtns, B_MODAL_OK, mx + mw - 16 - 112, by, 112, 30, L"确定 (Enter)", L"确认并应用更改");
    AddB(g.mbtns, B_MODAL_CANCEL, mx + mw - 16 - 112 - 8 - 100, by, 100, 30, L"取消 (Esc)", L"放弃并关闭对话框");
    if (g.modal == M_NOTE_EDIT || g.modal == M_EVENT_EDIT || g.modal == M_BLOCK) {
        AddB(g.mbtns, B_MODAL_DEL, mx + 16, by, 110, 30, L"删除 (Del)", L"删除选中的对象");
    }
}

// ---------------------------------------------------------------- 命中测试
int HitTestBtn(int x, int y) {
    const std::vector<Btn>& v = (g.modal != M_NONE) ? g.mbtns : g.btns;
    for (int i = (int)v.size() - 1; i >= 0; i--) {
        const RECT& r = v[(size_t)i].r;
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) return v[(size_t)i].id;
    }
    return 0;
}

// ---------------------------------------------------------------- 坐标 ↔ 时间
double TimeOfX(int x) { return g.viewStart + (double)(x - g.rcTlPlot.left) / g.pxPerSec; }
double XOfTime(double t) { return (double)g.rcTlPlot.left + (t - g.viewStart) * g.pxPerSec; }

// 时间轴音符竖线宽度：随缩放按比例变化，1px 起步，最大为原 10px 的 1.5 倍（15px）
static int TimelineNoteWidthPx() {
    int w = (int)floor(g.pxPerSec * 0.05 + 0.5);
    if (w < 1) w = 1;
    if (w > 15) w = 15;
    return w;
}
// 单个音符代表的竖线/长条在时间轴上的 [left, right) 像素范围；普通音符竖线中心对准对应帧
static void TimelineNoteBarXRange(const Note& n, double factor, int* outL, int* outR) {
    double fx0 = XOfTime(AudioOfChartSec(g.cc.tempo.Sec(n.start, factor)));
    int nw = TimelineNoteWidthPx();
    if (n.type == 2) {
        double fx1 = XOfTime(AudioOfChartSec(g.cc.tempo.Sec(n.end, factor)));
        if (fx1 < fx0) std::swap(fx0, fx1);
        int x0 = (int)floor(fx0 + 0.5), x1 = (int)floor(fx1 + 0.5);
        int wd = x1 - x0;
        if (wd < nw) {
            int cx = (x0 + x1) / 2;
            x0 = cx - nw / 2;
            wd = nw;
        }
        if (outL) *outL = x0;
        if (outR) *outR = x0 + wd;
    } else {
        int cx = (int)floor(fx0 + 0.5);
        int l = cx - nw / 2;
        if (outL) *outL = l;
        if (outR) *outR = l + nw;
    }
}
int FrameOfPlotX(int x) {
    int f = FrameOfAudioSec(TimeOfX(x));
    if (f < 0) f = 0;
    int mf = MaxFrame();
    if (f > mf) f = mf;
    return f;
}

void ClampView() {
    double plotW = (double)(g.rcTlPlot.right - g.rcTlPlot.left);
    if (plotW < 50) return;
    double vis = plotW / g.pxPerSec;
    double dur = TotalDuration();
    if (dur <= 0.0) { g.viewStart = 0; return; }
    double lo = 0.0;
    // 可滚动上限 = 总时长 − 可见时长：与底部滚动条滑块行程完全一致（滑块滑到右端即看到音频结尾）
    double hi = dur - vis;
    if (hi < lo) hi = lo;
    if (g.viewStart < lo) g.viewStart = lo;
    if (g.viewStart > hi) g.viewStart = hi;
}

double MaxScrollStart() {
    double plotW = (double)(g.rcTlPlot.right - g.rcTlPlot.left);
    if (plotW < 50) return 0.0;
    double vis = plotW / g.pxPerSec;
    double dur = TotalDuration();
    double hi = dur - vis;
    return hi > 0.0 ? hi : 0.0;
}

void EnsureFrameVisible() {
    double plotW = (double)(g.rcTlPlot.right - g.rcTlPlot.left);
    if (plotW < 50) return;
    double t = AudioSecOfFrame(g.frame);
    double vis = plotW / g.pxPerSec;
    double margin = vis * 0.08;
    if (t < g.viewStart + margin) g.viewStart = t - margin;
    else if (t > g.viewStart + vis - margin) g.viewStart = t - vis + margin;
    ClampView();
}

// 播放自动跟随：让播放头固定在时间线可见宽度的五分之三处（中心偏右十分之一）
void FollowFrameAnchor() {
    double plotW = (double)(g.rcTlPlot.right - g.rcTlPlot.left);
    if (plotW < 50) return;
    double t = AudioSecOfFrame(g.frame);
    double vis = plotW / g.pxPerSec;
    g.viewStart = t - vis * 0.6;
    ClampView();
}

void ZoomAt(double newPx, int anchorX) {
    if (newPx < 4.0) newPx = 4.0;
    if (newPx > 4000.0) newPx = 4000.0;
    if (anchorX < g.rcTlPlot.left) anchorX = g.rcTlPlot.left;
    if (anchorX > g.rcTlPlot.right) anchorX = g.rcTlPlot.right;
    double t = TimeOfX(anchorX);
    g.pxPerSec = newPx;
    g.viewStart = t - (double)(anchorX - g.rcTlPlot.left) / g.pxPerSec;
    ClampView();
    Refresh();
}

void FitView() {
    double plotW = (double)(g.rcTlPlot.right - g.rcTlPlot.left);
    double dur = TotalDuration();
    if (plotW > 50 && dur > 0.05) {
        g.pxPerSec = ClampD(plotW / dur, 4.0, 4000.0);
        g.viewStart = 0.0;
    } else {
        g.pxPerSec = 100.0;
        g.viewStart = 0.0;
    }
    ClampView();
    Refresh();
}

// 打开谱面时的初始视图：最多显示 100 拍（曲子本身不足 100 拍时显示全曲）
void InitViewOnOpen() {
    double plotW = (double)(g.rcTlPlot.right - g.rcTlPlot.left);
    if (plotW < 50) return;
    EnsureCompiled();
    double span = 0.0;
    if (!g.chart.bpms.empty()) {
        span = g.cc.tempo.Sec(100.0);
    } else {
        span = 100.0 * 60.0 / 120.0;
    }
    double dur = TotalDuration();
    if (dur > 0.05 && (span <= 0.05 || dur < span)) span = dur;
    if (span > 0.05) {
        // 可见时长 = plotW / pxPerSec = span → 最多 100 拍；若全曲更短则自然显示全曲
        g.pxPerSec = ClampD(plotW / span, 4.0, 4000.0);
        g.viewStart = 0.0;
    } else {
        g.pxPerSec = 100.0;
        g.viewStart = 0.0;
    }
    ClampView();
    Refresh();
}

RECT ScrollThumbRect() {
    RECT tr = g.rcTlHScroll;
    int trackW = tr.right - tr.left;
    if (trackW < 10) { RECT r = { tr.left, tr.top, tr.left + 1, tr.bottom }; return r; }
    double plotW = (double)(g.rcTlPlot.right - g.rcTlPlot.left);
    double vis = plotW / g.pxPerSec;
    double dur = TotalDuration();
    if (dur <= 0.0 || vis >= dur) return RECT{ tr.left, tr.top + 1, tr.right, tr.bottom - 1 };
    int thumbW = (int)((double)trackW * vis / dur + 0.5);
    if (thumbW < 24) thumbW = 24;
    if (thumbW > trackW) thumbW = trackW;
    double maxStart = dur - vis;
    double frac = maxStart > 1e-9 ? g.viewStart / maxStart : 0.0;
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    int x = tr.left + (int)(frac * (double)(trackW - thumbW) + 0.5);
    return RECT{ x, tr.top + 1, x + thumbW, tr.bottom - 1 };
}

// ---------------------------------------------------------------- 预览几何
RECT PreviewInnerRect() {
    RECT r = g.rcPreview;
    int pw = r.right - r.left, ph = r.bottom - r.top;
    if (pw < 40 || ph < 40) return RECT{ r.left, r.top, r.left + 1, r.top + 1 };
    int iw = pw - 8, ih = ph - 8;
    if (iw * 9 > ih * 16) iw = ih * 16 / 9; else ih = iw * 9 / 16;
    int ix = r.left + (pw - iw) / 2, iy = r.top + (ph - ih) / 2;
    return RECT{ ix, iy, ix + iw, iy + ih };
}

// RPE Next previewViewport / previewPositionScale：统一 16:9 逻辑画布 1350×759.375，
// 线/音符的本地 Y 坐标再乘 positionScale.y=0.84375（否则绝对坐标会被压到屏幕外）。
static void PreviewMetrics(double* scale, double* psx, double* psy) {
    RECT in = PreviewInnerRect();
    double iw = (double)(in.right - in.left), ih = (double)(in.bottom - in.top);
    double ratio = ih > 0.5 ? iw / ih : 16.0 / 9.0;
    double lw = 900.0 * ratio < 1350.0 ? 900.0 * ratio : 1350.0;
    double lh = 1350.0 / ratio < 900.0 ? 1350.0 / ratio : 900.0;
    double s = iw / lw;
    double s2 = ih / lh;
    if (s2 < s) s = s2;
    if (scale) *scale = s;
    if (psx) *psx = ratio / 1.5 < 1.0 ? ratio / 1.5 : 1.0;
    if (psy) *psy = 1.5 / ratio < 1.0 ? 1.5 / ratio : 1.0;
}

void PreviewScreenPos(double wx, double wy, int* sx, int* sy) {
    RECT in = PreviewInnerRect();
    double s, psx, psy;
    PreviewMetrics(&s, &psx, &psy);
    double cx = (in.left + in.right) * 0.5, cy = (in.top + in.bottom) * 0.5;
    if (sx) *sx = (int)floor(cx + wx * s + 0.5);
    if (sy) *sy = (int)floor(cy - wy * s + 0.5);
}

static bool PtInR(const RECT& r, POINT p) { return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom; }

bool HitPreviewNote(POINT pt, int* lineIdx, int* noteIdx) {
    RECT in = PreviewInnerRect();
    if (pt.x < in.left || pt.x >= in.right || pt.y < in.top || pt.y >= in.bottom) return false;
    EnsureCompiled();
    double s, psx, psy;
    PreviewMetrics(&s, &psx, &psy);
    double cx = (in.left + in.right) * 0.5, cy = (in.top + in.bottom) * 0.5;
    double audioSec = g.playing ? g.playTime : AudioSecOfFrame(g.frame);
    double sec = ChartSecOfAudio(audioSec);
    int bestL = -1, bestN = -1;
    double bestScore = 1e18;
    std::vector<LState> allLs;
    EvalAllLinesAt(g.cc, g.chart, sec, allLs, psx, psy);
    for (int pass = 0; pass < 2; pass++) {
        for (size_t zi = 0; zi < g.cc.zOrder.size(); zi++) {
            int li = g.cc.zOrder[zi];
            if (li < 0 || li >= (int)g.chart.lines.size()) continue;
            const Line& L = g.chart.lines[(size_t)li];
            if (li >= (int)allLs.size()) continue;
            const LState& ls = allLs[(size_t)li];
            for (size_t ni = 0; ni < L.notes.size(); ni++) {
                const Note& n = L.notes[ni];
                NoteGeo ng = EvalNoteAt(g.cc, g.chart, li, (int)ni, ls, sec, psx, psy);
                if (!ng.visible) continue;
                double alpha = ng.alpha / 255.0;
                if (alpha <= 0.02) continue;
                double nx = cx + ng.x * s, ny = cy - ng.y * s;
                double wpx = 175.0 * n.size * s;
                if (wpx < 12) wpx = 12;
                double hpx = wpx * 0.24;
                int texI = (n.type == 2) ? SKIN_HOLD : (n.type == 3 ? SKIN_FLICK : (n.type == 4 ? SKIN_DRAG : SKIN_CLICK));
                if (SkinHas((SkinTex)texI) && SkinW((SkinTex)texI) > 0)
                    hpx = wpx * (double)SkinH((SkinTex)texI) / (double)SkinW((SkinTex)texI);
                double dx = (double)pt.x - nx, dy = (double)pt.y - ny;
                // 反旋转到音符局部坐标后再做矩形命中
                double ar = ls.rot * kPi / 180.0, ca = cos(ar), sa = sin(ar);
                double ldx = dx * ca + dy * sa, ldy = -dx * sa + dy * ca;
                double hw = wpx * 0.5 + 6.0, hh = hpx * 0.5 + 7.0;
                if (fabs(ldx) <= hw && fabs(ldy) <= hh) {
                    double score = fabs(ldy) * 0.5 + fabs(ldx) * 0.05;
                    if (score < bestScore) { bestScore = score; bestL = li; bestN = (int)ni; }
                } else if (n.type == 2 && ng.activeHold) {
                    double ex = cx + ng.tx * s, ey = cy - ng.ty * s;
                    // 点是否靠近头尾连线（Hold 身体）
                    double vx = ex - nx, vy = ey - ny;
                    double len2 = vx * vx + vy * vy;
                    if (len2 > 1.0) {
                        double t = (dx * vx + dy * vy) / len2;
                        if (t >= 0.0 && t <= 1.0) {
                            double px = nx + vx * t, py = ny + vy * t;
                            double d = sqrt((pt.x - px) * (pt.x - px) + (pt.y - py) * (pt.y - py));
                            double bodyW = wpx * 0.46 * 0.5 + 6.0;
                            if (d <= bodyW) {
                                double score = d + 80.0;
                                if (score < bestScore) { bestScore = score; bestL = li; bestN = (int)ni; }
                            }
                        }
                    }
                }
            }
        }
        if (bestL >= 0) break;
    }
    if (bestL < 0) return false;
    if (lineIdx) *lineIdx = bestL;
    if (noteIdx) *noteIdx = bestN;
    return true;
}

bool HitTimelineNote(POINT pt, int* idx, bool* onTail) {
    if (g.rcTlNotes.right <= g.rcTlNotes.left) return false;
    if (pt.x < g.rcTlPlot.left || pt.x > g.rcTlPlot.right) return false;
    if (pt.y < g.rcTlNotes.top || pt.y > g.rcTlNotes.bottom) return false;
    EnsureCompiled();
    const Line& L = g.chart.CurLine();
    double factor = L.bpmFactor > 0.01 ? L.bpmFactor : 1.0;
    // 先找 Hold 尾部手柄
    for (int i = (int)L.notes.size() - 1; i >= 0; i--) {
        const Note& n = L.notes[(size_t)i];
        if (n.type != 2) continue;
        int bxL = 0, bxR = 0;
        TimelineNoteBarXRange(n, factor, &bxL, &bxR);
        if (fabs(pt.x - bxR) <= 6.0) {
            if (idx) *idx = i;
            if (onTail) *onTail = true;
            return true;
        }
    }
    for (int i = (int)L.notes.size() - 1; i >= 0; i--) {
        const Note& n = L.notes[(size_t)i];
        int x0 = 0, x1 = 0;
        TimelineNoteBarXRange(n, factor, &x0, &x1);
        int wd = x1 - x0;
        if (pt.x >= x0 - 3 && pt.x <= x0 + wd + 3) {
            if (idx) *idx = i;
            if (onTail) *onTail = false;
            return true;
        }
    }
    return false;
}

bool HitTimelineEvent(POINT pt, int* track, int* idx, int* part) {
    if (pt.x < g.rcTlPlot.left || pt.x > g.rcTlPlot.right) return false;
    if (g.rcTlPlot.right <= g.rcTlPlot.left) return false;
    int trHit = -1;
    for (int t = 0; t < TR_COUNT; t++) {
        if (pt.y >= g.rcTlRows[t].top && pt.y <= g.rcTlRows[t].bottom) { trHit = t; break; }
    }
    if (trHit < 0) return false;
    EnsureCompiled();
    const Line& L = g.chart.CurLine();
    double factor = L.bpmFactor > 0.01 ? L.bpmFactor : 1.0;
    const Layer& ly = g.chart.CurLayer();
    const std::vector<Ev>& v = ly.tr[trHit];
    // 先找两端手柄
    for (int pass = 0; pass < 2; pass++) {
        for (int i = (int)v.size() - 1; i >= 0; i--) {
            const Ev& ev = v[(size_t)i];
            double fx0 = XOfTime(AudioOfChartSec(g.cc.tempo.Sec(ev.start, factor)));
            double fx1 = XOfTime(AudioOfChartSec(g.cc.tempo.Sec(ev.end, factor)));
            if (fx1 < fx0) std::swap(fx0, fx1);
            int x0 = (int)floor(fx0 + 0.5), x1 = (int)floor(fx1 + 0.5);
            int wd = x1 - x0; if (wd < 8) wd = 8;
            if (pass == 0) {
                if (fabs(pt.x - x0) <= 5.0) { if (track) *track = trHit; if (idx) *idx = i; if (part) *part = 1; return true; }
                if (fabs(pt.x - (x0 + wd)) <= 5.0) { if (track) *track = trHit; if (idx) *idx = i; if (part) *part = 2; return true; }
            } else {
                if (pt.x >= x0 - 2 && pt.x <= x0 + wd + 2) { if (track) *track = trHit; if (idx) *idx = i; if (part) *part = 0; return true; }
            }
        }
    }
    if (track) *track = trHit;
    if (idx) *idx = -1;
    if (part) *part = 0;
    return false;
}

// ---------------------------------------------------------------- 输入框绘制（mp3_analyzer 同款）
//  - 非编辑态：数值右对齐（右内边距 4），文字左对齐（文字型框）
//  - 编辑态：文字原地不动（切入编辑不跳动），光标落在点到的字符间，蓝底白字选区，
//            超长左滚；光标为白色竖线（RGB 248,250,252）贯穿整行文字高度
//  - ▲▼：各自带边框的小格（与 mp3_analyzer 的 DrawEditBox 相同），悬停变亮
static void PaintBox(HDC dc, int id, const RECT& r, bool arrows, bool hitEnabled) {
    if (r.right <= r.left) return;
    bool en = BoxEnabled(id);
    bool editing = (g.activeBox == id) && en;
    FillC(dc, r, C_EDIT);
    FrameC(dc, r, editing ? C_ACCENT : (en ? C_BORDER : RGB(30, 38, 50)));
    RECT tr = r;
    if (arrows && en) tr.right -= 18;
    bool am = false;
    int mode = BoxModeOf(id, &am);
    if (!en) {
        RECT tt = tr; tt.right -= 6;
        DrawT(dc, tt, L"—", C_DIM, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, g_fUi);
    } else {
        COLORREF tc = editing ? C_EDIT_ACT : C_EDIT_TXT;
        std::wstring txt = BoxGetText(id);
        if (!editing) {
            if (mode == BM_TEXT) {
                RECT tt = tr; tt.left += 5; tt.right -= 4;
                DrawTextClip(dc, tt, txt, tc, DT_LEFT | DT_VCENTER | DT_SINGLELINE, g_fUi);
            } else {
                RECT tt = tr; tt.left += 2; tt.right -= 4;   // 与 BoxTextLeft 的右内边距 4 完全一致
                DrawTextClip(dc, tt, txt, tc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, g_fUi);
            }
        } else {
            EditBox& e = g.boxEd[id];
            HFONT of = (HFONT)SelectObject(dc, g_fUi);
            SIZE full;
            full.cx = full.cy = 0;
            if (!e.buf.empty()) GetTextExtentPoint32W(dc, e.buf.c_str(), (int)e.buf.size(), &full);
            int x0;
            if (mode == BM_TEXT) {
                x0 = tr.left + 5;
            } else {
                x0 = BoxTextLeft(dc, g_fUi, e, tr, full.cx, e.cursor, true);
            }
            int saved = SaveDC(dc);
            IntersectClipRect(dc, tr.left + 1, r.top + 2, tr.right - 1, r.bottom - 2);
            int sa = 0, sb = 0;
            bool hasSel = BoxSel(e, sa, sb);
            int saW = 0, sbW = 0;
            if (hasSel) {
                SIZE a, b;
                a.cx = a.cy = b.cx = b.cy = 0;
                if (sa > 0) GetTextExtentPoint32W(dc, e.buf.c_str(), sa, &a);
                if (sb > 0) GetTextExtentPoint32W(dc, e.buf.c_str(), sb, &b);
                saW = a.cx; sbW = b.cx;
                RECT sr = { x0 + saW, r.top + 3, x0 + sbW, r.bottom - 3 };
                if (sr.right > sr.left) FillC(dc, sr, C_SELBLUE);
                SetTextColor(dc, RGB(255, 255, 255));
            } else {
                SetTextColor(dc, tc);
            }
            SetBkMode(dc, TRANSPARENT);
            RECT tt = { x0, r.top, x0 + full.cx + 4, r.bottom };
            DrawTextW(dc, e.buf.c_str(), (int)e.buf.size(), &tt, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            // 白色竖光标，贯穿文字高度，始终夹在框内
            SIZE sc;
            sc.cx = sc.cy = 0;
            if (e.cursor > 0) GetTextExtentPoint32W(dc, e.buf.c_str(), e.cursor, &sc);
            int cx = x0 + sc.cx;
            if (cx < r.left + 2) cx = r.left + 2;
            if (cx > tr.right - 2) cx = tr.right - 2;
            RECT cr = { cx, r.top + 3, cx + 1, r.bottom - 3 };
            FillC(dc, cr, RGB(248, 250, 252));
            RestoreDC(dc, saved);
            SelectObject(dc, of);
        }
    }
    if (arrows && en && hitEnabled) {
        RECT up = { r.right - 17, r.top + 1, r.right - 1, (r.top + r.bottom) / 2 };
        RECT dn = { r.right - 17, (r.top + r.bottom) / 2, r.right - 1, r.bottom - 1 };
        bool hUp = PtInR(up, g.lastMouse);
        bool hDn = PtInR(dn, g.lastMouse);
        RECT ups[2] = { up, dn };
        for (int k = 0; k < 2; k++) {
            RECT rr = ups[k];
            FillC(dc, rr, (k == 0 ? hUp : hDn) ? C_BTNH : C_PANEL);
            FrameC(dc, rr, C_BORDER);
            int cx = (rr.left + rr.right) / 2, cy = (rr.top + rr.bottom) / 2;
            POINT p[3];
            if (k == 0) { p[0].x = cx - 4; p[0].y = cy + 3; p[1].x = cx + 4; p[1].y = cy + 3; p[2].x = cx; p[2].y = cy - 2; }
            else        { p[0].x = cx - 4; p[0].y = cy - 3; p[1].x = cx + 4; p[1].y = cy - 3; p[2].x = cx; p[2].y = cy + 2; }
            HBRUSH br = CreateSolidBrush(RGB(150, 170, 194));
            HGDIOBJ ob = SelectObject(dc, br);
            HGDIOBJ op = SelectObject(dc, GetStockObject(NULL_PEN));
            Polygon(dc, p, 3);
            SelectObject(dc, op);
            SelectObject(dc, ob);
            DeleteObject(br);
        }
    }
}

int UiCursorPosInBox(int id, int clickX) {
    if (!g.hwnd) return 0;
    // 优先取指针正好落在其中的那个命中区（同一 id 可能在顶栏和右栏各有一个框）
    const BoxHit* hit = nullptr;
    int bestD = 1 << 30;
    for (size_t i = 0; i < g.boxHits.size(); i++) {
        if (g.boxHits[i].id != id) continue;
        const RECT& rr = g.boxHits[i].r;
        if (clickX >= rr.left && clickX <= rr.right) { hit = &g.boxHits[i]; break; }
        int d = (clickX < rr.left) ? (rr.left - clickX) : (clickX - rr.right);
        if (d < bestD) { bestD = d; hit = &g.boxHits[i]; }
    }
    if (!hit) return 0;
    HDC dc = GetDC(g.hwnd);
    HFONT of = (HFONT)SelectObject(dc, g_fUi);
    EditBox& e = g.boxEd[id];
    RECT tr = hit->r;
    if (hit->arrows) tr.right -= 18;
    bool am = false;
    int mode = BoxModeOf(id, &am);
    int pos = 0;
    if (mode == BM_TEXT) {
        int x0 = tr.left + 5;
        int best = 0, bestDist = 1 << 30;
        int len = (int)e.buf.size();
        for (int i = 0; i <= len; i++) {
            SIZE sz; sz.cx = sz.cy = 0;
            if (i > 0) GetTextExtentPoint32W(dc, e.buf.c_str(), i, &sz);
            int px = x0 + sz.cx;
            int d = px - clickX; if (d < 0) d = -d;
            if (d < bestDist) { bestDist = d; best = i; }
        }
        pos = best;
    } else {
        pos = BoxCursorFromX(dc, g_fUi, e, tr, clickX);
    }
    SelectObject(dc, of);
    ReleaseDC(g.hwnd, dc);
    return pos;
}

// ---------------------------------------------------------------- 按钮绘制
static void PaintBtn(HDC dc, const Btn& b, bool hovered, bool pressed) {
    COLORREF bg = pressed ? RGB(28, 72, 125) : (b.active ? C_BTNA : (hovered ? C_BTNH : C_BTN));
    RECT r = b.r;
    FillC(dc, r, bg);
    FrameC(dc, r, (hovered || pressed || b.active) ? C_ACCENT : C_BORDER);
    RECT tr = r;
    if (pressed) { tr.top += 1; tr.bottom += 1; }
    DrawTextClip(dc, tr, b.label, (pressed || b.active) ? RGB(255, 255, 255) : C_TEXT,
                 DT_CENTER | DT_VCENTER | DT_SINGLELINE, g_fUi);
}

static void PaintBtns(HDC dc, const std::vector<Btn>& v) {
    for (size_t i = 0; i < v.size(); i++)
        PaintBtn(dc, v[i], v[i].id == g.hoverBtn, v[i].id == g.pressBtn);
}

// ---------------------------------------------------------------- 预览区
// 生成与 GPU 背景一致的 CPU 背景缓冲（BGRA，已压暗），供噪域星屑取色
static void BuildPreviewBgBuffer(int w, int h, std::vector<unsigned char>& bgra) {
    bgra.assign((size_t)w * h * 4, 0);
    std::vector<unsigned char> pix;
    int bw = 0, bh = 0;
    if (BgLoaded() && BgReadPixels(pix, bw, bh) && bw > 0 && bh > 0) {
        double scale = std::max((double)w / bw, (double)h / bh);
        double srcW = w / scale, srcH = h / scale;
        double ox = (bw - srcW) * 0.5, oy = (bh - srcH) * 0.5;
        for (int y = 0; y < h; y++) {
            int sy = (int)floor(oy + (y + 0.5) / scale);
            if (sy < 0) sy = 0; if (sy >= bh) sy = bh - 1;
            for (int x = 0; x < w; x++) {
                int sx = (int)floor(ox + (x + 0.5) / scale);
                if (sx < 0) sx = 0; if (sx >= bw) sx = bw - 1;
                const unsigned char* sp = &pix[((size_t)sy * bw + sx) * 4];
                unsigned char* dp = &bgra[((size_t)y * w + x) * 4];
                dp[0] = (unsigned char)(sp[0] * 0.36f + 0.5f);
                dp[1] = (unsigned char)(sp[1] * 0.36f + 0.5f);
                dp[2] = (unsigned char)(sp[2] * 0.36f + 0.5f);
                dp[3] = 255;
            }
        }
    } else {
        for (size_t i = 0; i < (size_t)w * h; i++) {
            bgra[i * 4 + 0] = 27; bgra[i * 4 + 1] = 20; bgra[i * 4 + 2] = 18; bgra[i * 4 + 3] = 255;
        }
    }
}

static void PaintPreview(HDC dc) {
    RECT r = g.rcPreview;
    FillC(dc, r, RGB(10, 12, 16));
    int pw = r.right - r.left, ph = r.bottom - r.top;
    if (pw < 40 || ph < 40) return;
    RECT inner = PreviewInnerRect();
    int ix = inner.left, iy = inner.top, iw = inner.right - inner.left, ih = inner.bottom - inner.top;
    // 场景（背景 / 判定线 / 音符 / 打击特效）优先交给 D3D11 GPU 渲染；失败自动回退 GDI+
    bool gpu = PreviewGpuBegin(iw, ih);
    int saved = 0;
    if (gpu) {
        PreviewGpuBackground();
    } else {
        if (BgLoaded()) BgDraw(dc, ix, iy, iw, ih);
        else FillC(dc, inner, RGB(18, 20, 27));
        saved = SaveDC(dc);
        IntersectClipRect(dc, ix, iy, ix + iw, iy + ih);
    }

    // 网格已移除：预览区只显示曲绘背景、判定线和音符

    double s, psx, psy;
    PreviewMetrics(&s, &psx, &psy);
    double cx = ix + iw * 0.5;
    double cy = iy + ih * 0.5;

    EnsureCompiled();
    double audioSec = g.playing ? g.playTime : AudioSecOfFrame(g.frame);
    double sec = ChartSecOfAudio(audioSec);

    // 噪域（blockAreaList）：官方 1/8 屏掩码 + 位移撕边 + EdgeMask 描边 + ActiveBlock 合成
    if (!g.chart.blocks.empty()) {
        std::vector<unsigned char> bgBuf, ovBuf;
        BuildPreviewBgBuffer(iw, ih, bgBuf);
        if (RenderBlockOverlay(g.chart.blocks, sec, iw, ih, bgBuf.data(), ovBuf)) {
            if (gpu) {
                PreviewGpuOverlay(ovBuf.data(), iw, ih);
            } else {
                BITMAPINFO bi;
                memset(&bi, 0, sizeof(bi));
                bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bi.bmiHeader.biWidth = iw;
                bi.bmiHeader.biHeight = -ih;
                bi.bmiHeader.biPlanes = 1;
                bi.bmiHeader.biBitCount = 32;
                bi.bmiHeader.biCompression = BI_RGB;
                HDC mem = CreateCompatibleDC(dc);
                void* bits = nullptr;
                HBITMAP hb = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
                if (mem && hb && bits) {
                    memcpy(bits, ovBuf.data(), ovBuf.size());
                    HGDIOBJ old = SelectObject(mem, hb);
                    BLENDFUNCTION bf;
                    bf.BlendOp = AC_SRC_OVER; bf.BlendFlags = 0;
                    bf.SourceConstantAlpha = 255; bf.AlphaFormat = AC_SRC_ALPHA;
                    AlphaBlend(dc, ix, iy, iw, ih, mem, 0, 0, iw, ih, bf);
                    SelectObject(mem, old);
                }
                if (hb) DeleteObject(hb);
                if (mem) DeleteDC(mem);
            }
        }
    }
    // 旧版手绘锯齿边已被上面的官方管线取代（保留循环条件恒假，避免删除大段代码出错）
    for (size_t bi = 0; bi < 0; bi++) {
        const BlockArea& blk = g.chart.blocks[bi];
        BlockEvalState bs = EvalBlockArea(blk, sec);
        if (!bs.visible || bs.alpha <= 0.004f) continue;
        SkinTex ntex = bs.active ? SKIN_NOISE_ON : SKIN_NOISE_OFF;
        bool hasTex = SkinHas(ntex) && SkinW(ntex) > 0 && SkinH(ntex) > 0;
        float ca = bs.alpha;
        auto DrawQ = [&](const float sx4[4], const float sy4[4]) {
            if (gpu) {
                float gx[4], gy[4];
                for (int k = 0; k < 4; k++) { gx[k] = sx4[k] - ix; gy[k] = sy4[k] - iy; }
                if (hasTex) {
                    PreviewGpuQuad((int)ntex, gx, gy, 1.0f, 1.0f, 1.0f, ca);
                } else {
                    float r = bs.active ? 0.42f : 0.78f, gg = bs.active ? 0.06f : 0.24f, b = bs.active ? 0.08f : 0.24f;
                    float a = bs.active ? 0.82f * ca : 0.38f * ca;
                    PreviewGpuQuad(-1, gx, gy, r, gg, b, a);
                }
            } else if (hasTex) {
                double cxp = (sx4[0] + sx4[2]) * 0.5, cyp = (sy4[0] + sy4[2]) * 0.5;
                double ww = hypot(sx4[1] - sx4[0], sy4[1] - sy4[0]);
                double hh = hypot(sx4[3] - sx4[0], sy4[3] - sy4[0]);
                double degS = atan2(sy4[1] - sy4[0], sx4[1] - sx4[0]) * 180.0 / 3.14159265358979323846;
                SkinDrawRot(dc, ntex, (float)cxp, (float)cyp, (float)ww, (float)hh, (float)degS, ca);
            } else {
                COLORREF col = bs.active ? RGB(107, 15, 20) : RGB(199, 61, 61);
                HBRUSH br = CreateSolidBrush(col);
                HGDIOBJ oldBr = SelectObject(dc, br);
                POINT pts[4];
                for (int k = 0; k < 4; k++) { pts[k].x = (int)floor(sx4[k] + 0.5); pts[k].y = (int)floor(sy4[k] + 0.5); }
                Polygon(dc, pts, 4);
                SelectObject(dc, oldBr);
                DeleteObject(br);
            }
        };
        float sx4[4], sy4[4];
        float sxMin = 1e9f, syMin = 1e9f, sxMax = -1e9f, syMax = -1e9f;
        for (int k = 0; k < 4; k++) {
            double px = ix + bs.x[k] * iw;
            double py = iy + (1.0 - bs.y[k]) * ih;
            sx4[k] = (float)px; sy4[k] = (float)py;
            if (sx4[k] < sxMin) sxMin = sx4[k];
            if (sx4[k] > sxMax) sxMax = sx4[k];
            if (sy4[k] < syMin) syMin = sy4[k];
            if (sy4[k] > syMax) syMax = sy4[k];
        }
        (void)blk.isSubtract;   // 单独出现时普通/反转噪域视觉相同（叠加规则不同）；统一按矩形铺噪+动态锯齿边渲染
        DrawQ(sx4, sy4);

        // 流动的锯齿噪域边缘：沿四条边做“分块随机偏移”，偏移图案随时间沿边流动；
        // 激活深红：亮红粉色边；未激活浅红：浅粉边。
        {
            double cxs = (sx4[0] + sx4[1] + sx4[2] + sx4[3]) * 0.25;
            double cys = (sy4[0] + sy4[1] + sy4[2] + sy4[3]) * 0.25;
            COLORREF edgeCol = bs.active ? RGB(255, 58, 86) : RGB(255, 150, 168);
            float edgeA = bs.active ? 0.95f * ca : 0.55f * ca;
            // 视觉用确定性的分段随机：同一位置在同一个 1/8 秒片内保持方块状，下一片跳变成流动感
            auto H = [](long long a, long long b) -> double {
                unsigned long long x = (unsigned long long)a * 0x9E3779B97F4A7C15ULL + (unsigned long long)b * 0xC2B2AE3D27D4EB4FULL;
                x ^= x >> 33; x *= 0xFF51AFD7ED558CCDULL; x ^= x >> 33; x *= 0xC4CEB9FE1A85EC53ULL; x ^= x >> 33;
                return (double)(x & 0xFFFFFFULL) / (double)0xFFFFFF;
            };
            int tb = (int)floor(sec * 8.0);
            for (int e = 0; e < 4; e++) {
                double ax = sx4[e], ay = sy4[e];
                double bx = sx4[(e + 1) & 3], by = sy4[(e + 1) & 3];
                double dx = bx - ax, dy = by - ay;
                double len = hypot(dx, dy);
                if (len < 6.0) continue;
                double nx = dy / len, ny = -dx / len;
                double mx = (ax + bx) * 0.5, my = (ay + by) * 0.5;
                if ((mx - cxs) * nx + (my - cys) * ny < 0) { nx = -nx; ny = -ny; }   // 朝外
                int n = (int)ceil(len / 8.0);
                if (n < 3) n = 3;
                if (n > 160) n = 160;
                std::vector<POINT> pts;
                pts.reserve((size_t)n + 1);
                double travel = sec * 46.0 * ((e & 1) ? 1.0 : -1.0);   // 沿边方向流动
                for (int k = 0; k <= n; k++) {
                    double f = (double)k / (double)n;
                    double along = f * len;
                    double pos = along + travel;
                    long long bin = (long long)floor(pos / 15.0);
                    double r = H(bin * 131 + e * 977 + 11, tb * 17 + e);
                    double amp = bs.active ? 7.0 : 4.5;
                    double off = floor(r * 5.0 - 2.0) * (amp / 2.0);         // 分块台阶（-amp ~ +amp）
                    if (r > 0.94) off += (bs.active ? 11.0 : 6.0);           // 偶发方形突刺
                    double px = ax + dx * f + nx * off;
                    double py = ay + dy * f + ny * off;
                    POINT p;
                    if (gpu) { p.x = (LONG)floor(px - ix + 0.5); p.y = (LONG)floor(py - iy + 0.5); }
                    else { p.x = (LONG)floor(px + 0.5); p.y = (LONG)floor(py + 0.5); }
                    pts.push_back(p);
                }
                if (gpu) {
                    for (int k = 0; k + 1 <= n; k++) {
                        PreviewGpuLine((float)pts[(size_t)k].x, (float)pts[(size_t)k].y,
                                       (float)pts[(size_t)k + 1].x, (float)pts[(size_t)k + 1].y,
                                       4.5f, 1.0f, 0.15f, 0.30f, 0.24f * edgeA);
                    }
                    for (int k = 0; k + 1 <= n; k++) {
                        PreviewGpuLine((float)pts[(size_t)k].x, (float)pts[(size_t)k].y,
                                       (float)pts[(size_t)k + 1].x, (float)pts[(size_t)k + 1].y,
                                       1.7f, GetRValue(edgeCol) / 255.0f, GetGValue(edgeCol) / 255.0f, GetBValue(edgeCol) / 255.0f, edgeA);
                    }
                } else {
                    COLORREF gcol = LerpColor(RGB(10, 12, 18), edgeCol, 0.35 * edgeA);
                    HPEN glowPen = CreatePen(PS_SOLID, 5, gcol);
                    HGDIOBJ oldPen = SelectObject(dc, glowPen);
                    Polyline(dc, pts.data(), (int)pts.size());
                    SelectObject(dc, oldPen); DeleteObject(glowPen);
                    COLORREF coreCol = LerpColor(RGB(10, 12, 18), edgeCol, edgeA);
                    HPEN corePen = CreatePen(PS_SOLID, 2, coreCol);
                    oldPen = SelectObject(dc, corePen);
                    Polyline(dc, pts.data(), (int)pts.size());
                    SelectObject(dc, oldPen); DeleteObject(corePen);
                }
            }
        }
    }

    // 判定线（与 RPE Next 一致：先适配 positionScale，再按父线合成；每帧只求值一次所有线）
    std::vector<LState> allLs;
    EvalAllLinesAt(g.cc, g.chart, sec, allLs, psx, psy);
    int selLine = -1, selNote = -1;
    if (g.selKind == 1 && g.selNoteIdx >= 0) { selLine = g.selLine; selNote = g.selNoteIdx; }
    for (size_t zi = 0; zi < g.cc.zOrder.size(); zi++) {
        int li = g.cc.zOrder[zi];
        if (li < 0 || li >= (int)g.chart.lines.size() || li >= (int)allLs.size()) continue;
        const Line& L = g.chart.lines[(size_t)li];
        const LState& ls = allLs[(size_t)li];
        int a = (int)floor(ls.alpha + 0.5);
        if (a <= 0) continue;                 // 只隐藏判定线本身；音符不随判定线 alpha 隐藏（RPE Next）
        if (a > 255) a = 255;
        double ang = ls.rot * kPi / 180.0;
        double cs = cos(ang), sn = sin(ang);
        // RPE Next：判定线默认宽 4000 逻辑单位，anchor 决定不对称延伸
        double lx0 = -4000.0 * L.anchorX, lx1 = 4000.0 * (1.0 - L.anchorX);
        double ly = (L.anchorY - 0.5) * 7.5;
        double w1x = ls.x + lx0 * cs + ly * sn, w1y = ls.y - lx0 * sn + ly * cs;
        double w2x = ls.x + lx1 * cs + ly * sn, w2y = ls.y - lx1 * sn + ly * cs;
        bool cur = (li == g.chart.curLine);
        COLORREF rawc = cur ? RGB(255, 216, 110) : RGB(232, 236, 244);
        if (gpu) {
            double s1x = cx + w1x * s, s1y = cy - w1y * s;
            double s2x = cx + w2x * s, s2y = cy - w2y * s;
            float lr = GetRValue(rawc) / 255.0f, lg = GetGValue(rawc) / 255.0f, lb = GetBValue(rawc) / 255.0f;
            float la = (float)((double)a / 255.0);
            PreviewGpuLine((float)(s1x - ix), (float)(s1y - iy), (float)(s2x - ix), (float)(s2y - iy),
                           cur ? 3.0f : 2.0f, lr, lg, lb, la);
            double ax = cx + ls.x * s, ay = cy - ls.y * s;
            double txx = cx + (ls.x + sn * 20.0) * s, tyy = cy - (ls.y + cs * 20.0) * s;
            PreviewGpuLine((float)(ax - ix), (float)(ay - iy), (float)(txx - ix), (float)(tyy - iy),
                           2.0f, lr, lg, lb, la);
        } else {
            COLORREF lc = LerpColor(RGB(14, 16, 22), rawc, (double)a / 255.0);
            HPEN pen = CreatePen(PS_SOLID, cur ? 3 : 2, lc);
            HGDIOBJ old = SelectObject(dc, pen);
            MoveToEx(dc, (int)floor(cx + w1x * s + 0.5), (int)floor(cy - w1y * s + 0.5), nullptr);
            LineTo(dc, (int)floor(cx + w2x * s + 0.5), (int)floor(cy - w2y * s + 0.5));
            MoveToEx(dc, (int)floor(cx + ls.x * s + 0.5), (int)floor(cy - ls.y * s + 0.5), nullptr);
            LineTo(dc, (int)floor(cx + (ls.x + sn * 22.0) * s + 0.5), (int)floor(cy - (ls.y + cs * 22.0) * s + 0.5));
            SelectObject(dc, old);
            DeleteObject(pen);
        }
    }

    // 音符（RPE Next renderPasses：先所有 Hold，再所有普通音符；按 zOrder 绘制判定线顺序）
    if (!gpu && g_skin.loaded) SkinBatchBegin(dc);   // 整帧音符共用一个 GDI+ Graphics，只 Flush 一次
    for (int pass = 0; pass < 2; pass++) {
        for (size_t zi = 0; zi < g.cc.zOrder.size(); zi++) {
            int li = g.cc.zOrder[zi];
            if (li < 0 || li >= (int)g.chart.lines.size() || li >= (int)allLs.size()) continue;
            const Line& L = g.chart.lines[(size_t)li];
            const LState& ls = allLs[(size_t)li];
            if (ls.alpha < -1e-6) continue;   // RPE SceneRuntime.visibleNotes：仅负 alpha 时清空音符
            for (size_t ni = 0; ni < L.notes.size(); ni++) {
                const Note& n = L.notes[ni];
                bool isHold = (n.type == 2);
                if ((pass == 0) != isHold) continue;
                // 先按音符起止时间裁剪：整首歌成千上万个音符不再每帧逐个求值（远离当前时间的直接跳过）
                if (li < (int)g.cc.lines.size()) {
                    const CLine& clTime = g.cc.lines[(size_t)li];
                    if (ni < clTime.nStartSec.size() && ni < clTime.nEndSec.size()) {
                        double t0 = clTime.nStartSec[ni], t1 = clTime.nEndSec[ni];
                        // 速度冻结（speed=0）的判定线上，音符 floor 与当前线 floor 相同，会一直停在
                        // 判定线上（旧谱常见：黄 Drag 贴在长条底部充当“会变黄的判定线”）。
                        // 这类静态音符不能按起止时间 ±12s 裁掉，否则会整段消失。
                        bool frozenOnLine = ni < clTime.nStartFloor.size() && fabs(clTime.nStartFloor[ni] - ls.floor) < 1e-3;
                        if (!frozenOnLine && (t1 < sec - 12.0 || t0 > sec + 12.0)) continue;
                    }
                }
                NoteGeo ng = EvalNoteAt(g.cc, g.chart, li, (int)ni, ls, sec, psx, psy);
                if (!ng.visible) continue;
                double sx = cx + ng.x * s, sy = cy - ng.y * s;
                float alpha = (float)ClampD(ng.alpha / 255.0, 0.0, 1.0);
                if (alpha <= 0.004f) continue;
                double baseW = 175.0 * n.size * s;
                // 同时音符高亮：与 RPE Next 相同，使用官方材质包的 *_mh 贴图，并按 click_mh/click 宽度比放大
                const CLine& cli = g.cc.lines[(size_t)li];
                bool hl = ni < cli.nHighlight.size() && cli.nHighlight[ni] != 0;
                SkinTex mhTex = isHold ? SKIN_HOLD_MH : (n.type == 3 ? SKIN_FLICK_MH : (n.type == 4 ? SKIN_DRAG_MH : SKIN_CLICK_MH));
                if (hl && !(SkinHas(mhTex) && SkinW(mhTex) > 0)) hl = false;
                if (hl && SkinHas(SKIN_CLICK) && SkinW(SKIN_CLICK) > 0 && SkinW(SKIN_CLICK_MH) > 0) {
                    double hs = (double)SkinW(SKIN_CLICK_MH) / (double)SkinW(SKIN_CLICK);
                    if (hs > 0.1 && hs < 4.0) baseW *= hs;
                }
                if (baseW < 10) baseW = 10;
                if (baseW > 700) baseW = 700;
                // 视口裁剪：屏幕外音符不送入 GDI+
                {
                    double margin = baseW * 0.6 + 24.0;
                    double minx = sx, maxx = sx, miny = sy, maxy = sy;
                    if (isHold) {
                        double ex2 = cx + ng.tx * s, ey2 = cy - ng.ty * s;
                        if (ex2 < minx) minx = ex2; if (ex2 > maxx) maxx = ex2;
                        if (ey2 < miny) miny = ey2; if (ey2 > maxy) maxy = ey2;
                        margin = baseW * 0.6 + 40.0;
                    }
                    if (maxx < ix - margin || minx > ix + iw + margin || maxy < iy - margin || miny > iy + ih + margin)
                        continue;
                }
                SkinTex tex = hl ? mhTex : SKIN_CLICK;
                if (!hl) {
                    if (isHold) tex = SKIN_HOLD;
                    else if (n.type == 3) tex = SKIN_FLICK;
                    else if (n.type == 4) tex = SKIN_DRAG;
                }
                if (isHold) {
                    // 在判定线旋转后的局部系里始终画整条 Hold（头+身+尾）；
                    // 按住中是否保留头段由材质 info.yml 的 holdKeepHead 决定。
                    if (SkinHas(tex) && SkinW(tex) > 0) {
                        float ox = (float)(cx + ls.x * s), oy = (float)(cy - ls.y * s);
                        bool showHead = !ng.activeHold || g_skin.holdKeepHead;
                        int tPx = hl ? g_skin.holdAtlasMHW : g_skin.holdAtlasW;
                        int hPx = hl ? g_skin.holdAtlasMHH : g_skin.holdAtlasH;
                        if (gpu) {
                            PreviewGpuHold(ox - (float)ix, oy - (float)iy, (float)ls.rot,
                                           (float)(ng.lx * s), (float)(-ng.ly * s),
                                           (float)(ng.ltx * s), (float)(-ng.lty * s),
                                           (float)baseW, alpha, tPx, hPx,
                                           showHead, n.above ? 1 : -1, (int)tex);
                        } else {
                            SkinDrawHold(dc, ox, oy, (float)ls.rot,
                                         (float)(ng.lx * s), (float)(-ng.ly * s),
                                         (float)(ng.ltx * s), (float)(-ng.lty * s),
                                         (float)baseW, alpha, tPx, hPx,
                                         showHead, n.above ? 1 : -1, tex);
                        }
                    } else {
                        COLORREF rawc = NoteColor(n.type);
                        if (gpu) {
                            PreviewGpuRect((float)(sx - baseW * 0.5 - ix), (float)(sy - 5 - iy),
                                           (float)(sx + baseW * 0.5 - ix), (float)(sy + 5 - iy),
                                           GetRValue(rawc) / 255.0f, GetGValue(rawc) / 255.0f, GetBValue(rawc) / 255.0f, alpha);
                        } else {
                            RECT nr = { (int)(sx - baseW * 0.5), (int)(sy - 5), (int)(sx + baseW * 0.5), (int)(sy + 5) };
                            COLORREF col = LerpColor(RGB(14, 16, 22), rawc, (double)alpha);
                            FillC(dc, nr, col);
                        }
                    }
                    continue;
                }
                if (!SkinHas(tex) || SkinW(tex) <= 0) {
                    COLORREF rawc = NoteColor(n.type);
                    if (gpu) {
                        PreviewGpuRect((float)(sx - baseW * 0.5 - ix), (float)(sy - baseW * 0.14 - iy),
                                       (float)(sx + baseW * 0.5 - ix), (float)(sy + baseW * 0.14 - iy),
                                       GetRValue(rawc) / 255.0f, GetGValue(rawc) / 255.0f, GetBValue(rawc) / 255.0f, alpha);
                    } else {
                        RECT nr = { (int)(sx - baseW * 0.5), (int)(sy - baseW * 0.14), (int)(sx + baseW * 0.5), (int)(sy + baseW * 0.14) };
                        COLORREF col = LerpColor(RGB(14, 16, 22), rawc, (double)alpha);
                        FillC(dc, nr, col);
                        FrameC(dc, nr, RGB(20, 22, 28));
                    }
                } else {
                    double baseH = baseW * (double)SkinH(tex) / (double)SkinW(tex);
                    if (gpu)
                        PreviewGpuSprite((int)tex, (float)(sx - ix), (float)(sy - iy),
                                         (float)baseW, (float)baseH, (float)ls.rot, alpha);
                    else
                        SkinDrawRot(dc, tex, (float)sx, (float)sy, (float)baseW, (float)baseH, (float)ls.rot, alpha);
                }
            }
        }
    }
    // ---- 命中特效（严格按 RePhiEdit Next recentHits + drawHit + hitParticles）----
    if (g_skin.loaded && SkinHas(SKIN_HITFX) && g.playing && g.effectsSince < 1e17) {
        const double HOLD_INT = 20.0 / 120.0;
        double life = g_skin.hitFxDuration;
        if (life < 0.02) life = 0.5;
        double loBound = (sec - life > g.effectsSince) ? (sec - life) : g.effectsSince;
        std::vector<std::pair<double, std::vector<LState>>> hitStateCache;
        auto statesAt = [&](double t) -> const std::vector<LState>& {
            for (size_t k = 0; k < hitStateCache.size(); k++)
                if (fabs(hitStateCache[k].first - t) < 1e-9) return hitStateCache[k].second;
            std::vector<LState> st;
            EvalAllLinesAt(g.cc, g.chart, t, st, psx, psy);
            hitStateCache.push_back(std::make_pair(t, std::move(st)));
            return hitStateCache.back().second;
        };
        auto drawOneHit = [&](int li, int ni, double t, unsigned int seed) {
            const std::vector<LState>& st = statesAt(t);
            if (li < 0 || li >= (int)st.size()) return;
            NoteGeo ng = EvalNoteAt(g.cc, g.chart, li, ni, st[(size_t)li], t, psx, psy);
            double sx = cx + ng.x * s, sy = cy - ng.y * s;
            double sz = 175.0 * 1.4 * s;
            double margin = sz * 2.2;
            if (sx + margin < ix || sx - margin > ix + iw || sy + margin < iy || sy - margin > iy + ih) return;
            double age = sec - t;
            if (age < 0 || age >= life) return;
            if (gpu)
                PreviewGpuHitEffect((float)(sx - ix), (float)(sy - iy), (float)sz, (float)st[(size_t)li].rot,
                                    1.0f, age / life, seed);
            else
                SkinDrawHitEffect(dc, (float)sx, (float)sy, (float)sz, (float)st[(size_t)li].rot, 1.0f, age / life, seed);
        };
        for (int li = 0; li < (int)g.chart.lines.size() && li < (int)g.cc.lines.size(); li++) {
            const Line& L = g.chart.lines[(size_t)li];
            const CLine& cl = g.cc.lines[(size_t)li];
            for (size_t ni = 0; ni < L.notes.size(); ni++) {
                const Note& n = L.notes[(size_t)ni];
                if (n.isFake) continue;
                if (ni >= cl.nStartSec.size() || ni >= cl.nEndSec.size()) continue;
                double t0 = cl.nStartSec[ni], t1 = cl.nEndSec[ni];
                if (t0 > sec + 1e-9 || t1 < loBound - 1e-9) continue;
                if (n.type != 2) {
                    if (!(t0 > loBound + 1e-9 && t0 <= sec + 1e-9)) continue;
                    if (sec - t0 < 0 || sec - t0 >= life) continue;
                    drawOneHit(li, (int)ni, t0, (unsigned int)(li * 65537 + (int)ni));
                } else {
                    if (sec < t0) continue;
                    int firstP = (int)floor((loBound - t0) / HOLD_INT) + 1;
                    if (firstP < 0) firstP = 0;
                    int lastP = (int)floor((sec - t0) / HOLD_INT);
                    int maxP = (int)ceil((t1 - t0) / HOLD_INT - 1e-9) - 1;
                    if (lastP > maxP) lastP = maxP;
                    for (int p = firstP; p <= lastP; p++) {
                        double tp = t0 + p * HOLD_INT;
                        if (!(tp > loBound + 1e-9 && tp <= sec + 1e-9)) continue;
                        drawOneHit(li, (int)ni, tp, (unsigned int)(li * 65537 + (int)ni * 65537 + p));
                    }
                }
            }
        }
    }
    if (gpu) {
        // GPU 场景已经画完：提交并贴进窗口 DC，随后 HUD / 文字 / 选中框继续用 GDI+ 叠在上面
        PreviewGpuEnd(dc, ix, iy, iw, ih);
    } else {
        SkinBatchEnd();
    }

    // ---- 游戏 HUD：位置、字号与字体对齐 RPE Next（game-ui.mjs / ui/game-ui.mjs）----
    // 逻辑画布 1350×759.375：combonumber(67, 居中, y=.825) / combo(35, 居中, y=.7833) /
    // score(49, 右上, x=.6855, y=.8458)；连击数 <3 时隐藏，标签为小写 combo。
    {
        int total = 0, passed = 0;
        for (size_t li = 0; li < g.chart.lines.size() && li < g.cc.lines.size(); li++) {
            const Line& L = g.chart.lines[li];
            const CLine& cl = g.cc.lines[li];
            for (size_t ni = 0; ni < L.notes.size(); ni++) {
                if (L.notes[ni].isFake) continue;
                total++;
                // Phigros / Phira 判定：Hold 要整条过完判定线（按下准确 + 维持按压到音符完整）才计连击
                bool done;
                if (L.notes[ni].type == 2)
                    done = ni < cl.nEndSec.size() && cl.nEndSec[ni] <= sec + 1e-6;
                else
                    done = ni < cl.nStartSec.size() && cl.nStartSec[ni] <= sec + 1e-6;
                if (done) passed++;
            }
        }
        int score = total > 0 ? (int)llround(1000000.0 * passed / total) : 0;
        int hKey = (int)floor(s * 1000.0 + 0.5);
        static int fHudKey = -1;
        static HFONT fHudScore = nullptr, fHudAcc = nullptr, fHudCombo = nullptr, fHudComboLbl = nullptr;
        if (hKey != fHudKey || !fHudScore) {
            if (fHudScore) DeleteObject(fHudScore);
            if (fHudAcc) DeleteObject(fHudAcc);
            if (fHudCombo) DeleteObject(fHudCombo);
            if (fHudComboLbl) DeleteObject(fHudComboLbl);
            fHudKey = hKey;
            struct Face { const wchar_t* name; } ;
            const wchar_t* face = g_rpeFontLoaded ? L"cmdysj" : L"Segoe UI";
            auto mk = [&](double logicalPx) -> HFONT {
                int px = (int)floor(logicalPx * s + 0.5);
                if (px < 7) px = 7;
                return CreateFontW(-px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                   OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                   DEFAULT_PITCH | FF_DONTCARE, face);
            };
            fHudScore = mk(49.0);       // score
            fHudAcc = mk(26.0);         // 准确率（RPE 预览未单独显示，沿用同字体放在分数下方）
            fHudCombo = mk(67.0);       // combo 数字
            fHudComboLbl = mk(35.0);    // combo 标签
        }
        std::wstring sc = WFormat(L"%07d", score);
        std::wstring ac = (passed > 0) ? L"100.00%" : L"00.00%";
        double scoreX = cx + 641.16 * s, scoreY = cy - 357.1515 * s;
        double comboX = cx + 0.072 * s, comboNumY = cy - 334.6875 * s, comboLblY = cy - 289.6515 * s;
        int scoreR = (int)floor(scoreX + 0.5);
        int scoreT = (int)floor(scoreY + 0.5);
        // score：anchor right/top（右缘严格对齐 RPE 的 x=641.16 逻辑坐标）
        DrawTextClip(dc, RECT{ scoreR - 500, scoreT, scoreR, scoreT + (int)ceil(90 * s) },
                     sc, RGB(255, 255, 255), DT_RIGHT | DT_TOP | DT_SINGLELINE | DT_NOCLIP, fHudScore);
        // 准确率：分数正下方右对齐，字号比 score 小一档
        int accT = (int)floor(scoreY + 54.0 * s + 0.5);
        DrawTextClip(dc, RECT{ scoreR - 260, accT, scoreR, accT + (int)ceil(50 * s) },
                     ac, RGB(255, 255, 255), DT_RIGHT | DT_TOP | DT_SINGLELINE | DT_NOCLIP, fHudAcc);
        if (passed >= 3) {
            std::wstring cb = WFormat(L"%d", passed);
            int chNum = (int)ceil(67.0 * s * 1.25);
            int chLbl = (int)ceil(35.0 * s * 1.25);
            double cnx = floor(comboX + 0.5), cny = floor(comboNumY + 0.5), cly = floor(comboLblY + 0.5);
            DrawTextClip(dc, RECT{ (int)cnx - 200, (int)cny - chNum / 2, (int)cnx + 200, (int)cny + chNum / 2 },
                         cb, RGB(255, 255, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, fHudCombo);
            DrawTextClip(dc, RECT{ (int)cnx - 150, (int)cly - chLbl / 2, (int)cnx + 150, (int)cly + chLbl / 2 },
                         L"combo", RGB(255, 255, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, fHudComboLbl);
        }
    }

    // 批处理结束后单独画选中音符的白色高亮椭圆
    if (selLine >= 0 && selLine < (int)g.chart.lines.size() && selLine < (int)allLs.size() && selNote >= 0 &&
        selNote < (int)g.chart.lines[(size_t)selLine].notes.size()) {
        const Line& L = g.chart.lines[(size_t)selLine];
        const Note& n = L.notes[(size_t)selNote];
        const LState& ls = allLs[(size_t)selLine];
        {
            NoteGeo ng = EvalNoteAt(g.cc, g.chart, selLine, selNote, ls, sec, psx, psy);
            if (ng.visible) {
                double sx = cx + ng.x * s, sy = cy - ng.y * s;
                double baseW = 175.0 * n.size * s;
                if (baseW < 10) baseW = 10;
                if (baseW > 700) baseW = 700;
                double baseH;
                if (n.type == 2) {
                    baseH = (SkinHas(SKIN_HOLD) && SkinW(SKIN_HOLD) > 0) ? baseW * g_skin.holdAtlasH / (double)SkinW(SKIN_HOLD) : 14.0;
                    if (baseH < 1.0) baseH = 14.0;
                } else {
                    SkinTex tex = SKIN_CLICK;
                    if (n.type == 3) tex = SKIN_FLICK;
                    else if (n.type == 4) tex = SKIN_DRAG;
                    baseH = (SkinHas(tex) && SkinW(tex) > 0) ? baseW * (double)SkinH(tex) / (double)SkinW(tex) : baseW * 0.3;
                }
                double hw = baseW * 0.5 + 4, hh = baseH * 0.5 + (n.type == 2 ? 5 : 4);
                HPEN pp = CreatePen(PS_SOLID, 2, RGB(255, 255, 255));
                HGDIOBJ op = SelectObject(dc, pp);
                HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
                Ellipse(dc, (int)(sx - hw), (int)(sy - hh), (int)(sx + hw), (int)(sy + hh));
                SelectObject(dc, ob);
                SelectObject(dc, op);
                DeleteObject(pp);
            }
        }
    }

    if (!gpu) RestoreDC(dc, saved);

    FrameC(dc, inner, C_BORDER);
    if (!g_skin.loaded) {
        RECT tr = { ix + 8, iy + 6, ix + iw - 8, iy + 26 };
        DrawTextClip(dc, tr, L"未找到音符材质包：请把材质包放到 ExeDir()\\skins\\ 下（含 info.yml）", C_WARN, DT_LEFT | DT_VCENTER | DT_SINGLELINE, g_fS);
    }
    {
        std::wstring info = FormatFrameInfo(g.frame);
        RECT tr = { ix + 8, iy + ih - 24, ix + iw - 8, iy + ih - 4 };
        DrawTextClip(dc, tr, info, RGB(210, 220, 232), DT_LEFT | DT_VCENTER | DT_SINGLELINE, g_fS);
        if (iw > 360) {
            RECT gr = { ix + iw - 150, iy + ih - 24, ix + iw - 8, iy + ih - 4 };
            DrawTextClip(dc, gr, WFormat(L"渲染 %s", PreviewGpuBackendName()), RGB(120, 140, 162),
                         DT_RIGHT | DT_VCENTER | DT_SINGLELINE, g_fS);
        }
    }
    if (g.chart.lines.empty()) return;
    {
        RECT tr = { ix + 8, iy + 6, ix + 320, iy + 26 };
        std::wstring sname = WFormat(L"线 %d/%d：%s", g.chart.curLine + 1, (int)g.chart.lines.size(), g.chart.CurLine().name.c_str());
        DrawTextClip(dc, tr, sname, RGB(210, 220, 232), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fS);
    }
}

// ---------------------------------------------------------------- 时间轴
static void PaintTimelineBody(HDC dc, bool drawCursor) {
    RECT tr = g.rcTimeline;
    FillC(dc, tr, C_PANEL);
    int plotL = g.rcTlPlot.left, plotR = g.rcTlPlot.right;
    int plotT = g.rcTlPlot.top, plotB = g.rcTlPlot.bottom;
    if (plotR <= plotL + 20) return;

    // ---- 标题栏：标签 + 细框快捷键提示 ----
    DrawT(dc, RECT{ tr.left + 5, g.rcTlHead.top, tr.left + 56, g.rcTlHead.bottom }, L"时间轴", C_ACCENT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE, g_fB);
    {
        int hx = tr.left + 58;
        hx += 60 + 29 + 29 + 54 + 6;
        RECT hint = { hx, g.rcTlHead.top + 2, tr.right - 8, g.rcTlHead.bottom - 2 };
        if (hint.right - hint.left > 40) {
            FillC(dc, hint, RGB(15, 21, 30));
            FrameC(dc, hint, C_BORDER);
            RECT ht = hint; ht.left += 6; ht.right -= 4;
            DrawTextClip(dc, ht, L"快捷键：空格 播放 | Q/W/E/R 按帧加音符 | Ctrl+左键 时间轴/预览加音符·事件 | Enter 属性 | Del 删除 | Ctrl+Z 撤销 | 右键 菜单 | F 适应",
                         C_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fS);
        }
    }

    // ---- 行头标签（不裁剪）----
    DrawT(dc, RECT{ tr.left + 6, g.rcTlRuler.top, plotL - 4, g.rcTlRuler.bottom }, L"拍 / 时间", C_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE, g_fS);
    DrawT(dc, RECT{ tr.left + 6, g.rcTlNotes.top, plotL - 4, g.rcTlNotes.bottom }, L"音符", C_ACCENT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE, g_fS);
    DrawT(dc, RECT{ tr.left + 6, g.rcTlKeys.top - 3, tr.right < plotL ? tr.right : plotL - 4, g.rcTlKeys.bottom + 5 }, L"关键帧", g.showKeyFrames ? RGB(255, 214, 64) : C_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE, g_fS);
    for (int t = 0; t < TR_COUNT; t++) {
        RECT lr = { tr.left + 6, g.rcTlRows[t].top, tr.left + 72, g.rcTlRows[t].bottom };
        DrawT(dc, lr, TrackName(t), C_TEXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE, g_fS);
    }

    int saved = SaveDC(dc);
    IntersectClipRect(dc, plotL, plotT, plotR, plotB);
    FillC(dc, RECT{ plotL, plotT, plotR, plotB }, RGB(15, 19, 26));

    double t0 = TimeOfX(plotL), t1 = TimeOfX(plotR);

    // ---- 拍线 ----
    {
        double b0 = g.cc.tempo.Beat(ChartSecOfAudio(t0));
        double b1 = g.cc.tempo.Beat(ChartSecOfAudio(t1));
        if (b1 < b0) b1 = b0;
        double bMid = (b0 + b1) * 0.5;
        double bpm = g.cc.tempo.BpmAtBeat(bMid > 0 ? bMid : 0);
        if (bpm < 1) bpm = 120;
        double pxPerBeat = g.pxPerSec * 60.0 / bpm;
        int step = 1;
        while (pxPerBeat * step < 40.0 && step < 8192) step *= 2;
        double sub = step / 4.0;
        if (pxPerBeat * sub >= 10.0) {
            HPEN pen = CreatePen(PS_SOLID, 1, RGB(28, 33, 44));
            HGDIOBJ old = SelectObject(dc, pen);
            for (double b = floor(b0 / sub) * sub; b <= b1 + sub; b += sub) {
                if (b < -1e-6) continue;
                double tt = AudioOfChartSec(g.cc.tempo.Sec(b));
                int x = (int)floor(XOfTime(tt) + 0.5);
                MoveToEx(dc, x, g.rcTlRuler.bottom, nullptr); LineTo(dc, x, plotB);
            }
            SelectObject(dc, old);
            DeleteObject(pen);
        }
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(46, 54, 70));
        HGDIOBJ old = SelectObject(dc, pen);
        for (double b = floor(b0 / step) * step; b <= b1 + step; b += step) {
            if (b < -1e-6) continue;
            double tt = AudioOfChartSec(g.cc.tempo.Sec(b));
            int x = (int)floor(XOfTime(tt) + 0.5);
            MoveToEx(dc, x, plotT, nullptr); LineTo(dc, x, plotB);
            wchar_t buf[32];
            _snwprintf(buf, 31, L"%d", (int)floor(b + 0.5));
            buf[31] = 0;
            RECT lr = { x + 3, g.rcTlRuler.top, x + 60, g.rcTlRuler.bottom };
            DrawTextClip(dc, lr, buf, C_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE, g_fS);
        }
        SelectObject(dc, old);
        DeleteObject(pen);
    }

    // ---- 音符行 ----
    const bool denseView = (g.pxPerSec < 18.0);   // 适应全曲等缩得很小的情况：批量简化绘制
    {
        RECT nr = g.rcTlNotes;
        FillC(dc, nr, RGB(19, 24, 33));
        const Line& curL = g.chart.CurLine();
        double factor = curL.bpmFactor > 0.01 ? curL.bpmFactor : 1.0;
        for (int i = 0; i < (int)curL.notes.size(); i++) {
            const Note& n = curL.notes[(size_t)i];
            int x0 = 0, x1 = 0;
            TimelineNoteBarXRange(n, factor, &x0, &x1);
            if (x1 < plotL - 30 || x0 > plotR + 30) continue;
            int wd = x1 - x0; if (wd < 1) wd = 1;
            RECT mr = { x0, nr.top + 5, x0 + wd, nr.bottom - 5 };
            COLORREF col = NoteColor(n.type);
            if (n.isFake) col = LerpColor(col, RGB(100, 100, 110), 0.55);
            else if (!n.above) col = LerpColor(col, RGB(40, 44, 56), 0.35);
            FillC(dc, mr, col);
            bool sel = IsNoteSel(i);
            if (sel || (!denseView && wd >= 4)) FrameC(dc, mr, sel ? RGB(255, 255, 255) : RGB(12, 14, 18));
            if (sel) FrameC(dc, RECT{ mr.left - 1, mr.top - 1, mr.right + 1, mr.bottom + 1 }, RGB(255, 255, 255));
            if (n.type == 2 && !denseView) {
                // Hold 尾部手柄圆点（使用缓存的画刷，避免每个 Hold 都创建 GDI 对象）
                int hx = x0 + wd, hy = (mr.top + mr.bottom) / 2;
                HGDIOBJ ob = SelectObject(dc, CachedBrush(RGB(235, 245, 255)));
                HGDIOBJ op = SelectObject(dc, GetStockObject(NULL_PEN));
                Ellipse(dc, hx - 4, hy - 4, hx + 5, hy + 5);
                SelectObject(dc, op);
                SelectObject(dc, ob);
            }
        }
    }

    // ---- 事件行（当前事件层，带缓动曲线预览与手柄）----
    {
        const Layer& ly = g.chart.CurLayer();
        const Line& curL = g.chart.CurLine();
        double factor = curL.bpmFactor > 0.01 ? curL.bpmFactor : 1.0;
        const int plotW = plotR - plotL;
        if (denseView && plotW > 0) {
            // 缩得很小时（例如适应全曲），几秒钟内可能有上万个事件；逐事件 FillC/FrameC 会造成上百毫秒的重绘。
            // 按像素列合并：把每个事件投影到时间轴像素列，连续覆盖的列只画一个矩形；只对选中事件画完整细节。
            static std::vector<unsigned char> mark, baseMark;
            for (int t = 0; t < TR_COUNT; t++) {
                RECT rr = g.rcTlRows[t];
                FillC(dc, rr, (t % 2) ? RGB(21, 26, 35) : RGB(18, 23, 31));
                const std::vector<Ev>& v = ly.tr[t];
                mark.assign((size_t)plotW, 0);
                baseMark.assign((size_t)plotW, 0);
                int selI = -1, selX0 = 0, selX1 = 0;
                for (int i = 0; i < (int)v.size(); i++) {
                    const Ev& ev = v[(size_t)i];
                    double fx0 = XOfTime(AudioOfChartSec(g.cc.tempo.Sec(ev.start, factor)));
                    double fx1 = XOfTime(AudioOfChartSec(g.cc.tempo.Sec(ev.end, factor)));
                    if (fx1 < fx0) std::swap(fx0, fx1);
                    if (fx1 < plotL || fx0 >= plotR) continue;
                    int xa = (int)floor(fx0 + 0.5), xb = (int)floor(fx1 + 0.5);
                    if (xa < plotL) xa = plotL;
                    if (xb >= plotR) xb = plotR - 1;
                    if (xb < xa) xb = xa;
                    // 旧谱用 start=-999999 / end=1000000000 这类超长事件当“常驻底值”，单列出来画成暗底色
                    bool isBase = (ev.start < -1000.0 && ev.end > 1000.0);
                    std::vector<unsigned char>& dst = isBase ? baseMark : mark;
                    for (int xx = xa; xx <= xb; xx++) dst[(size_t)(xx - plotL)] = 1;
                    if (g.selKind == 2 && g.selLine == g.chart.curLine && g.selTrack == t && g.selEvIdx == i) {
                        selI = i; selX0 = xa; selX1 = xb;
                    }
                }
                COLORREF tc = TrackColor(t);
                COLORREF baseFill = LerpColor(RGB(15, 19, 26), tc, 0.18);
                COLORREF fill = LerpColor(RGB(15, 19, 26), tc, 0.55);
                int runS = -1;
                for (int x = 0; x <= plotW; x++) {
                    bool on = (x < plotW && baseMark[(size_t)x] != 0);
                    if (on && runS < 0) runS = x;
                    if (!on && runS >= 0) {
                        FillC(dc, RECT{ plotL + runS, rr.top + 3, plotL + x, rr.bottom - 3 }, baseFill);
                        runS = -1;
                    }
                }
                runS = -1;
                for (int x = 0; x <= plotW; x++) {
                    bool on = (x < plotW && mark[(size_t)x] != 0);
                    if (on && runS < 0) runS = x;
                    if (!on && runS >= 0) {
                        FillC(dc, RECT{ plotL + runS, rr.top + 3, plotL + x, rr.bottom - 3 }, fill);
                        runS = -1;
                    }
                }
                if (selI >= 0) {
                    RECT mr = { selX0, rr.top + 3, selX1 + 1, rr.bottom - 3 };
                    FillC(dc, mr, fill);
                    FrameC(dc, mr, RGB(255, 255, 255));
                    int hy0 = (rr.top + rr.bottom) / 2;
                    FillC(dc, RECT{ selX0 - 2, hy0 - 4, selX0 + 3, hy0 + 4 }, RGB(255, 255, 255));
                    FillC(dc, RECT{ selX1 - 1, hy0 - 4, selX1 + 4, hy0 + 4 }, RGB(255, 255, 255));
                }
            }
        } else {
        for (int t = 0; t < TR_COUNT; t++) {
            RECT rr = g.rcTlRows[t];
            FillC(dc, rr, (t % 2) ? RGB(21, 26, 35) : RGB(18, 23, 31));
            const std::vector<Ev>& v = ly.tr[t];
            for (int i = 0; i < (int)v.size(); i++) {
                const Ev& ev = v[(size_t)i];
                double tx0 = AudioOfChartSec(g.cc.tempo.Sec(ev.start, factor));
                double tx1 = AudioOfChartSec(g.cc.tempo.Sec(ev.end, factor));
                double fx0 = XOfTime(tx0), fx1 = XOfTime(tx1);
                if (fx1 < fx0) std::swap(fx0, fx1);
                if (fx1 < plotL - 30 || fx0 > plotR + 30) continue;
                int x0 = (int)floor(fx0 + 0.5), x1 = (int)floor(fx1 + 0.5);
                int wd = x1 - x0; if (wd < 8) wd = 8;
                RECT mr = { x0, rr.top + 3, x0 + wd, rr.bottom - 3 };
                COLORREF tc = TrackColor(t);
                FillC(dc, mr, LerpColor(RGB(15, 19, 26), tc, 0.38));
                // 曲线预览
                if (wd >= 18) {
                    double vmin = ev.s < ev.e ? ev.s : ev.e;
                    double vmax = ev.s > ev.e ? ev.s : ev.e;
                    if (vmax - vmin < 1e-9) vmax = vmin + 1.0;
                    HPEN pen = CreatePen(PS_SOLID, 1, LerpColor(RGB(15, 19, 26), tc, 0.95));
                    HGDIOBJ op = SelectObject(dc, pen);
                    const ExprProgram* epr = (ev.curve == CM_EXPR && !ev.expr.empty()) ? CachedExprProgram(ev.expr) : nullptr;
                    int prevX = 0, prevY = 0;
                    for (int k = 0; k <= 32; k++) {
                        double pr = k / 32.0;
                        double q = pr;
                        if (ev.easeL > 1e-9 || ev.easeR < 1.0 - 1e-9) {
                            double span = ev.easeR - ev.easeL;
                            q = span > 1e-9 ? (pr - ev.easeL) / span : 1.0;
                            if (q < 0) q = 0;
                            if (q > 1) q = 1;
                        }
                        double val = CurveProgress(q, ev.easing, ev.bez, ev.bz, epr, ev.curve, ev.pointInterp, &ev.cpts);
                        double vv = ev.s + (ev.e - ev.s) * val;
                        double ny = 1.0 - (vv - vmin) / (vmax - vmin);
                        if (ny < 0.05) ny = 0.05;
                        if (ny > 0.95) ny = 0.95;
                        int px = x0 + (int)(pr * wd + 0.5);
                        int py = mr.top + 2 + (int)(ny * (mr.bottom - mr.top - 4) + 0.5);
                        if (k > 0) {
                            MoveToEx(dc, prevX, prevY, nullptr);
                            LineTo(dc, px, py);
                        }
                        prevX = px; prevY = py;
                    }
                    SelectObject(dc, op);
                    DeleteObject(pen);
                }
                bool sel = (g.selKind == 2 && g.selLine == g.chart.curLine && g.selTrack == t && g.selEvIdx == i);
                FrameC(dc, mr, sel ? RGB(255, 255, 255) : RGB(12, 14, 18));
                // 两端手柄
                int hy0 = (rr.top + rr.bottom) / 2;
                FillC(dc, RECT{ x0 - 2, hy0 - 4, x0 + 3, hy0 + 4 }, sel ? RGB(255, 255, 255) : tc);
                FillC(dc, RECT{ x0 + wd - 2, hy0 - 4, x0 + wd + 3, hy0 + 4 }, sel ? RGB(255, 255, 255) : tc);
            }
        }
        }
    }

    // ---- 关键帧（采音帧）条：只画 1px 细竖线，落在独立条带内，不框住/遮挡音符与事件 ----
    {
        RECT kb = g.rcTlKeys;
        FillC(dc, kb, RGB(19, 24, 33));
        FrameC(dc, RECT{ kb.left - 1, kb.top - 1, kb.right + 1, kb.bottom + 1 }, C_BORDER);
        if (g.showKeyFrames && g.doc.hasAudio && !g.keyFrames.empty()) {
            // 关键帧竖线颜色按概率映射：t = sqrt((p-阈值)/(1-阈值))
            // 色带与响度一致：绿 -> 黄绿 -> 黄 -> 橙 -> 亮红 -> 红（最强为红）
            const float kfTh = 0.495f;
            struct KfStop { float t; COLORREF c; };
            static const KfStop kfStops[] = {
                { 0.00f, RGB( 52, 211, 153) },
                { 0.20f, RGB(163, 230,  53) },
                { 0.40f, RGB(250, 204,  21) },
                { 0.60f, RGB(251, 146,  60) },
                { 0.80f, RGB(248, 113, 113) },
                { 1.00f, RGB(220,  38,  38) },
            };
            const int nKfStops = (int)(sizeof(kfStops) / sizeof(kfStops[0]));
            const int KF_LEVELS = 32;
            HPEN kfPens[KF_LEVELS];
            for (int k = 0; k < KF_LEVELS; k++) {
                float q = (float)k / (float)(KF_LEVELS - 1);
                COLORREF col = kfStops[nKfStops - 1].c;
                for (int si = 0; si < nKfStops - 1; si++) {
                    if (q >= kfStops[si].t && q <= kfStops[si + 1].t) {
                        float u = (q - kfStops[si].t) / (kfStops[si + 1].t - kfStops[si].t);
                        col = LerpColor(kfStops[si].c, kfStops[si + 1].c, u);
                        break;
                    }
                }
                kfPens[k] = CreatePen(PS_SOLID, 1, col);
            }
            int kbSaved = SaveDC(dc);
            IntersectClipRect(dc, kb.left, kb.top, kb.right, kb.bottom + 1);
            int lastX = -100000;
            for (size_t i = 0; i < g.keyFrames.size(); i++) {
                int f = g.keyFrames[i].frame;
                double tx = (double)f / 1000.0;
                int x = (int)floor(XOfTime(tx) + 0.5);
                if (x < plotL) continue;
                if (x > plotR) break;
                if (x == lastX) continue;   // 多帧映射到同一像素时只画一次，不向两侧扩展
                lastX = x;
                float p = 0.0f;
                if (f >= 0 && f < (int)g.kfCache.prob.size()) p = g.kfCache.prob[(size_t)f];
                float t = (p - kfTh) / (1.0f - kfTh);
                if (t < 0.0f) t = 0.0f;
                if (t > 1.0f) t = 1.0f;
                int lv = (int)(t * (KF_LEVELS - 1) + 0.5f);
                if (lv < 0) lv = 0;
                if (lv >= KF_LEVELS) lv = KF_LEVELS - 1;
                HGDIOBJ kfo = SelectObject(dc, kfPens[lv]);
                MoveToEx(dc, x, kb.top, nullptr);
                LineTo(dc, x, kb.bottom - 1);
                SelectObject(dc, kfo);
            }
            for (int k = 0; k < KF_LEVELS; k++) DeleteObject(kfPens[k]);
            RestoreDC(dc, kbSaved);
        }
    }

    // ---- 框选矩形 ----
    if (g.dragMode == 5) {
        RECT br = g.boxSelRect;
        if (br.right < br.left) std::swap(br.left, br.right);
        if (br.bottom < br.top) std::swap(br.top, br.bottom);
        FillC(dc, br, RGB(28, 52, 92));
        FrameC(dc, br, C_ACCENT);
    }

    // ---- 光标线 ----
    if (drawCursor) {
        double curAudio = g.playing ? g.playTime : AudioSecOfFrame(g.frame);
        int cxp = (int)floor(XOfTime(curAudio) + 0.5);
        HPEN p = CreatePen(PS_SOLID, 1, RGB(255, 96, 96));
        HGDIOBJ old = SelectObject(dc, p);
        MoveToEx(dc, cxp, plotT, nullptr); LineTo(dc, cxp, plotB);
        MoveToEx(dc, cxp - 5, plotT, nullptr); LineTo(dc, cxp + 5, plotT);
        MoveToEx(dc, cxp - 5, plotT + 1, nullptr); LineTo(dc, cxp, plotT + 5);
        MoveToEx(dc, cxp + 5, plotT + 1, nullptr); LineTo(dc, cxp, plotT + 5);
        SelectObject(dc, old);
        DeleteObject(p);
    }
    RestoreDC(dc, saved);

    FrameC(dc, RECT{ plotL - 1, plotT - 1, plotR + 1, plotB + 1 }, C_BORDER);

    // ---- 水平滚动条 ----
    {
        RECT hs = g.rcTlHScroll;
        FillC(dc, hs, RGB(12, 17, 25));
        FrameC(dc, hs, C_BORDER);
        RECT th = ScrollThumbRect();
        bool hot = PtInR(th, g.lastMouse) || g.dragMode == 10;
        FillC(dc, RECT{ th.left + 1, th.top, th.right - 1, th.bottom }, hot ? C_ACCENT : RGB(70, 92, 122));
    }

    // 未加载音频提示（不呈现波形：没导入音频也可以直接静音预览谱面）
    if (!g.doc.hasAudio && !g.loading && !g.playing) {
        RECT mr = { plotL + 10, g.rcTlNotes.top + 34, plotR - 10, g.rcTlRows[TR_COUNT - 1].bottom };
        DrawTextClip(dc, mr, L"尚未导入音频：可直接点播放静音预览（播到最后一个事件或音符（取最大帧）为止），或点「导入音频」选择歌曲", C_DIM, DT_CENTER | DT_VCENTER | DT_SINGLELINE, g_fS);
    }
    // 预览结束标记（有音频 = 音频结尾；无音频 = 最后一个事件或音符（取最大帧））
    if (!g.loading) {
        double endT = PreviewEndAudio();
        if (endT > 0.0) {
            int ex = (int)floor(XOfTime(endT) + 0.5);
            if (ex >= plotL && ex <= plotR) {
                HPEN p = CreatePen(PS_SOLID, 1, RGB(120, 220, 160));
                HGDIOBJ old = SelectObject(dc, p);
                MoveToEx(dc, ex, plotT, nullptr); LineTo(dc, ex, plotB);
                SelectObject(dc, old);
                DeleteObject(p);
            }
        }
    }
}

// 时间轴静态内容缓存：播放时只有光标线在动，整条时间轴（尤其是全曲视图下上万条事件）不再每帧重画
static void PaintTimelineCursor(HDC dc) {
    RECT tr = g.rcTimeline;
    (void)tr;
    int plotT = g.rcTlPlot.top, plotB = g.rcTlPlot.bottom;
    double curAudio = g.playing ? g.playTime : AudioSecOfFrame(g.frame);
    int cxp = (int)floor(XOfTime(curAudio) + 0.5);
    int saved = SaveDC(dc);
    IntersectClipRect(dc, g.rcTlPlot.left, plotT, g.rcTlPlot.right, plotB);
    HPEN p = CreatePen(PS_SOLID, 1, RGB(255, 96, 96));
    HGDIOBJ old = SelectObject(dc, p);
    MoveToEx(dc, cxp, plotT, nullptr); LineTo(dc, cxp, plotB);
    MoveToEx(dc, cxp - 5, plotT, nullptr); LineTo(dc, cxp + 5, plotT);
    MoveToEx(dc, cxp - 5, plotT + 1, nullptr); LineTo(dc, cxp, plotT + 5);
    MoveToEx(dc, cxp + 5, plotT + 1, nullptr); LineTo(dc, cxp, plotT + 5);
    SelectObject(dc, old);
    DeleteObject(p);
    RestoreDC(dc, saved);
}

static void PaintTimeline(HDC dc) {
    static HDC cdc = nullptr;
    static HBITMAP cbmp = nullptr, cold = nullptr;
    static unsigned long long ckey = 0;
    static int cw = 0, ch = 0;
    static bool valid = false;
    unsigned long long hsh = 1469598103934665603ULL;
    auto mix = [&](unsigned long long v) { hsh ^= v; hsh *= 1099511628211ULL; };
    auto mixD = [&](double v) { double d = (v == 0.0) ? 0.0 : v; unsigned long long b; memcpy(&b, &d, sizeof(b)); mix(b); };
    mix(g.W); mix(g.H); mix(g.chartRev); mix(g.selKind); mix(g.selLine); mix(g.selLayer); mix(g.selTrack);
    mix(g.selEvIdx); mix(g.selNoteIdx); mix((unsigned long long)g.selNotes.size());
    mix((unsigned long long)g.chart.curLine); mix((unsigned long long)g.chart.curLayer);
    if (g.chart.curLine >= 0 && g.chart.curLine < (int)g.chart.lines.size())
        mix((unsigned long long)g.chart.lines[(size_t)g.chart.curLine].layers.size());
    mixD(g.viewStart); mixD(g.pxPerSec); mix(g.dragMode); mix(g.dragBoxSel ? 1u : 0u);
    mix((unsigned long long)g.boxSelRect.left); mix((unsigned long long)g.boxSelRect.top);
    mix((unsigned long long)g.boxSelRect.right); mix((unsigned long long)g.boxSelRect.bottom);
    mix((unsigned long long)g.rcTimeline.left); mix((unsigned long long)g.rcTimeline.top);
    mix((unsigned long long)g.rcTimeline.right); mix((unsigned long long)g.rcTimeline.bottom);
    mix((unsigned long long)g.rcTlPlot.left); mix((unsigned long long)g.rcTlPlot.right);
    mix(g.doc.hasAudio ? 1u : 0u); mix(g.loading ? 1u : 0u); mixD(AudioDuration());
    mix((unsigned long long)(g.lastMouse.x + 32768)); mix((unsigned long long)(g.lastMouse.y + 32768));
    mix(g.hoverBtn); mix((unsigned long long)g.rcTlHScroll.left); mix((unsigned long long)g.rcTlHScroll.right);
    // 关键帧叠加层也属于时间轴缓存内容：分析完成/开关切换后必须让缓存失效，不能等点击时间轴才刷新
    mix(g.showKeyFrames ? 1u : 0u);
    mix((unsigned long long)g.keyFrames.size());
    for (size_t i = 0; i < g.keyFrames.size(); i++) mix((unsigned long long)g.keyFrames[i].frame);
    RECT r = g.rcTimeline;
    int rw = r.right - r.left, rh = r.bottom - r.top;
    if (rw <= 0 || rh <= 0) return;
    if (!cdc || cw != g.W || ch != g.H) {
        if (cdc) { if (cold) SelectObject(cdc, cold); DeleteDC(cdc); cdc = nullptr; cold = nullptr; }
        if (cbmp) { DeleteObject(cbmp); cbmp = nullptr; }
        cdc = CreateCompatibleDC(dc);
        cbmp = CreateCompatibleBitmap(dc, g.W, g.H);
        if (!cdc || !cbmp) { valid = false; PaintTimelineBody(dc, true); return; }
        cold = (HBITMAP)SelectObject(cdc, cbmp);
        cw = g.W; ch = g.H; valid = false;
    }
    if (!valid || ckey != hsh) {
        PaintTimelineBody(cdc, false);
        ckey = hsh; valid = true;
    }
    BitBlt(dc, r.left, r.top, rw, rh, cdc, r.left, r.top, SRCCOPY);
    PaintTimelineCursor(dc);
}

// ---------------------------------------------------------------- 读数
std::wstring FormatFrameInfo(int f) {
    EnsureCompiled();
    double a = AudioSecOfFrame(f);
    double cs = ChartSecOfAudio(a);
    double b = g.cc.tempo.Beat(cs);
    double bpm = g.cc.tempo.BpmAtBeat(b > 0 ? b : 0);
    return WFormat(L"帧 %d  |  %s  |  拍 %.3f  |  BPM %.2f", f, TimeStrMs(a).c_str(), b, bpm);
}

// ---------------------------------------------------------------- 主绘制
static void PaintHelp(HDC dc) {
    // v14：折行后的帮助正文 + 右侧纵向滚动条
    RECT view = g.rcHelpView;
    FillC(dc, view, C_EDIT);
    FrameC(dc, view, C_BORDER);
    int saved = SaveDC(dc);
    IntersectClipRect(dc, view.left + 1, view.top + 1, view.right - 1, view.bottom - 1);
    int y = view.top + 3 - g.helpScroll;
    for (int i = 0; i < (int)g.helpLines.size(); i++) {
        if (y + g.helpLineH >= view.top && y <= view.bottom) {
            bool head = i < (int)g.helpHead.size() && g.helpHead[i] != 0;
            RECT rr = { view.left + 12, y, view.right - 10, y + g.helpLineH };
            DrawTextClip(dc, rr, g.helpLines[(size_t)i], head ? C_ACCENT2 : C_TEXT,
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, head ? g_fB : g_fUi);
        }
        y += g.helpLineH;
    }
    RestoreDC(dc, saved);
    if (g.helpMaxScroll > 0) {
        FillC(dc, g.rcHelpTrack, RGB(12, 17, 25));
        FrameC(dc, g.rcHelpTrack, C_BORDER);
        RECT th = { g.rcHelpThumb.left + 1, g.rcHelpThumb.top + 1, g.rcHelpThumb.right - 1, g.rcHelpThumb.bottom - 1 };
        FillC(dc, th, g.dragHelpScroll ? RGB(120, 160, 220) : RGB(70, 92, 122));
    }
}

// ---------------- v14：事件对话框实时值（正在输入的框取实时缓冲区） ----------------
static std::wstring LiveFieldStr(int i) {
    if (i < 0 || i >= (int)g.fields.size()) return L"";
    int id = BX_FIELD0 + i;
    if (g.activeBox == id && g.boxEd[id].editing) return g.boxEd[id].buf;
    return g.fields[(size_t)i].text;
}
static int LiveFieldInt(int i, int def) {
    std::wstring s = LiveFieldStr(i);
    if (s.empty()) return def;
    wchar_t* endp = nullptr;
    long v = wcstol(s.c_str(), &endp, 10);
    if (endp == s.c_str()) return def;
    return (int)v;
}
static double LiveFieldD(int i, double def) {
    std::wstring s = LiveFieldStr(i);
    if (s.empty()) return def;
    return ParseD(s, def);
}
static COLORREF LightColor(COLORREF c, double k) {
    int r = (int)(GetRValue(c) + (255 - GetRValue(c)) * k);
    int gg = (int)(GetGValue(c) + (255 - GetGValue(c)) * k);
    int b = (int)(GetBValue(c) + (255 - GetBValue(c)) * k);
    if (r > 255) r = 255;
    if (gg > 255) gg = 255;
    if (b > 255) b = 255;
    return RGB(r, gg, b);
}

// 变化曲线预览：在外框内取正方形绘图区（左边留 y 刻度，下面留 x 刻度与信息行）
void CurvePlotRectFor(const RECT& rc, RECT* out) {
    int left = 48, right = 14, top = 30, bottom = 74;
    int availW = (rc.right - rc.left) - left - right;
    int availH = (rc.bottom - rc.top) - top - bottom;
    int side = availW < availH ? availW : availH;
    if (side < 40) side = 40;
    int pl = rc.left + left + (availW - side) / 2;
    int pt = rc.top + top + (availH - side) / 2;
    out->left = pl; out->top = pt; out->right = pl + side; out->bottom = pt + side;
}

// 正方形曲线图：x 固定 0~100%，y 视图 [yMin, yMin+1]（滚轮连续平滑平移、不限制范围）；两轴都按 25% 倍数标刻度
static void PaintCurveGridAxes(HDC dc, const RECT& plot, double yMin) {
    FillC(dc, plot, RGB(10, 14, 21));
    FrameC(dc, plot, C_BORDER);
    // 竖网格 / x 轴：固定 0%、25%、50%、75%、100%
    for (int i = 0; i <= 4; i++) {
        int gx = plot.left + (plot.right - plot.left) * i / 4;
        if (i > 0 && i < 4) FillC(dc, RECT{ gx, plot.top + 1, gx + 1, plot.bottom }, RGB(28, 38, 54));
        std::wstring xl = WFormat(L"%d%%", i * 25);
        RECT xr;
        if (i == 0) xr = RECT{ gx - 6, plot.bottom + 2, gx + 44, plot.bottom + 19 };
        else if (i == 4) xr = RECT{ gx - 42, plot.bottom + 2, gx + 8, plot.bottom + 19 };
        else xr = RECT{ gx - 28, plot.bottom + 2, gx + 28, plot.bottom + 19 };
        DrawTextClip(dc, xr, xl, C_DIM, DT_CENTER | DT_VCENTER | DT_SINGLELINE, g_fXS);
    }
    // 横网格 / y 轴：始终落在 25% 的整数倍（可为负或超过 100%），随视图平滑滚动
    int k0 = (int)ceil(yMin * 4.0 - 1e-9);
    int k1 = (int)floor((yMin + 1.0) * 4.0 + 1e-9);
    for (int k = k0; k <= k1; k++) {
        double yp = k * 0.25;
        int gy = plot.bottom - (int)((yp - yMin) * (plot.bottom - plot.top) + 0.5);
        if (gy > plot.top && gy < plot.bottom) FillC(dc, RECT{ plot.left + 1, gy, plot.right, gy + 1 }, RGB(28, 38, 54));
        if (gy < plot.top - 2 || gy > plot.bottom + 2) continue;
        std::wstring yl = WFormat(L"%d%%", k * 25);
        DrawTextClip(dc, RECT{ plot.left - 46, gy - 9, plot.left - 5, gy + 10 }, yl, C_DIM, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, g_fXS);
    }
    // 纵轴范围提示（滚轮平滑连续平移，无范围限制）
    std::wstring tag = WFormat(L"y 视图 %d%%~%d%% · 滚轮平滑上下", (int)llround(yMin * 100.0), (int)llround((yMin + 1.0) * 100.0));
    bool shifted = fabs(yMin) > 1e-6;
    DrawTextClip(dc, RECT{ plot.left, plot.top - 22, plot.right, plot.top - 4 }, tag,
                 shifted ? RGB(255, 208, 96) : C_DIM, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, g_fXS);
}

// ---------------- 事件对话框 / 点曲线窗口：正方形变化曲线预览 ----------------
static void PaintEventPreview(HDC dc) {
    RECT rc = g.rcEvPrev;
    if (rc.right - rc.left < 80 || rc.bottom - rc.top < 90) return;
    FillC(dc, rc, C_EDIT);
    FrameC(dc, rc, C_BORDER);
    DrawTextClip(dc, RECT{ rc.left + 10, rc.top + 5, rc.left + 170, rc.top + 27 }, L"变化曲线预览",
                 C_ACCENT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fB);

    // 字段：3 起始值 / 4 结束值 / 5 缓动 / 6 贝塞尔（x1,y1,x2,y2 一行）/ 7 表达式
    double s = LiveFieldD(3, 0.0);
    double e = LiveFieldD(4, s);
    int ez = LiveFieldInt(5, 1);
    float bz[4];
    if (!ParseBezierPacked(LiveFieldStr(6), bz)) { bz[0] = 0.5f; bz[1] = 0.0f; bz[2] = 0.5f; bz[3] = 1.0f; }
    std::wstring exprText = LiveFieldStr(7);
    size_t t0 = 0, t1 = exprText.size();
    while (t0 < t1 && exprText[t0] == L' ') t0++;
    while (t1 > t0 && exprText[t1 - 1] == L' ') t1--;
    exprText = exprText.substr(t0, t1 - t0);
    int mode = g.editingEvTmp.curve;
    ExprProgram prog;
    bool hasProg = false;
    std::wstring exprErr;
    if (mode == CM_EXPR && !exprText.empty()) {
        if (CompileExpr(exprText, prog)) hasProg = true;
        else exprErr = prog.err.empty() ? std::wstring(L"表达式不合法") : prog.err;
    }
    bool bezActive = (mode == CM_EASE) && (ez <= 0);
    int easing = (ez >= 1) ? (ez > 29 ? 29 : ez) : 1;

    // 正方形绘图区（x、y 都是 0~100%，带 25% 倍数刻度）
    RECT plot;
    CurvePlotRectFor(rc, &plot);
    int pl = plot.left, pr = plot.right, pt = plot.top, pb = plot.bottom;

    const int NS = 80;
    double vals[NS + 1];
    for (int k = 0; k <= NS; k++) {
        double p = (double)k / NS;
        double amt;
        if (mode == CM_POINTS) amt = PointCurveEval(p, g.editingEvTmp.cpts, g.editingEvTmp.pointInterp);
        else if (mode == CM_EXPR) amt = CurveProgress(p, easing, false, bz, hasProg ? &prog : nullptr, CM_EXPR, 0, nullptr);
        else amt = CurveProgress(p, easing, bezActive, bz, nullptr, CM_EASE, 0, nullptr);
        vals[k] = amt;
    }

    double yMin = g.evPrevYMin;
    PaintCurveGridAxes(dc, plot, yMin);

    int saved = SaveDC(dc);
    IntersectClipRect(dc, pl + 1, pt + 1, pr - 1, pb - 1);
    // 贝塞尔：控制多边形 + 控制点 + 端点（坐标即 0~100% 进度，随纵轴视图平移）
    if (bezActive) {
        int p0x = pl, p0y = pb - (int)((0.0 - yMin) * (pb - pt) + 0.5);
        int p3x = pr, p3y = pb - (int)((1.0 - yMin) * (pb - pt) + 0.5);
        int p1x = pl + (int)(bz[0] * (pr - pl) + 0.5);
        int p1y = pb - (int)((bz[1] - yMin) * (pb - pt) + 0.5);
        int p2x = pl + (int)(bz[2] * (pr - pl) + 0.5);
        int p2y = pb - (int)((bz[3] - yMin) * (pb - pt) + 0.5);
        HPEN dp = CreatePen(PS_DOT, 1, RGB(110, 135, 170));
        HGDIOBJ oldp = SelectObject(dc, dp);
        MoveToEx(dc, p0x, p0y, nullptr); LineTo(dc, p1x, p1y);
        MoveToEx(dc, p3x, p3y, nullptr); LineTo(dc, p2x, p2y);
        MoveToEx(dc, p1x, p1y, nullptr); LineTo(dc, p2x, p2y);
        SelectObject(dc, oldp);
        DeleteObject(dp);
        FillC(dc, RECT{ p0x - 3, p0y - 3, p0x + 4, p0y + 4 }, C_ACCENT);
        FillC(dc, RECT{ p3x - 3, p3y - 3, p3x + 4, p3y + 4 }, C_ACCENT);
        FillC(dc, RECT{ p1x - 4, p1y - 4, p1x + 5, p1y + 5 }, C_ACCENT2);
        FillC(dc, RECT{ p2x - 4, p2y - 4, p2x + 5, p2y + 5 }, C_ACCENT2);
    }
    // 曲线
    {
        COLORREF cpen = (mode == CM_EXPR) ? RGB(130, 235, 180) : (mode == CM_POINTS ? RGB(255, 208, 96) : C_ACCENT);
        HPEN pen = CreatePen(PS_SOLID, 1, cpen);
        HGDIOBJ oldp = SelectObject(dc, pen);
        int prevX = 0, prevY = 0;
        for (int k = 0; k <= NS; k++) {
            int px = pl + (int)((double)k / NS * (pr - pl) + 0.5);
            int py = pb - (int)((vals[k] - yMin) * (pb - pt) + 0.5);
            if (k > 0) { MoveToEx(dc, prevX, prevY, nullptr); LineTo(dc, px, py); }
            prevX = px; prevY = py;
        }
        SelectObject(dc, oldp);
        DeleteObject(pen);
    }
    // 点描述：标出固定端点与中间点
    if (mode == CM_POINTS) {
        int e0y = pb - (int)((0.0 - yMin) * (pb - pt) + 0.5);
        int e1y = pb - (int)((1.0 - yMin) * (pb - pt) + 0.5);
        FillC(dc, RECT{ pl - 3, e0y - 3, pl + 4, e0y + 4 }, C_ACCENT);
        FillC(dc, RECT{ pr - 3, e1y - 3, pr + 4, e1y + 4 }, C_ACCENT);
        for (size_t k = 0; k < g.editingEvTmp.cpts.size(); k++) {
            int px = pl + (int)(g.editingEvTmp.cpts[k].x * (pr - pl) + 0.5);
            int py = pb - (int)((g.editingEvTmp.cpts[k].y - yMin) * (pb - pt) + 0.5);
            FillC(dc, RECT{ px - 4, py - 4, px + 5, py + 5 }, RGB(255, 208, 96));
            FrameC(dc, RECT{ px - 4, py - 4, px + 5, py + 5 }, RGB(40, 32, 12));
        }
    }
    RestoreDC(dc, saved);

    // 底部信息两行
    int iy = pb + 21;
    if (mode == CM_EXPR) {
        if (hasProg) {
            DrawTextClip(dc, RECT{ rc.left + 10, iy, rc.right - 10, iy + 20 }, L"表达式：y = " + exprText,
                         RGB(130, 235, 180), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fS);
        } else {
            DrawTextClip(dc, RECT{ rc.left + 10, iy, rc.right - 10, iy + 20 }, L"表达式错误：" + exprErr,
                         C_WARN, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fS);
        }
    } else if (mode == CM_POINTS) {
        int npt = (int)g.editingEvTmp.cpts.size();
        std::wstring s1 = WFormat(L"点描述：%s（%d 个中间点，共 %d 点，%d 次）",
                                  g.editingEvTmp.pointInterp ? L"折线连接" : L"多项式曲线", npt, npt + 2, npt + 1);
        DrawTextClip(dc, RECT{ rc.left + 10, iy, rc.right - 10, iy + 20 }, s1,
                     RGB(255, 208, 96), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fS);
    } else if (bezActive) {
        std::wstring s1 = WFormat(L"贝塞尔 P1(%s, %s)  P2(%s, %s)", FmtNum(bz[0]).c_str(), FmtNum(bz[1]).c_str(),
                                  FmtNum(bz[2]).c_str(), FmtNum(bz[3]).c_str());
        DrawTextClip(dc, RECT{ rc.left + 10, iy, rc.right - 10, iy + 20 }, s1,
                     C_ACCENT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fS);
    } else {
        std::wstring s1 = WFormat(L"内置缓动 %d：%s", easing, EasingName(easing));
        DrawTextClip(dc, RECT{ rc.left + 10, iy, rc.right - 10, iy + 20 }, s1,
                     C_ACCENT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fS);
    }
    double midAmt = vals[NS / 2];
    double mid = s + (e - s) * midAmt;
    std::wstring s2;
    if (mode == CM_EXPR && !hasProg)
        s2 = L"红字 = 表达式有错，暂停用内置缓动预览";
    else
        s2 = WFormat(L"s=%s → e=%s   f(50%%)=%s   y(50%%)=%.1f%%", FmtNum(s).c_str(), FmtNum(e).c_str(), FmtNum(mid).c_str(), midAmt * 100.0);
    RECT r2 = { rc.left + 10, iy + 19, rc.right - 10, iy + 39 };
    DrawTextClip(dc, r2, s2, C_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fS);
}

// 点描述窗口：正方形画布。显示固定端点、中间点、曲线；开启添加点时显示灰色虚点与虚线预览，支持鼠标选点/拖点
static void PaintPtPreview(HDC dc) {
    RECT rc = g.rcPtPrev;
    if (rc.right - rc.left < 80) return;
    FillC(dc, rc, C_EDIT);
    FrameC(dc, rc, C_BORDER);
    DrawTextClip(dc, RECT{ rc.left + 10, rc.top + 5, rc.left + 170, rc.top + 27 }, L"点描述曲线预览",
                 C_ACCENT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fB);
    RECT plot;
    CurvePlotRectFor(rc, &plot);
    double yMin = g.ptPrevYMin;
    PaintCurveGridAxes(dc, plot, yMin);
    int pl = plot.left, pr = plot.right, pt = plot.top, pb = plot.bottom;
    const int NS = 100;

    // 判断是否有“灰色幽灵点”：添加点模式开启、鼠标在绘图区内、且没碰到现有点
    bool hasGhost = false;
    double gx = 0.5, gy = 0.5;
    int hoverIdx = -1;
    bool addActive = g.ptAddMode || ((GetKeyState(VK_CONTROL) & 0x8000) != 0);
    if (addActive && !g.ptDrag && g.lastMouse.x >= plot.left && g.lastMouse.x <= plot.right &&
        g.lastMouse.y >= plot.top && g.lastMouse.y <= plot.bottom) {
        gx = (double)(g.lastMouse.x - pl) / (pr - pl);
        gy = yMin + (double)(pb - g.lastMouse.y) / (pb - pt);
        if (gx < 0) gx = 0; if (gx > 1) gx = 1;
        if (gy < 0) gy = 0; if (gy > 1) gy = 1;
        for (size_t i = 0; i < g.ptEdit.size(); i++) {
            int px = pl + (int)(g.ptEdit[i].x * (pr - pl) + 0.5);
            int py = pb - (int)((g.ptEdit[i].y - yMin) * (pb - pt) + 0.5);
            if (abs(px - g.lastMouse.x) <= 8 && abs(py - g.lastMouse.y) <= 8) hoverIdx = (int)i;
        }
        hasGhost = (hoverIdx < 0 && g.ptEdit.size() < 32);
    }

    int saved = SaveDC(dc);
    IntersectClipRect(dc, pl + 1, pt + 1, pr - 1, pb - 1);

    // 当前曲线
    {
        HPEN pen = CreatePen(PS_SOLID, 1, g.ptInterp ? RGB(255, 208, 96) : RGB(255, 176, 88));
        HGDIOBJ oldp = SelectObject(dc, pen);
        int prevX = 0, prevY = 0;
        for (int k = 0; k <= NS; k++) {
            double p = (double)k / NS;
            double amt = PointCurveEval(p, g.ptEdit, g.ptInterp);
            int px = pl + (int)(p * (pr - pl) + 0.5);
            int py = pb - (int)((amt - yMin) * (pb - pt) + 0.5);
            if (k > 0) { MoveToEx(dc, prevX, prevY, nullptr); LineTo(dc, px, py); }
            prevX = px; prevY = py;
        }
        SelectObject(dc, oldp);
        DeleteObject(pen);
    }
    // 灰色幽灵点 + 灰色虚线曲线：预示“点这里会变成什么样”
    if (hasGhost) {
        std::vector<CurvePoint> tmp = g.ptEdit;
        tmp.push_back(CurvePoint(gx, gy));
        HPEN pen = CreatePen(PS_DASH, 1, RGB(135, 142, 155));
        HGDIOBJ oldp = SelectObject(dc, pen);
        int prevX = 0, prevY = 0;
        for (int k = 0; k <= NS; k++) {
            double p = (double)k / NS;
            double amt = PointCurveEval(p, tmp, g.ptInterp);
            int px = pl + (int)(p * (pr - pl) + 0.5);
            int py = pb - (int)((amt - yMin) * (pb - pt) + 0.5);
            if (k > 0) { MoveToEx(dc, prevX, prevY, nullptr); LineTo(dc, px, py); }
            prevX = px; prevY = py;
        }
        SelectObject(dc, oldp);
        DeleteObject(pen);
        // 若为折线，额外画出到左右邻点的灰色连线
        if (g.ptInterp) {
            HPEN lp = CreatePen(PS_DOT, 1, RGB(120, 126, 138));
            HGDIOBJ op = SelectObject(dc, lp);
            double lx = 0, ly = 0, rx = 1, ry = 1;
            for (size_t i = 0; i < g.ptEdit.size(); i++) {
                if (g.ptEdit[i].x < gx) { lx = g.ptEdit[i].x; ly = g.ptEdit[i].y; }
                if (g.ptEdit[i].x > gx && rx == 1 && ry == 1) { rx = g.ptEdit[i].x; ry = g.ptEdit[i].y; }
            }
            int px = pl + (int)(gx * (pr - pl) + 0.5), py = pb - (int)((gy - yMin) * (pb - pt) + 0.5);
            MoveToEx(dc, pl + (int)(lx * (pr - pl) + 0.5), pb - (int)((ly - yMin) * (pb - pt) + 0.5), nullptr); LineTo(dc, px, py);
            MoveToEx(dc, px, py, nullptr); LineTo(dc, pl + (int)(rx * (pr - pl) + 0.5), pb - (int)((ry - yMin) * (pb - pt) + 0.5));
            SelectObject(dc, op);
            DeleteObject(lp);
        }
        int gxp = pl + (int)(gx * (pr - pl) + 0.5), gyp = pb - (int)((gy - yMin) * (pb - pt) + 0.5);
        FillC(dc, RECT{ gxp - 5, gyp - 5, gxp + 6, gyp + 6 }, RGB(150, 156, 168));
        FrameC(dc, RECT{ gxp - 5, gyp - 5, gxp + 6, gyp + 6 }, RGB(80, 84, 92));
    }

    // 固定端点与中间点
    int e0y = pb - (int)((0.0 - yMin) * (pb - pt) + 0.5);
    int e1y = pb - (int)((1.0 - yMin) * (pb - pt) + 0.5);
    FillC(dc, RECT{ pl - 3, e0y - 3, pl + 4, e0y + 4 }, C_ACCENT);
    FillC(dc, RECT{ pr - 3, e1y - 3, pr + 4, e1y + 4 }, C_ACCENT);
    for (size_t i = 0; i < g.ptEdit.size(); i++) {
        int px = pl + (int)(g.ptEdit[i].x * (pr - pl) + 0.5);
        int py = pb - (int)((g.ptEdit[i].y - yMin) * (pb - pt) + 0.5);
        bool sel = ((int)i == g.ptSel);
        bool hov = ((int)i == hoverIdx);
        int r = sel ? 6 : (hov ? 5 : 4);
        FillC(dc, RECT{ px - r, py - r, px + r + 1, py + r + 1 }, sel ? RGB(255, 240, 150) : RGB(255, 208, 96));
        FrameC(dc, RECT{ px - r, py - r, px + r + 1, py + r + 1 }, sel ? RGB(255, 255, 255) : RGB(60, 44, 16));
    }
    RestoreDC(dc, saved);

    // 画布底部信息（自动换行，避免右侧被截断）
    int iy = pb + 22;
    std::wstring l1 = WFormat(L"中间点 %d/32 · ", (int)g.ptEdit.size());
    if (g.ptSel >= 0 && g.ptSel < (int)g.ptEdit.size())
        l1 += WFormat(L"选中点 %d (%.1f%%, %.1f%%)", g.ptSel + 1, g.ptEdit[g.ptSel].x * 100.0, g.ptEdit[g.ptSel].y * 100.0);
    else l1 += L"未选中";
    int yAfter = DrawWrapText(dc, RECT{ rc.left + 8, iy, rc.right - 8, rc.bottom - 4 }, l1,
                              C_TEXT, g_fXS, 15);
    bool ctrlHeld = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    std::wstring l2 = g.ptAddMode
        ? (g.ptCtrlHold ? L"Ctrl 连续加点中：点击空白处继续添加，松开 Ctrl 退出"
                        : (hasGhost ? WFormat(L"灰点预览：点击将添加 (%.1f%%, %.1f%%)，加完自动关闭", gx * 100.0, gy * 100.0) : L"添加点已开启：点击空白处添加一个点后自动关闭，再点按钮可取消"))
        : (ctrlHeld ? L"按住 Ctrl：在空白处左键连续加点，松开 Ctrl 自动退出"
                    : L"拖点/选点 · 点“添加点”或 Ctrl+左键 加点 · Ctrl+Z/Y 撤销");
    DrawWrapText(dc, RECT{ rc.left + 8, yAfter + 1, rc.right - 8, rc.bottom - 4 }, l2,
                 g.ptAddMode ? RGB(175, 182, 196) : C_DIM, g_fXS, 15);
}

static void PaintModal(HDC dc) {
    if (g.modal == M_NONE) return;
    RECT client = { 0, 0, g.W, g.H };
    FillC(dc, client, RGB(10, 13, 19));
    RectC(dc, g.rcModal, C_PANEL, C_ACCENT);
    RECT titleBar = { g.rcModal.left + 1, g.rcModal.top + 1, g.rcModal.right - 1, g.rcModal.top + 42 };
    FillC(dc, titleBar, C_PANEL2);
    DrawTextClip(dc, RECT{ titleBar.left + 16, titleBar.top, titleBar.right - 16, titleBar.bottom }, g.modalTitle, C_TEXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE, g_fT);
    if (g.modal == M_HELP) {
        PaintHelp(dc);
        PaintBtns(dc, g.mbtns);
        return;
    }
    int n = (int)g.fields.size();
    for (int i = 0; i < n; i++) {
        const Field& f = g.fields[(size_t)i];
        if (!f.visible) continue;
        RECT lr;
        if (g.modal == M_BPM) {
            lr = RECT{ f.r.left - 96, f.r.top, f.r.left - 6, f.r.bottom };
        } else if (g.modal == M_EVPOINTS) {
            lr = RECT{ f.r.left - 108, f.r.top, f.r.left - 8, f.r.bottom };
        } else {
            lr = RECT{ g.rcModal.left + 14, f.r.top, f.r.left - 8, f.r.bottom };
        }
        DrawTextClip(dc, lr, f.label, (i == g.focusField || g.activeBox == BX_FIELD0 + i) ? C_TEXT : C_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fUi);
        PaintBox(dc, BX_FIELD0 + i, f.r, f.mode != BM_TEXT, true);
    }
    if (g.modal == M_META) {
        DrawTextClip(dc, g.rcMetaCoverLabel, L"封面 illustration", C_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fUi);
        std::wstring ct = g.metaCoverName.empty() ? std::wstring(L"default_picture.png") : g.metaCoverName;
        if (ct == L"default_picture.png") ct += L"（默认）";
        DrawTextClip(dc, g.rcMetaCoverText, ct, C_TEXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fUi);
        DrawTextClip(dc, g.rcMetaBgLabel, L"游玩背景 background", C_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fUi);
        std::wstring bt = g.metaBgName.empty() ? std::wstring(L"default_picture.png") : g.metaBgName;
        if (bt == L"default_picture.png") bt += L"（默认）";
        DrawTextClip(dc, g.rcMetaBgText, bt, C_TEXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fUi);
    }
    if (g.modal == M_LOUD) {
        DrawWrapText(dc, g.rcLoudHint, L"1 帧 = 1 ms；起止帧都包含；dB 正数更响、负数更轻（−60~+24）；可用“填入当前帧/全曲”快捷填写", C_DIM, g_fS, 18);
    }
    if (g.modal == M_HITVOL) {
        RECT hr = { g.rcModal.left + 16, g.rcModal.top + 52 + n * 32 + 6, g.rcModal.right - 16, g.rcModal.top + 52 + n * 32 + 46 };
        DrawWrapText(dc, hr, L"预览时按键打击音效音量：0=静音，100=原始，200=两倍；确定后立即试听", C_DIM, g_fS, 18);
    }
    if (g.modal == M_FIT) {
        RECT hr = { g.rcModal.left + 16, g.rcModal.top + 52 + n * 32 + 10, g.rcModal.right - 16, g.rcModal.bottom - 48 };
        int y = hr.top;
        y = DrawWrapText(dc, RECT{ hr.left, y, hr.right, hr.bottom },
                         L"导出 chart.json / PEZ 时，表达式与点描述曲线会按此精度烘焙成多段线性标准事件（easingType=1），不再写入 curveMode / expr / curvePoints / curveInterp 等任何私有扩展字段，Phira / RPE 均可直接识别并正常播放；流速事件也会避开标准不支持的贝塞尔字段。",
                         C_TEXT, g_fS, 18) + 6;
        y = DrawWrapText(dc, RECT{ hr.left, y, hr.right, hr.bottom },
                         L"误差上限 = 折线偏离原曲线的最大进度误差（占变化进度 0~100% 的百分点，范围 0.01~10.00，默认 0.5）。越小越接近原曲线、分段越多；越大分段越少。单个事件最多 512 段，时间按 1/9600 拍对齐。",
                         C_DIM, g_fS, 18) + 6;
        DrawWrapText(dc, RECT{ hr.left, y, hr.right, hr.bottom },
                     L"折线点描述按原始折点精确拆分，不受此误差值影响（只受 1/9600 拍量化影响）；导出后原曲线会变成标准分段事件，PEr 重新打开看到的是分段后的关键帧。",
                     C_DIM, g_fS, 18);
    }
    if (g.modal == M_NOTE_ADD || g.modal == M_NOTE_EDIT) {
        if (!g.mbtns.empty()) {
            RECT lr = { g.rcModal.left + 14, g.mbtns[0].r.top, g.mbtns[0].r.left - 8, g.mbtns[0].r.bottom };
            DrawT(dc, lr, L"音符类型（单选）", C_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE, g_fUi);
        }
    }
    if (g.modal == M_BPM) {
        RECT hint = { g.rcModal.left + 16, g.rcModal.bottom - 61, g.rcModal.right - 250, g.rcModal.bottom - 8 };
        DrawWrapText(dc, hint, L"起始帧 = 该 BPM 生效那一帧（1 帧 = 1 ms；offset 保持 0 与音频同起同止）", C_DIM, g_fS, 18);
    }
    if (g.modal == M_EVENT_ADD || g.modal == M_EVENT_EDIT) {
        // 右侧实时预览 + 下方字段说明（完整语法见帮助 F1）
        PaintEventPreview(dc);
        static const wchar_t* kEvHints[5] = {
            L"三种变化曲线用勾选切换：内置缓动（1~29，填 0 才展开贝塞尔一行）、表达式 y=f(x)、点描述（点“编辑点曲线…”单独窗口）。",
            L"贝塞尔（内置缓动填 0）：P0(0%,0%) 与 P3(100%,100%) 固定，一行填 x1,y1,x2,y2（0~1），例 0.25,0.1,0.25,1。",
            L"表达式：x 为时间 0~100%，y 为变化进度 0~100%；支持 + - * / % ^、括号、隐式乘法 2x、比较、&& ||、cond?a:b。",
            L"函数 sin cos tan asin acos atan atan2 sinh cosh tanh exp ln lg log2 sqrt cbrt abs sign floor ceil round trunc fract tri deg rad min max pow mod hypot step smoothstep lerp clamp if，常量 pi tau e phi。",
            L"例：x、100*(1-(1-x/100)^3)、100*sin(x/100*pi/2)、50-50*cos(pi*x/100)、smoothstep(0,100,x)。写错时预览下方红字指出原因，“确定”会拦下。右侧预览框内可用鼠标滚轮连续平滑地上下平移纵轴（不限制范围），查看超出 0~100% 的回弹/过冲部分。",
        };
        int visN = 0;
        for (size_t k = 0; k < g.fields.size(); k++) if (g.fields[k].visible) visN++;
        int leftBottom = g.rcModal.top + 52 + visN * 32 + 40;
        int prevBottom = g.rcEvPrev.bottom;
        int listBottom = 0;
        // 勾选“内置缓动”时，在勾选框下方、预览框左侧的空地里展示全部 29 种缓动（4 列 × 8 行，当前值高亮）
        if (g.editingEvTmp.curve == CM_EASE) {
            int listLeft = g.rcModal.left + 232;
            int listRight = g.rcEvPrev.left - 16;
            int listTop = leftBottom;
            int cols = 4, rows = 8, cellH = 17;
            if (listRight - listLeft >= 200) {
                int listW = listRight - listLeft;
                int cellW = listW / cols;
                int listH = rows * cellH;
                RECT box = { listLeft, listTop, listRight, listTop + listH };
                FillC(dc, box, RGB(15, 20, 29));
                FrameC(dc, box, C_BORDER);
                int curEz = LiveFieldInt(5, 1);
                for (int e = 1; e <= 29; e++) {
                    int idx = e - 1;
                    int col = idx / rows;
                    int rw = idx % rows;
                    int x0 = listLeft + 4 + col * cellW;
                    int y0 = listTop + 1 + rw * cellH;
                    RECT ir = { x0, y0, x0 + cellW - 4, y0 + cellH - 1 };
                    bool on = (e == curEz);
                    if (on) FillC(dc, ir, RGB(32, 54, 82));
                    std::wstring nm = EasingName(e);
                    size_t sp = nm.find(L" (");
                    if (sp != std::wstring::npos) nm = nm.substr(0, sp);
                    std::wstring line = WFormat(L"%d %s", e, nm.c_str());
                    DrawTextClip(dc, RECT{ ir.left + 3, ir.top, ir.right - 1, ir.bottom }, line,
                                 on ? RGB(255, 255, 255) : C_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE, g_fXS);
                }
                listBottom = listTop + listH;
            }
        }
        int hy = ((leftBottom > prevBottom ? leftBottom : prevBottom) > listBottom
                  ? (leftBottom > prevBottom ? leftBottom : prevBottom) : listBottom) + 6;
        for (int k = 0; k < 5; k++) {
            if (hy + 18 > g.rcModal.bottom - 46) break;
            RECT hr = { g.rcModal.left + 14, hy, g.rcModal.right - 20, g.rcModal.bottom - 46 };
            hy = DrawWrapText(dc, hr, kEvHints[k], C_DIM, g_fXS, 18) + 2;
        }
    }
    if (g.modal == M_EVPOINTS) {
        PaintPtPreview(dc);
        int rx = g.rcPtPrev.right + 24;
        int right = g.rcModal.right - 20;
        int bottom = g.rcModal.bottom - 54;
        int ty = g.rcModal.top + 64 + 42 + 46 + 76;
        std::wstring sum = WFormat(L"中间点：%d / 32（共 %d 个点，%s）", (int)g.ptEdit.size(), (int)g.ptEdit.size() + 2,
                                   g.ptInterp ? L"折线连接" : L"多项式曲线");
        ty = DrawWrapText(dc, RECT{ rx, ty, right, bottom }, sum, C_TEXT, g_fS, 20) + 2;
        ty = DrawWrapText(dc, RECT{ rx, ty, right, bottom },
                          g.ptSel >= 0 ? WFormat(L"已选中：点 %d（可在画布内拖动）", g.ptSel + 1) : L"未选中点：在预览里点击任意中间点可选中并拖动",
                          C_DIM, g_fS, 20) + 8;
        ty = DrawWrapText(dc, RECT{ rx, ty, right, bottom },
                          L"点“添加点”后按钮亮起，点击预览加一个点后自动关闭；再点按钮取消。按住 Ctrl 在预览左键可连续加点，松开 Ctrl 退出。",
                          C_DIM, g_fS, 20) + 8;
        DrawWrapText(dc, RECT{ rx, ty, right, bottom },
                     L"固定端点 (0%,0%) 与 (100%,100%) 不可拖动；窗口内 Ctrl+Z / Ctrl+Y 可撤销 / 重做加点、删点、拖点和切换连接方式。",
                     C_DIM, g_fS, 20);
    }
    PaintBtns(dc, g.mbtns);
}

// ---------------------------------------------------------------- 右栏
static void PaintRight(HDC dc) {
    RECT rp = g.rcRight;
    FillC(dc, rp, C_PANEL);
    int rx = RL.rx, rw = RL.rw;

    // ---- 音符添加（按钮打开弹窗；主页面上不放修改输入框） ----
    DrawTextClip(dc, RECT{ rx, RL.yCap1, rx + rw, RL.yAdd }, L"音符添加（弹窗编辑，1 帧 = 1 ms）", C_ACCENT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fB);
    DrawTextClip(dc, RECT{ rx, RL.yTip1, rx + rw, RL.yTip1 + 20 }, L"点按钮或 Q/W/E/R 打开弹窗填写后确定", C_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fS);

    // ---- 选中音符 ----
    DrawTextClip(dc, RECT{ rx, RL.yCap2, rx + rw, RL.yAct }, L"选中音符（Shift 多选 / 框选）", C_ACCENT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fB);
    DrawTextClip(dc, RECT{ rx, RL.yTip2, rx + rw, RL.yTip2 + 20 }, L"双击音符或按 Enter 打开属性弹窗修改", C_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fS);

    // ---- 判定线事件 ----
    DrawTextClip(dc, RECT{ rx, RL.yCap3, rx + rw, RL.yEvC }, L"判定线事件", C_ACCENT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fB);
    DrawTextClip(dc, RECT{ rx, RL.yTip3, rx + rw, RL.yTip3 + 20 }, L"双击事件或按 Enter 打开属性弹窗修改", C_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fS);

    // ---- 判定线 / 事件层信息 ----
    DrawTextClip(dc, RECT{ rx, RL.yCap4, rx + rw, RL.yLineNav }, L"判定线 / 事件层信息", C_ACCENT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fB);
    const Line& L = g.chart.CurLine();
    int infoY = RL.yInfo;
    if (infoY < g.rcRight.bottom - 14) {
        RECT info = { rx, infoY, rx + rw, g.rcRight.bottom - 4 };
        std::wstring s;
        s += WFormat(L"线 %d/%d：%s | 事件层 %d/%d | 音符 %d 个\n", g.chart.curLine + 1, (int)g.chart.lines.size(), L.name.c_str(),
                     g.chart.curLayer + 1, (int)L.layers.size(), (int)L.notes.size());
        s += WFormat(L"贴图 %s | 锚点 %.2f,%.2f | 父线 %d\n", L.texture.c_str(), L.anchorX, L.anchorY, L.father);
        s += WFormat(L"zOrder %s | BPM×%s\n", FmtNum(L.zOrder).c_str(), FmtNum(L.bpmFactor).c_str());
        s += WFormat(L"偏移 %d ms | 时长 %.3fs（%d 帧）", (int)floor(g.chart.offset + 0.5),
                     TotalDuration(), MaxFrame());
        DrawWrapText(dc, info, s, C_TEXT, g_fS, 18);
    }
}

static void PaintLeft(HDC dc) {
    RECT lp = g.rcLeft;
    FillC(dc, lp, C_PANEL);
    RECT cap = { 8, lp.top + 3, lp.right - 6, lp.top + 24 };
    DrawTextClip(dc, cap, WFormat(L"判定线（%d，点击切换）", (int)g.chart.lines.size()), C_ACCENT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fB);

    RECT ll = g.rcLineList;
    FillC(dc, ll, RGB(14, 19, 27));
    FrameC(dc, ll, C_BORDER);
    const int rowH = 24;
    int n = (int)g.chart.lines.size();
    int viewH = ll.bottom - ll.top;
    if (viewH < 1) viewH = 1;
    double contentH = (double)n * rowH;
    double maxScroll = contentH > viewH ? contentH - viewH : 0.0;
    // 只在“当前判定线索引变化”时自动滚入可见区；手动滚轮/拖滚动条后不再每帧把视图拉回当前线
    if (g.chart.curLine >= 0 && g.chart.curLine != g.lineListCurLine) {
        g.lineListCurLine = g.chart.curLine;
        double top = (double)g.chart.curLine * rowH;
        double bot = top + rowH;
        if (top < g.lineListScrollTarget) g.lineListScrollTarget = top;
        else if (bot > g.lineListScrollTarget + viewH) g.lineListScrollTarget = bot - viewH;
    }
    if (g.lineListScrollTarget < 0) g.lineListScrollTarget = 0;
    if (g.lineListScrollTarget > maxScroll) g.lineListScrollTarget = maxScroll;
    if (g.lineListScroll < 0) g.lineListScroll = 0;
    if (g.lineListScroll > maxScroll) g.lineListScroll = maxScroll;

    bool hasScroll = contentH > viewH;
    int listRight = ll.right - (hasScroll ? 11 : 1);
    int first = (int)floor(g.lineListScroll / rowH);
    int saved = SaveDC(dc);
    IntersectClipRect(dc, ll.left + 1, ll.top + 1, listRight, ll.bottom - 1);
    for (int r = -1; r <= viewH / rowH + 1; r++) {
        int i = first + r;
        if (i < 0 || i >= n) continue;
        int y = ll.top + (int)floor((double)i * rowH - g.lineListScroll + 0.5);
        if (y >= ll.bottom || y + rowH <= ll.top) continue;
        const Line& L = g.chart.lines[(size_t)i];
        RECT rr = { ll.left + 1, y, listRight, y + rowH - 1 };
        if (i == g.chart.curLine) FillC(dc, rr, C_BTNA);
        else if (i % 2) FillC(dc, rr, RGB(19, 25, 35));
        std::wstring s = WFormat(L"%d. %s  ♪%d", i + 1, L.name.c_str(), (int)L.notes.size());
        DrawTextClip(dc, rr, s, i == g.chart.curLine ? RGB(255, 255, 255) : C_TEXT,
                     DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fUi);
    }
    RestoreDC(dc, saved);
    if (hasScroll) {
        int trackTop = ll.top + 2, trackBot = ll.bottom - 2;
        int trackH = trackBot - trackTop;
        RECT tr = { ll.right - 8, trackTop, ll.right - 3, trackBot };
        FillC(dc, tr, RGB(26, 34, 47));
        int thumbH = (int)floor((double)trackH * (double)viewH / contentH + 0.5);
        if (thumbH < 18) thumbH = 18;
        if (thumbH > trackH) thumbH = trackH;
        int travel = trackH - thumbH;
        double frac = maxScroll > 1e-9 ? g.lineListScroll / maxScroll : 0.0;
        if (frac < 0) frac = 0;
        if (frac > 1) frac = 1;
        int thumbY = trackTop + (int)floor((double)travel * frac + 0.5);
        RECT th = { ll.right - 8, thumbY, ll.right - 3, thumbY + thumbH };
        FillC(dc, th, g.dragMode == 12 ? C_ACCENT : C_ACCENT2);
    }
    if (g.chart.lines.empty())
        DrawT(dc, ll, L"（无判定线）", C_DIM, DT_CENTER | DT_VCENTER | DT_SINGLELINE, g_fS);
}

void PaintAll(HDC dc) {
    bool lite = g_litePaint;   // 播放时定时刷新只重画预览/时间轴/读数，静态面板沿用后台缓冲里的上一帧
    g_litePaint = false;
    if (!lite) ClearTextScrollItems();
    auto paintTopInfo = [&](bool full) {
        if (full) {
            FillC(dc, g.rcTop2, C_PANEL);
            FillC(dc, RECT{ 0, g.rcTop2.bottom - 1, g.W, g.rcTop2.bottom }, C_BORDER);
        }
        const Btn* spdN = nullptr;
        const Btn* spdP = nullptr;
        for (size_t i = 0; i < g.btns.size(); i++) {
            if (g.btns[i].id == B_SPDN) spdN = &g.btns[i];
            if (g.btns[i].id == B_SPDP) spdP = &g.btns[i];
        }
        if (spdN && spdP) {
            RECT sr = { spdN->r.right, g.rcTop2.top + 5, spdP->r.left, g.rcTop2.bottom - 5 };
            if (!full) FillC(dc, sr, C_PANEL);
            DrawT(dc, sr, WFormat(L"%.2f×", g.playSpeed), C_ACCENT2, DT_CENTER | DT_VCENTER | DT_SINGLELINE, g_fB);
            RECT lr = { spdP->r.right + 6, g.rcTop2.top + 5, g.rcFrameTop.left - 2, g.rcTop2.bottom - 5 };
            if (!full) FillC(dc, lr, C_PANEL);
            DrawT(dc, lr, L"帧", C_TEXT, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, g_fUi);
        }
        if (!full) FillC(dc, g.rcFrameTop, C_PANEL);
        PaintBox(dc, BX_FRAME_TOP, g.rcFrameTop, true, true);
        EnsureCompiled();
        double a = AudioSecOfFrame(g.frame);
        double b = g.cc.tempo.Beat(ChartSecOfAudio(a));
        double bpm = g.cc.tempo.BpmAtBeat(b > 0 ? b : 0);
        RECT info = g.rcTop2Info;
        if (!full) FillC(dc, info, C_PANEL);
        std::wstring s = WFormat(L"时间 %s   拍 %.3f   BPM %.2f   帧 %d / %d   时长 %.3fs", TimeStrMs(a).c_str(), b, bpm, g.frame, MaxFrame(), TotalDuration());
        DrawTextClip(dc, info, s, C_TEXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fUi);
    };

    if (!lite) {
        RECT client = { 0, 0, g.W, g.H };
        FillC(dc, client, C_BG);
        // ---------- 顶栏 ----------
        FillC(dc, g.rcTop, C_PANEL2);
        FillC(dc, RECT{ 0, g.rcTop.bottom - 1, g.W, g.rcTop.bottom }, C_BORDER);
        paintTopInfo(true);
        // 文件名
        std::wstring fn = g.filePath.empty() ? L"未保存" : FileNameOf(g.filePath);
        if (g.dirty) fn += L" *";
        RECT fr = { g.W - 330, g.rcTop.top + 2, g.W - 8, g.rcTop.bottom - 2 };
        DrawTextClip(dc, fr, fn, C_DIM, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS, g_fUi);
        PaintLeft(dc);
        PaintRight(dc);
        PaintBtns(dc, g.btns);
    } else {
        paintTopInfo(false);
        // 播放时也需要实时刷新的动态区域
        PaintPreview(dc);
        PaintTimeline(dc);
        // 顶栏第二行和时间轴标题栏里的按钮会被动态区域重绘覆盖，需补画；其余静态按钮沿用后台缓冲里的上一帧
        for (size_t i = 0; i < g.btns.size(); i++) {
            const RECT& br = g.btns[i].r;
            bool overTop = !(br.right <= 0 || br.left >= g.W || br.bottom <= g.rcTop2.top || br.top >= g.rcTop2.bottom);
            bool overTlHead = !(br.right <= g.rcTimeline.left || br.left >= g.rcTimeline.right || br.bottom <= g.rcTlHead.top || br.top >= g.rcTlHead.bottom);
            if (overTop || overTlHead) PaintBtn(dc, g.btns[i], g.btns[i].id == g.hoverBtn, g.btns[i].id == g.pressBtn);
        }
    }

    if (!lite) { PaintPreview(dc); PaintTimeline(dc); }

    // ---------- 面板边框 ----------
    if (!lite) {
        FrameC(dc, g.rcLeft, C_BORDER);
        FrameC(dc, g.rcRight, C_BORDER);
    }
    FrameC(dc, g.rcTimeline, C_BORDER);

    // ---------- 加载进度 ----------
    if (g.loading) {
        int bw = 440, bh = 62;
        int bx = g.rcPreview.left + (g.rcPreview.right - g.rcPreview.left) / 2 - bw / 2;
        int by = g.rcPreview.top + (g.rcPreview.bottom - g.rcPreview.top) / 2 - bh / 2;
        RECT rr = { bx, by, bx + bw, by + bh };
        RectC(dc, rr, RGB(14, 19, 28), C_ACCENT);
        float pr = g.loadProgress;
        if (pr < 0) pr = 0;
        if (pr > 1) pr = 1;
        RECT track = { bx + 12, by + bh - 20, bx + bw - 12, by + bh - 10 };
        FillC(dc, track, RGB(26, 36, 50));
        RECT bar = { track.left, track.top, track.left + (int)((track.right - track.left) * pr), track.bottom };
        FillC(dc, bar, C_ACCENT);
        std::wstring s = (pr >= 0.999f) ? L"正在准备音频…" : WFormat(L"正在加载音频（解码用于预览播放）：%d%%", (int)(pr * 100));
        RECT tr = { bx + 12, by + 6, bx + bw - 12, by + bh - 22 };
        DrawTextClip(dc, tr, s, C_TEXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fUi);
    }

    // ---------- 打开谱面等同步耗时操作的加载遮罩 ----------
    if (g.busy) {
        int bw = 470, bh = 76;
        int bx = g.rcPreview.left + (g.rcPreview.right - g.rcPreview.left) / 2 - bw / 2;
        int by = g.rcPreview.top + (g.rcPreview.bottom - g.rcPreview.top) / 2 - bh / 2;
        RECT rr = { bx, by, bx + bw, by + bh };
        RectC(dc, rr, RGB(14, 19, 28), C_ACCENT);
        RECT tr = { bx + 14, by + 8, bx + bw - 14, by + 40 };
        DrawTextClip(dc, tr, g.busyText.empty() ? L"正在加载…" : g.busyText, C_TEXT,
                     DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fUi);
        RECT track = { bx + 14, by + bh - 24, bx + bw - 14, by + bh - 14 };
        FillC(dc, track, RGB(26, 36, 50));
        int tw2 = track.right - track.left;
        int seg = 110;
        unsigned long long tick = GetTickCount64();
        int off = (int)((tick / 10) % (unsigned long long)(tw2 + seg)) - seg;
        int l = track.left + (off < 0 ? 0 : off);
        int r = track.left + off + seg;
        if (r > track.right) r = track.right;
        if (l < track.left) l = track.left;
        if (r > l) {
            RECT bar = { l, track.top, r, track.bottom };
            FillC(dc, bar, C_ACCENT);
        }
        // 转圈提示（右上角小圆环，按时间旋转）
        {
            int ccx = bx + bw - 26, ccy = by + 22, rad = 9;
            for (int k = 0; k < 8; k++) {
                double ang = ((tick / 60) % 8 + k) * 3.14159265358979323846 / 4.0;
                int x1 = ccx + (int)(cos(ang) * rad), y1 = ccy + (int)(sin(ang) * rad);
                int x2 = ccx + (int)(cos(ang) * (rad - 5)), y2 = ccy + (int)(sin(ang) * (rad - 5));
                COLORREF c = LerpColor(RGB(30, 44, 62), C_ACCENT, (double)(8 - k) / 8.0);
                HPEN pen = CreatePen(PS_SOLID, 2, c);
                HGDIOBJ old = SelectObject(dc, pen);
                MoveToEx(dc, x1, y1, nullptr); LineTo(dc, x2, y2);
                SelectObject(dc, old); DeleteObject(pen);
            }
        }
    }

    // ---------- 后台关键帧分析提示（与 AAr 相同的小黄字，不遮挡编辑） ----------
    if (g.kfBusy) {
        float pr = g.kfProgress;
        if (pr < 0.0f) pr = 0.0f;
        if (pr > 1.0f) pr = 1.0f;
        int pct = (int)(pr * 100.0f + 0.5f);
        RECT tr = { g.rcPreview.left + 8, g.rcPreview.top + 8,
                    g.rcPreview.right - 8, g.rcPreview.top + 34 };
        int sp = SaveDC(dc);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 214, 64));
        HFONT old = (HFONT)SelectObject(dc, g_fUi);
        wchar_t msg[96];
        swprintf(msg, 96, L"正在后台分析关键帧… %d%%", pct);
        DrawTextW(dc, msg, -1, &tr,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old);
        RestoreDC(dc, sp);
        // 细进度条：始终显示在当前预览区顶部文字下方
        int bx0 = g.rcPreview.left + (g.rcPreview.right - g.rcPreview.left) / 4;
        int bx1 = g.rcPreview.right - (g.rcPreview.right - g.rcPreview.left) / 4;
        int by0 = g.rcPreview.top + 36;
        int bh = 5;
        if (bx1 > bx0 + 4) {
            RECT bg = { bx0, by0, bx1, by0 + bh };
            FillC(dc, bg, RGB(30, 44, 62));
            RECT fg = { bx0, by0, bx0 + (int)((bx1 - bx0) * pr + 0.5f), by0 + bh };
            if (fg.right > fg.left) FillC(dc, fg, RGB(255, 214, 64));
        }
    }

    // ---------- 状态栏 ----------
    FillC(dc, g.rcStatus, C_PANEL2);
    {
        FillC(dc, RECT{ 0, g.rcStatus.top, g.W, g.rcStatus.top + 1 }, C_BORDER);
        // 右侧：音频信息（不做分析、不呈现波形，仅用于预览播放）
        std::wstring ar;
        if (g.doc.hasAudio) {
            const wchar_t* chs = (g.doc.audio.channels == 1) ? L"单声道" : ((g.doc.audio.channels == 2) ? L"立体声" : L"多声道");
            ar = WFormat(L"音频：%s  %.3fs  %d Hz  %s", g.doc.fileName.c_str(), AudioDuration(), g.doc.audio.sampleRate, chs);
        } else if (g.loading) {
            ar = L"音频加载中…";
        } else {
            ar = L"未加载音频";
        }
        int tgL = g.rcPageToggle.left - 8;
        int tgR = g.rcPageToggle.right + 8;
        int rightAvail = g.W - tgR - 8;
        if (rightAvail < 80) rightAvail = 80;
        int arW = TextW(dc, ar, g_fS) + 16;
        if (arW > rightAvail) arW = rightAvail;
        RECT sr2 = { g.W - arW, g.rcStatus.top + 1, g.W - 8, g.rcStatus.bottom };
        DrawTextClip(dc, sr2, ar, g.doc.hasAudio ? C_ACCENT2 : C_DIM, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fS);
        RECT sr = { 10, g.rcStatus.top + 1, tgL > 60 ? tgL : 60, g.rcStatus.bottom };
        if (!g.notice.empty()) {
            DrawTextClip(dc, sr, g.notice, C_ACCENT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fUi);
        } else {
            std::wstring st = WFormat(L"就绪 | 1 帧 = 1 ms | %.0f px/s | 空格 播放  ←/→ ±1帧  ↑/↓ ±5秒  Q/W/E/R 加音符  右键 菜单  F1/Ctrl+H 帮助 | 撤销 %d / 重做 %d",
                                      g.pxPerSec, (int)g.undoStack.size(), (int)g.redoStack.size());
            DrawTextClip(dc, sr, st, C_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, g_fUi);
        }
    }
    PaintPageSwitch(dc);

    // ---------- 模态框 ----------
    if (g.modal != M_NONE) {
        PaintModal(dc);
    }

    // ---------- 悬停提示（tooltip，约 10 字功能说明）----------
    if (g.tipVisible && g.hoverBtn > 0 && !g.loading) {
        std::wstring dynamicTip;
        const std::wstring* tip = nullptr;
        if (g.hoverBtn == 900000 && g.kfTipFrame >= 0) {
            float kp = 0.0f;
            if (g.kfTipFrame < (int)g.kfCache.prob.size()) kp = g.kfCache.prob[(size_t)g.kfTipFrame];
            dynamicTip = WFormat(L"关键帧 帧 %d · 强度 %.3f", g.kfTipFrame, kp);
            tip = &dynamicTip;
        } else {
            const std::vector<Btn>& v = (g.modal != M_NONE) ? g.mbtns : g.btns;
            for (size_t i = 0; i < v.size(); i++) {
                if (v[i].id == g.hoverBtn && !v[i].tip.empty()) { tip = &v[i].tip; break; }
            }
        }
        if (tip) {
            int tw = TextW(dc, *tip, g_fUi) + 18;
            int th = 26;
            bool multi = false;
            int calcW = 0, calcH = 0;
            int maxW = g.W - 24;
            if (tw > maxW) {
                multi = true;
                HFONT of = (HFONT)SelectObject(dc, g_fUi);
                RECT cr = { 0, 0, maxW - 18, 0 };
                DrawTextW(dc, tip->c_str(), -1, &cr, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
                SelectObject(dc, of);
                calcW = cr.right;
                calcH = cr.bottom;
                if (calcW < 60) calcW = 60;
                tw = calcW + 18;
                th = calcH + 12;
            }
            int tx = g.lastMouse.x + 14, ty = g.lastMouse.y + 20;
            if (tx + tw > g.W - 4) tx = g.W - 4 - tw;
            if (ty + th > g.H - 4) ty = g.lastMouse.y - th - 8;
            if (tx < 4) tx = 4;
            if (ty < 4) ty = 4;
            RECT trr = { tx, ty, tx + tw, ty + th };
            FillC(dc, trr, RGB(44, 38, 22));
            FrameC(dc, trr, RGB(255, 210, 110));
            if (multi) {
                RECT ir = { tx + 9, ty + 6, tx + 9 + calcW, ty + 6 + calcH };
                HFONT of = (HFONT)SelectObject(dc, g_fUi);
                SetTextColor(dc, RGB(255, 232, 170));
                SetBkMode(dc, TRANSPARENT);
                DrawTextW(dc, tip->c_str(), -1, &ir, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
                SelectObject(dc, of);
            } else {
                DrawT(dc, trr, *tip, RGB(255, 232, 170), DT_CENTER | DT_VCENTER | DT_SINGLELINE, g_fUi);
            }
            g.tipRect = trr;
        }
    }
}

// ---------- 底部二选一页面滑钮：PhiraEditor / 音频分析器 ----------
void PaintPageSwitch(HDC dc) {
    if (g.rcPageToggle.right <= g.rcPageToggle.left) return;
    RECT all = g.rcPageToggle;
    FillC(dc, all, RGB(14, 20, 30));
    FrameC(dc, all, RGB(78, 94, 118));
    bool aar = (g.workPage == 1);
    RECT act = aar ? g.rcPageAAr : g.rcPagePEr;
    FillC(dc, act, RGB(255, 196, 64));
    COLORREF cOn = RGB(20, 20, 20), cOff = RGB(170, 186, 206);
    DrawT(dc, g.rcPagePEr, L"PhiraEditor", aar ? cOff : cOn, DT_CENTER | DT_VCENTER | DT_SINGLELINE, g_fUi);
    DrawT(dc, g.rcPageAAr, L"音频分析器", aar ? cOn : cOff, DT_CENTER | DT_VCENTER | DT_SINGLELINE, g_fUi);
}
