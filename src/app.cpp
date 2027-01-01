// ============================================================================
//  app.cpp — 应用全局状态、命令、输入框、鼠标编辑、模态框、播放、文件读写
// ============================================================================
#include "app.h"
#include "ui.h"

App g;
bool g_litePaint = false;
static void FpRecomputeAll();
void SetFpBaseline();
void CloseNoiseWindow();
static void NoiseEditorSyncIfStale();

App::App()
    : hwnd(nullptr), W(1366), H(740), keyWnd(nullptr), keyList(nullptr), kfBusy(false), kfProgress(0.0f), kfWantedList(false), kfDirtyF0(-1), kfDirtyF1(-1), workPage(0), aarWnd(nullptr), aarMod(nullptr), aarCreate(nullptr), aarLaunchFailed(false), chartRev(1), ccRev(0), dirty(false), busy(false),
      fpA(0), fpB(0), baseFpA(0), baseFpB(0), audioFpA(0), audioFpB(0),
      baseAudioFpA(0), baseAudioFpB(0), srcAudioFpA(0), srcAudioFpB(0), lastAddType(1),
      loading(false), loadProgress(0), playing(false), playSpeed(1.0), hitVolume(1.0), fitTolPct(0.5), follow(true), playTime(0), lastHitAudio(0), silentStartTick(0), silentStartPos(0),
      frame(0), viewStart(0), pxPerSec(100.0), snapOn(false),
      selKind(0), selLine(0), selLayer(0), selTrack(0), selEvIdx(-1), selNoteIdx(-1),
      activeBox(0), dragFieldIdx(-1),
      modal(M_NONE), focusField(0), caret(0), noteTypeSel(0), aboveSel(1), evTrackSel(0), modalLineIdx(0),
      modalInt(0), editingNote(false), editingEv(false),
      helpLineH(21), helpScroll(0), helpMaxScroll(0), dragHelpScroll(false), dragHelpGrab(0), dragHelpTravel(0), dragHelpMax(0),
      tlRowH(22),
      lineListScroll(0.0), lineListScrollTarget(0.0), lineListCurLine(-1),
      hoverBtn(0), hoverSince(0), tipVisible(false), kfTipFrame(-1), dragMode(0), dragMoved(0), dragPushedUndo(false), dragViewStart0(0),
      dragStartFrame(0), dragOrigVal(0), dragOrigVal2(0), dragEvIdx(-1), dragBoxSel(false),
      previewScale(1.0), ivX(0), ivY(0), ivW(0), ivH(0),
      noticeUntil(0), bpmDelPending(-1) {
    quickXText = L"0";
    quickLenText = L"250";
    frameText = L"0";
    speedText = L"1.00";
    boxEd.resize(BX_FIELD_MAX);
    memset(&lastMouse, 0, sizeof(lastMouse));
    memset(&tipRect, 0, sizeof(tipRect));
    memset(&dragStart, 0, sizeof(dragStart));
    memset(&boxSelRect, 0, sizeof(boxSelRect));
    memset(&rcHelpView, 0, sizeof(rcHelpView));
    memset(&rcHelpTrack, 0, sizeof(rcHelpTrack));
    memset(&rcHelpThumb, 0, sizeof(rcHelpThumb));
    memset(&rcEvPrev, 0, sizeof(rcEvPrev));
    memset(&rcPtPrev, 0, sizeof(rcPtPrev));
    ptSel = -1; ptInterp = 1; ptAddMode = false; ptCtrlHold = false; ptDrag = false; ptDragChanged = false; ptDragIdx = -1;
    ptDragOffX = ptDragOffY = 0;
    evPrevYMin = ptPrevYMin = 0.0;
    chart.NewDefault(L"未命名谱面");
    FpRecomputeAll();
    SetFpBaseline();
}

// ---------------------------------------------------------------- 小工具
double ParseD(const std::wstring& s, double def) {
    if (s.empty()) return def;
    wchar_t* end = nullptr;
    double v = wcstod(s.c_str(), &end);
    if (end == s.c_str()) return def;
    while (*end == L' ' || *end == L'\t') end++;
    if (*end != 0) return def;
    if (!(v == v)) return def;
    return v;
}

bool IsIntText(const std::wstring& s) {
    if (s.empty()) return false;
    size_t i = 0;
    if (s[0] == L'-' || s[0] == L'+') i = 1;
    if (i >= s.size()) return false;
    for (; i < s.size(); i++) if (s[i] < L'0' || s[i] > L'9') return false;
    return true;
}

static int ParseI(const std::wstring& s, int def) {
    if (!IsIntText(s)) return def;
    return (int)wcstol(s.c_str(), nullptr, 10);
}

// ============================================================================
// v16：谱面内容指纹（判断“到底有没有改动”）
//   目的：用户把值改来改去又改回原样（或撤销回导入时的状态）时，* 应自动消失；
//   并且不能每次编辑/检查都 O(n) 逐个比较整个谱面。
//   做法：双 64 位加法聚合指纹 —— 每个原子（谱面信息 / 每个 BPM / 每条判定线头 / 每个音符 / 每个事件）
//   各自算一个 128 位哈希，整张谱面的指纹 = 所有原子哈希的模 2^64 和。
//   · 判断是否改动：当前指纹 == 上次打开/保存时的基准指纹 → O(1)（128 位碰撞概率约 2^-128）。
//   · 每次编辑：只对“被改动的原子”做 减旧哈希 + 加新哈希 → O(k)，k = 本次改动的元素数。
//   · 原子哈希与元素顺序无关（加法可交换）：排序事件、重排音符等不改变内容语义的操作不会误报；
//     重复元素按个数累计（普通求和，不是 XOR，不会成对抵消）。
//   · 浮点数按分辨率量化后参与哈希（拍 1e-6、普通数值 1e-4），避免编辑器往返解析的末位误差误报。
//   · 判定线用内部 uid（不导出）区分，移动音符/加删判定线都能正确增减。
// ============================================================================
struct Fp128 {
    unsigned long long a, b;
    Fp128() : a(0), b(0) {}
    Fp128(unsigned long long x, unsigned long long y) : a(x), b(y) {}
};
static inline unsigned long long FpMix64(unsigned long long x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}
struct FpBuild {
    unsigned long long a, b;
    explicit FpBuild(unsigned long long tag) {
        a = FpMix64(tag ^ 0x6A09E667F3BCC909ULL);
        b = FpMix64(tag ^ 0xBB67AE8584CAA73BULL);
    }
    void U(unsigned long long v) {
        a = FpMix64(a ^ FpMix64(v + 0x9E3779B97F4A7C15ULL));
        b = FpMix64((b + FpMix64(v ^ 0xD1B54A32D192ED03ULL)) ^ 0x94D049BB133111EBULL);
    }
    void I(long long v) { U((unsigned long long)v); }
    void D(double v, double scale) {
        double q = v * scale;
        if (!(q == q)) q = 0.0;                       // NaN → 0
        if (q > 4.5e15) q = 4.5e15; else if (q < -4.5e15) q = -4.5e15;
        long long iv = (long long)floor(q + 0.5);
        if (iv == 0) iv = 0;                          // -0 与 0 统一
        I(iv);
    }
    void S(const std::wstring& s) {
        U((unsigned long long)s.size());
        for (size_t i = 0; i < s.size(); i++) U((unsigned long long)(unsigned int)s[i]);
    }
    Fp128 out() const { return Fp128(a, b); }
};
static const double kFpBeat = 1e6;   // 拍：1e-6 拍
static const double kFpVal  = 1e4;   // 普通浮点：1e-4

static Fp128 FpOfMeta(const Chart& c) {
    FpBuild h(0x4D455441ULL); // META
    h.S(c.name); h.S(c.charter); h.S(c.composer); h.S(c.illustrator); h.S(c.level);
    h.D(c.offset, kFpVal); h.I(c.rpeVersion);
    h.S(c.illustName); h.S(c.bgName); h.S(c.musicName);
    return h.out();
}
static Fp128 FpOfBpm(const BpmEntry& b) {
    FpBuild h(0x42504D31ULL); // BPM1
    h.D(b.bpm, kFpVal); h.D(b.beat, kFpBeat);
    return h.out();
}
static Fp128 FpOfLineHead(const Line& L) {
    FpBuild h(0x4C494E48ULL); // LINH
    h.I(L.uid);
    h.S(L.name); h.S(L.texture);
    h.D(L.anchorX, kFpVal); h.D(L.anchorY, kFpVal);
    h.I(L.father); h.I(L.isCover); h.D(L.zOrder, kFpVal); h.D(L.bpmFactor, kFpVal);
    h.I((long long)L.layers.size());
    return h.out();
}
static Fp128 FpOfNote(const Line& L, const Note& n) {
    FpBuild h(0x4E4F5445ULL); // NOTE
    h.I(L.uid);
    h.I(n.type); h.I(n.above); h.I(n.isFake);
    h.D(n.start, kFpBeat); h.D(n.end, kFpBeat);
    h.D(n.x, kFpVal); h.D(n.yOff, kFpVal); h.D(n.alpha, kFpVal);
    h.D(n.size, kFpVal); h.D(n.speed, kFpVal); h.D(n.visibleTime, kFpVal);
    return h.out();
}
static Fp128 FpOfEv(const Line& L, int ly, int tr, const Ev& ev) {
    FpBuild h(0x45564E54ULL); // EVNT
    h.I(L.uid); h.I(ly); h.I(tr);
    h.D(ev.start, kFpBeat); h.D(ev.end, kFpBeat);
    h.D(ev.s, kFpVal); h.D(ev.e, kFpVal);
    h.I(ev.easing); h.I(ev.bez ? 1 : 0);
    h.D(ev.bz[0], kFpVal); h.D(ev.bz[1], kFpVal); h.D(ev.bz[2], kFpVal); h.D(ev.bz[3], kFpVal);
    h.S(ev.expr);
    h.I(ev.curve); h.I(ev.pointInterp); h.I((long long)ev.cpts.size());
    for (size_t k = 0; k < ev.cpts.size(); k++) { h.D(ev.cpts[k].x, kFpVal); h.D(ev.cpts[k].y, kFpVal); }
    return h.out();
}
static Fp128 FpOfLineFull(const Line& L) {
    Fp128 f = FpOfLineHead(L);
    for (size_t ly = 0; ly < L.layers.size(); ly++)
        for (int tr = 0; tr < TR_COUNT; tr++) {
            const std::vector<Ev>& v = L.layers[ly].tr[tr];
            for (size_t i = 0; i < v.size(); i++) { Fp128 e = FpOfEv(L, (int)ly, tr, v[i]); f.a += e.a; f.b += e.b; }
        }
    for (size_t i = 0; i < L.notes.size(); i++) { Fp128 e = FpOfNote(L, L.notes[i]); f.a += e.a; f.b += e.b; }
    return f;
}
static Fp128 FpOfBlock(const BlockArea& a) {
    FpBuild h(0x424C4B41ULL); // BLKA
    h.D(a.x1, kFpVal); h.D(a.y1, kFpVal); h.D(a.x2, kFpVal); h.D(a.y2, kFpVal);
    h.D(a.appearTime, 1e6); h.D(a.enableTime, 1e6); h.D(a.disableTime, 1e6); h.D(a.disappearTime, 1e6);
    h.I(a.isSubtract ? 1 : 0);
    h.I((long long)a.moveEvents.size());
    for (size_t i = 0; i < a.moveEvents.size(); i++) {
        h.D(a.moveEvents[i].time, 1e6); h.D(a.moveEvents[i].x, kFpVal); h.D(a.moveEvents[i].y, kFpVal);
        h.I(a.moveEvents[i].easeX); h.I(a.moveEvents[i].easeY);
    }
    h.I((long long)a.scaleEvents.size());
    for (size_t i = 0; i < a.scaleEvents.size(); i++) {
        h.D(a.scaleEvents[i].time, 1e6); h.D(a.scaleEvents[i].ax, kFpVal); h.D(a.scaleEvents[i].ay, kFpVal);
        h.D(a.scaleEvents[i].sx, kFpVal); h.D(a.scaleEvents[i].sy, kFpVal);
        h.I(a.scaleEvents[i].easeX); h.I(a.scaleEvents[i].easeY);
    }
    h.I((long long)a.rotateEvents.size());
    for (size_t i = 0; i < a.rotateEvents.size(); i++) {
        h.D(a.rotateEvents[i].time, 1e6); h.D(a.rotateEvents[i].ax, kFpVal); h.D(a.rotateEvents[i].ay, kFpVal);
        h.D(a.rotateEvents[i].rot, kFpVal); h.I(a.rotateEvents[i].ease);
    }
    return h.out();
}
static Fp128 FpCompute(const Chart& c) {
    Fp128 f = FpOfMeta(c);
    auto add = [&](const Fp128& x) { f.a += x.a; f.b += x.b; };
    for (size_t i = 0; i < c.bpms.size(); i++) add(FpOfBpm(c.bpms[i]));
    for (size_t li = 0; li < c.lines.size(); li++) add(FpOfLineFull(c.lines[li]));
    for (size_t bi = 0; bi < c.blocks.size(); bi++) add(FpOfBlock(c.blocks[bi]));
    return f;
}
static inline void FpAdd(const Fp128& x) { g.fpA += x.a; g.fpB += x.b; }
static inline void FpSub(const Fp128& x) { g.fpA -= x.a; g.fpB -= x.b; }
static inline void FpSet(const Fp128& x) { g.fpA = x.a; g.fpB = x.b; }
static void FpRecomputeAll() { FpSet(FpCompute(g.chart)); }
void SetFpBaseline() {
    g.baseFpA = g.fpA; g.baseFpB = g.fpB;
    g.baseAudioFpA = g.audioFpA; g.baseAudioFpB = g.audioFpB;
    g.dirty = false;
}
void SyncDirtyFromFp() {
    g.dirty = (g.fpA != g.baseFpA || g.fpB != g.baseFpB ||
               g.audioFpA != g.baseAudioFpA || g.audioFpB != g.baseAudioFpB);
}
// v19：音频 PCM 双 64 位加法指纹（按样本下标 + 样本值哈希累加），编辑响度时只对改动样本 减旧 + 加新 → O(k)，
// 判断“是否改过音频 / 是否有未保存修改”仍是 O(1) 比指纹；128 位碰撞概率约 2^-128。
static Fp128 FpOfAudioHeader(const AcAudio& a) {
    FpBuild h(0x41554430ULL);   // AUD0
    h.I(a.channels); h.I(a.sampleRate); h.I(a.frameCount);
    return h.out();
}
static Fp128 FpOfAudioSample(size_t idx, int16_t v) {
    // 轻量 128 位样本哈希（全曲响度调整时要跑上千万次，避免多层 FpBuild 混合造成卡顿）
    unsigned long long x = ((unsigned long long)idx * 0x9E3779B97F4A7C15ULL)
                         ^ ((unsigned long long)(unsigned short)v * 0xBF58476D1CE4E5B9ULL)
                         ^ 0x41534D504C4D5031ULL;
    return Fp128(FpMix64(x), FpMix64(x ^ 0xD1B54A32D192ED03ULL));
}
static Fp128 FpOfAudioCompute(const AcAudio& a) {
    Fp128 f = FpOfAudioHeader(a);
    size_t n = (size_t)a.frameCount * (size_t)a.channels;
    for (size_t i = 0; i < n && a.pcm; i++) {
        Fp128 t = FpOfAudioSample(i, a.pcm[i]);
        f.a += t.a; f.b += t.b;
    }
    return f;
}
static bool AudioIsEdited() {
    return g.doc.hasAudio && (g.audioFpA != g.srcAudioFpA || g.audioFpB != g.srcAudioFpB);
}
static void ResetAudioFp() {
    g.audioFpA = g.audioFpB = 0;
    g.baseAudioFpA = g.baseAudioFpB = 0;
    g.srcAudioFpA = g.srcAudioFpB = 0;
}
static void FpMetaChanged(const Fp128& oldMeta) {
    FpSub(oldMeta); FpAdd(FpOfMeta(g.chart));
}
static Fp128 FpOfNotesOf(const Line& L, const std::vector<int>& idxs) {
    Fp128 f;
    for (size_t i = 0; i < idxs.size(); i++) {
        int ix = idxs[i];
        if (ix < 0 || ix >= (int)L.notes.size()) continue;
        Fp128 e = FpOfNote(L, L.notes[(size_t)ix]); f.a += e.a; f.b += e.b;
    }
    return f;
}

std::wstring FmtNum(double v) {
    wchar_t buf[64];
    _snwprintf(buf, 63, L"%.4f", v);
    buf[63] = 0;
    std::wstring s(buf);
    if (s.find(L'.') != std::wstring::npos) {
        while (!s.empty() && s.back() == L'0') s.pop_back();
        if (!s.empty() && s.back() == L'.') s.pop_back();
    }
    if (s == L"-0") s = L"0";
    return s;
}

static bool PtIn(const RECT& r, POINT p) {
    return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom;
}

// ---------------------------------------------------------------- 基础
void AppInit(HWND hwnd) {
    g.hwnd = hwnd;
    g.chartRev++;
    g.ccRev = 0;
    g.frame = 0;
    g.frameText = L"0";
    std::wstring base = ExeDir();
    g.lastDir = base;
}

// ---------------------------------------------------------------- 融合页面（音频分析器模块，进程内 DLL）
typedef HWND (__cdecl *AarCreateFn)(HWND, int, int);
typedef void (__cdecl *AarSetAudioFn)(const wchar_t*);
static AarSetAudioFn g_aarSetAudio = nullptr;
typedef void (__cdecl *AarSetKeyFramesFn)(const int*, const float*, const float*, int);
static AarSetKeyFramesFn g_aarSetKeyFrames = nullptr;
typedef void (__cdecl *AarSetKfStateFn)(const int*, const float*, const float*, int,
                                        int, int, int, const unsigned long long*, const float*);
static AarSetKfStateFn g_aarSetKfState = nullptr;
typedef void (__cdecl *AarSetKfDirtyFn)(int);
static AarSetKfDirtyFn g_aarSetKfDirty = nullptr;

static std::wstring FindAarModule() {
    std::wstring base = ExeDir();
    std::wstring cand = base + L"\\audio_module.dll";
    DWORD a = GetFileAttributesW(cand.c_str());
    if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) return cand;
    return std::wstring();
}

void CloseAarEmbedded() {
    if (g.aarWnd && IsWindow(g.aarWnd)) DestroyWindow(g.aarWnd);   // 触发模块 WM_DESTROY，释放内部资源
    g.aarWnd = nullptr;
    if (g.aarMod) {
        FreeLibrary(g.aarMod);
        g.aarMod = nullptr;
    }
    g.aarCreate = nullptr;
    g_aarSetKeyFrames = nullptr;
    g_aarSetKfState = nullptr;
    g_aarSetKfDirty = nullptr;
    g_aarSetAudio = nullptr;
}

void EnsureAarEmbedded() {
    RECT cr; GetClientRect(g.hwnd, &cr);
    int w = cr.right - cr.left, h = cr.bottom - cr.top;
    int statH = (g.rcStatus.top > 0 && g.rcStatus.top < h) ? (h - g.rcStatus.top) : 30;
    int ah = h - statH;
    if (ah < 120) ah = 120;
    if (g.aarWnd && IsWindow(g.aarWnd)) {
        MoveWindow(g.aarWnd, 0, 0, w, ah, TRUE);
        ShowWindow(g.aarWnd, SW_SHOW);
        return;
    }
    if (g.aarLaunchFailed) return;
    std::wstring dll = FindAarModule();
    if (dll.empty()) {
        g.aarLaunchFailed = true;
        MessageBoxW(g.hwnd, L"找不到音频分析模块 audio_module.dll。\n请确认它与 PhiraEditor.exe 位于同一目录。",
                    L"音频分析器", MB_OK | MB_ICONERROR);
        return;
    }
    HMODULE mod = LoadLibraryW(dll.c_str());
    if (!mod) {
        g.aarLaunchFailed = true;
        MessageBoxW(g.hwnd, L"加载音频分析模块 audio_module.dll 失败。", L"音频分析器", MB_OK | MB_ICONERROR);
        return;
    }
    void* fn = (void*)GetProcAddress(mod, "aar_module_create");
    if (!fn) {
        FreeLibrary(mod);
        g.aarLaunchFailed = true;
        MessageBoxW(g.hwnd, L"音频分析模块缺少入口函数 aar_module_create。", L"音频分析器", MB_OK | MB_ICONERROR);
        return;
    }
    HWND child = ((AarCreateFn)fn)(g.hwnd, w, ah);
    if (!child) {
        FreeLibrary(mod);
        g.aarLaunchFailed = true;
        MessageBoxW(g.hwnd, L"创建音频分析模块窗口失败。", L"音频分析器", MB_OK | MB_ICONERROR);
        return;
    }
    g.aarMod = mod;
    g.aarCreate = fn;
    g_aarSetAudio = (AarSetAudioFn)(void*)GetProcAddress(mod, "aar_module_set_audio");
    g_aarSetKeyFrames = (AarSetKeyFramesFn)(void*)GetProcAddress(mod, "aar_module_set_keyframes");
    g_aarSetKfState = (AarSetKfStateFn)(void*)GetProcAddress(mod, "aar_module_set_kf_state");
    g_aarSetKfDirty = (AarSetKfDirtyFn)(void*)GetProcAddress(mod, "aar_module_set_kf_dirty");
    g.aarWnd = child;
    MoveWindow(g.aarWnd, 0, 0, w, ah, TRUE);
    ShowWindow(g.aarWnd, SW_SHOW);
}


// 把 PEr 当前谱面的音乐同步给内嵌音频分析器（首次打开分析器、或 PEr 换歌后调用）
static void SyncAarAudio() {
    if (!g.aarWnd || !IsWindow(g.aarWnd) || !g_aarSetAudio) return;
    std::wstring path = g.doc.pathForLoad;
    if (path.empty()) path = g.chart.musicPath;
    if (!path.empty()) g_aarSetAudio(path.c_str());
}

// 把一份关键帧结果（含频谱基准）同步给内嵌 AAr；PEr 与 AAr 始终共用这同一份结果
static void PushKeyFrameResultToAar(const std::vector<KeyFrameInfo>& events,
                                    const std::vector<unsigned long long>& hash,
                                    const std::vector<float>& prob,
                                    int T, bool valid, bool dirty) {
    if (!g.aarWnd || !IsWindow(g.aarWnd) || !g_aarSetKfState) {
        // 兼容旧 DLL：没有新接口时退回旧接口（只同步列表显示）
        if (valid && g.aarWnd && IsWindow(g.aarWnd) && g_aarSetKeyFrames) {
            int n = (int)events.size();
            std::vector<int> fr((size_t)n); std::vector<float> db((size_t)n), jp((size_t)n);
            for (int i = 0; i < n; i++) {
                fr[(size_t)i] = events[(size_t)i].frame;
                db[(size_t)i] = events[(size_t)i].db;
                jp[(size_t)i] = events[(size_t)i].jumpDb;
            }
            g_aarSetKeyFrames(n ? &fr[0] : nullptr, n ? &db[0] : nullptr,
                              n ? &jp[0] : nullptr, n);
        }
        return;
    }
    int n = (int)events.size();
    std::vector<int> fr((size_t)n); std::vector<float> db((size_t)n), jp((size_t)n);
    for (int i = 0; i < n; i++) {
        fr[(size_t)i] = events[(size_t)i].frame;
        db[(size_t)i] = events[(size_t)i].db;
        jp[(size_t)i] = events[(size_t)i].jumpDb;
    }
    const unsigned long long* hp = (valid && T > 0 && (int)hash.size() == T) ? &hash[0] : nullptr;
    const float* pp = (valid && T > 0 && (int)prob.size() == T) ? &prob[0] : nullptr;
    g_aarSetKfState(n ? &fr[0] : nullptr, n ? &db[0] : nullptr, n ? &jp[0] : nullptr,
                    n, valid ? 1 : 0, dirty ? 1 : 0, T, hp, pp);
}

static void NotifyAarKeyFramesDirty() {
    if (g.aarWnd && IsWindow(g.aarWnd) && g_aarSetKfDirty) g_aarSetKfDirty(1);
}

// 把 PEr 当前缓存结果同步给内嵌 AAr（列表/显示共用同一份）
static void PushKeyFramesToAar() {
    if (!g.aarWnd || !IsWindow(g.aarWnd)) return;
    if (!g.kfCache.valid) {
        PushKeyFrameResultToAar(std::vector<KeyFrameInfo>(), std::vector<unsigned long long>(),
                                std::vector<float>(), 0, false, false);
        return;
    }
    PushKeyFrameResultToAar(g.kfCache.events, g.kfCache.hash, g.kfCache.prob,
                            g.kfCache.T, true, g.kfSharedDirty);
}
void SwitchWorkPage(int page) {
    if (page != 0 && page != 1) return;
    if (page == 1) {
        if (g.playing) TogglePlay();            // 切到分析器页面时停掉 PEr 试听，避免两路声音叠在一起
        EnsureAarEmbedded();
        if (!g.aarWnd) return;
        g.workPage = 1;
        SyncAarAudio();
        PushKeyFramesToAar();
        RECT cr; GetClientRect(g.hwnd, &cr);
        int w = cr.right - cr.left, h = cr.bottom - cr.top;
        int statH = (g.rcStatus.top > 0 && g.rcStatus.top < h) ? (h - g.rcStatus.top) : 30;
        int ah = h - statH;
        if (ah < 120) ah = 120;
        MoveWindow(g.aarWnd, 0, 0, w, ah, TRUE);
        ShowWindow(g.aarWnd, SW_SHOW);
        SetFocus(g.aarWnd);
    } else {
        g.workPage = 0;
        if (g.aarWnd && IsWindow(g.aarWnd)) ShowWindow(g.aarWnd, SW_HIDE);
        SetFocus(g.hwnd);
    }
    Refresh();
}
void AppDestroy() {
    StopKeyFrameJob();
    g.kfBusy = false;
    CloseNoiseWindow();
    CloseAarEmbedded();
    g.loader.Join();
    g.player.Close();
    g.hitSnd.StopAll();
    if (g.doc.hasAudio) { ac_free_audio(&g.doc.audio); g.doc.hasAudio = false; }
    BgUnload();
}

void Refresh() {
    // 每次刷新都重建布局与按钮表：按钮文字/激活态（吸附:开/关、播放/暂停、跟随、类型高亮…）实时同步
    g_litePaint = false;
    LayoutAll();
    if (g.hwnd) InvalidateRect(g.hwnd, nullptr, FALSE);
    NoiseEditorSyncIfStale();
}

void Notice(const std::wstring& s, ULONGLONG ms) {
    g.notice = s;
    g.noticeUntil = GetTickCount64() + ms;
    Refresh();
}

void UpdateTitle() {
    if (!g.hwnd) return;
    std::wstring t;
    if (!g.filePath.empty()) t += FileNameOf(g.filePath); else t += L"未保存谱面";
    if (g.dirty) t += L" *";
    t += L" — PhiraEditor";
    SetWindowTextW(g.hwnd, t.c_str());
}

void MarkChartChanged() {
    // v16：调用方负责在修改前后用 FpAdd/FpSub 增量更新指纹（O(k)）；这里只做 O(1) 的脏状态判定
    g.chartRev++;
    SyncDirtyFromFp();
    UpdateTitle();
    Refresh();
}

void EnsureCompiled() {
    if (g.ccRev != g.chartRev) {
        CompileChart(g.chart, g.cc);
        g.ccRev = g.chartRev;
    }
}

static void ReloadPreviewBg();

void PushUndo(const std::wstring& label) {
    UndoEntry e;
    e.chart = g.chart;
    e.fpA = g.fpA; e.fpB = g.fpB;
    e.label = label;
    g.undoStack.push_back(std::move(e));
    if (g.undoStack.size() > 100) g.undoStack.erase(g.undoStack.begin());
    g.redoStack.clear();
}

// 低延迟打击音：把每个非假音符换算成音频命中时间，交给播放器直接混入输出 PCM
static void BuildPreviewHits() {
    EnsureCompiled();
    std::vector<PlayerHitEvent> ev;
    for (size_t li = 0; li < g.chart.lines.size(); li++) {
        const Line& L = g.chart.lines[li];
        double factor = L.bpmFactor > 0.01 ? L.bpmFactor : 1.0;
        for (size_t k = 0; k < L.notes.size(); k++) {
            const Note& n = L.notes[k];
            if (n.isFake) continue;
            PlayerHitEvent e;
            e.srcSec = AudioOfChartSec(g.cc.tempo.Sec(n.start, factor));
            e.kind = (n.type == 3) ? HS_FLICK : ((n.type == 4) ? HS_DRAG : HS_CLICK);
            e.gain = (float)g.hitVolume;
            ev.push_back(e);
        }
    }
    g.player.SetHits(ev);
}

// v19：改响度 / 撤销重做后按当前 PCM 重新打开播放器（若原本在播放，从原位置继续）
static void RebuildPlayerForAudio() {
    if (!g.doc.hasAudio || !g.doc.audio.pcm) return;
    bool was = g.playing;
    double t = g.playTime;
    if (was) { g.player.StopBuffer(); g.playing = false; g.hitSnd.StopAll(); }
    g.player.Close();
    int st = g.doc.audio.channels;
    bool ok = g.player.Open(g.doc.audio.pcm, (size_t)g.doc.audio.frameCount * (size_t)st,
                            g.doc.audio.sampleRate, st);
    if (was && ok) {
        BuildPreviewHits();
        if (g.player.PlayFrom(t, g.playSpeed)) {
            g.playing = true; g.playTime = t; g.lastHitAudio = t;
            g.effectsSince = ChartSecOfAudio(t) - 0.001;
        }
    } else if (!was) {
        g.effectsSince = 1e18;
    }
}
// 把音频撤销条目里保存的那一段 PCM（与当时的音频指纹）还原到当前音频文档
static void RestoreAudioSegment(const UndoEntry& e) {
    if (!e.hasAudio || !g.doc.hasAudio || !g.doc.audio.pcm) return;
    size_t total = (size_t)g.doc.audio.frameCount * (size_t)g.doc.audio.channels;
    if (e.aStart > e.aEnd || e.aEnd > total || e.aSamples.size() != e.aEnd - e.aStart) return;
    if (e.aEnd > e.aStart)
        memcpy(g.doc.audio.pcm + e.aStart, &e.aSamples[0], (e.aEnd - e.aStart) * sizeof(int16_t));
    g.audioFpA = e.audioFpA; g.audioFpB = e.audioFpB;
    RebuildPlayerForAudio();
    if (e.aEnd > e.aStart && g.doc.audio.sampleRate > 0 && g.doc.audio.channels > 0) {
        double secPerSample = 1.0 / ((double)g.doc.audio.sampleRate * (double)g.doc.audio.channels);
        int f0 = (int)floor((double)e.aStart * secPerSample * 1000.0);
        int f1 = (int)ceil((double)e.aEnd * secPerSample * 1000.0) + 1;
        OnAudioPcmRangeChanged(f0, f1);
    }
}
// 撤销/重做前，把“当前状态”的音频片段也存进反向栈的那个条目里
static void CaptureAudioSegment(UndoEntry& cur, const UndoEntry& e) {
    if (!e.hasAudio || !g.doc.hasAudio || !g.doc.audio.pcm) { cur.hasAudio = false; return; }
    size_t total = (size_t)g.doc.audio.frameCount * (size_t)g.doc.audio.channels;
    size_t s0 = e.aStart, s1 = e.aEnd;
    if (s0 > s1) s0 = s1;
    if (s1 > total) s1 = total;
    cur.hasAudio = true;
    cur.aStart = s0; cur.aEnd = s1;
    cur.aSamples.assign(g.doc.audio.pcm + s0, g.doc.audio.pcm + s1);
    cur.audioFpA = g.audioFpA; cur.audioFpB = g.audioFpB;
}

void Undo() {
    if (g.activeBox) CancelBox();
    if (g.undoStack.empty()) { Notice(L"没有可撤销的操作"); return; }
    UndoEntry e = std::move(g.undoStack.back());
    g.undoStack.pop_back();
    std::wstring label = e.label.empty() ? std::wstring(L"编辑") : e.label;
    {
        UndoEntry cur;
        cur.chart = std::move(g.chart);
        cur.fpA = g.fpA; cur.fpB = g.fpB;
        cur.label = label;
        CaptureAudioSegment(cur, e);
        g.redoStack.push_back(std::move(cur));
    }
    std::wstring oldBg = g.chart.bgPath;
    g.chart = std::move(e.chart);
    g.fpA = e.fpA; g.fpB = e.fpB;
    RestoreAudioSegment(e);
    g.chartRev++;
    SyncDirtyFromFp();
    if (oldBg != g.chart.bgPath) ReloadPreviewBg();
    // 选中索引可能失效：清空
    g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1;
    UpdateTitle();
    Refresh();
    Notice(L"已撤销：" + label);
}

void Redo() {
    if (g.activeBox) CancelBox();
    if (g.redoStack.empty()) { Notice(L"没有可重做的操作"); return; }
    UndoEntry e = std::move(g.redoStack.back());
    g.redoStack.pop_back();
    std::wstring label = e.label.empty() ? std::wstring(L"编辑") : e.label;
    {
        UndoEntry cur;
        cur.chart = std::move(g.chart);
        cur.fpA = g.fpA; cur.fpB = g.fpB;
        cur.label = label;
        CaptureAudioSegment(cur, e);
        g.undoStack.push_back(std::move(cur));
        if (g.undoStack.size() > 100) g.undoStack.erase(g.undoStack.begin());
    }
    std::wstring oldBg = g.chart.bgPath;
    g.chart = std::move(e.chart);
    g.fpA = e.fpA; g.fpB = e.fpB;
    RestoreAudioSegment(e);
    g.chartRev++;
    SyncDirtyFromFp();
    if (oldBg != g.chart.bgPath) ReloadPreviewBg();
    g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1;
    UpdateTitle();
    Refresh();
    Notice(L"已重做：" + label);
}

// ---------------------------------------------------------------- 时间换算（1 帧 = 1 ms）
double AudioSecOfFrame(int f) { return (double)f * kFrameSec; }
int FrameOfAudioSec(double s) { return (int)floor(s / kFrameSec + 0.5); }
// 与 RePhiEdit Next audio-mapper.mjs / render-settings.mjs 一致：
//   音乐时间 = 谱面时间 + META.offset / 1000（offset 为负表示谱面整体比音乐晚）
double ChartSecOfAudio(double a) { return a - g.chart.offset / 1000.0; }
double AudioOfChartSec(double s) { return s + g.chart.offset / 1000.0; }

double BeatOfFrame(int f) {
    EnsureCompiled();
    return g.cc.tempo.Beat(ChartSecOfAudio(AudioSecOfFrame(f)));
}
int FrameOfBeat(double b) {
    EnsureCompiled();
    return FrameOfAudioSec(AudioOfChartSec(g.cc.tempo.Sec(b)));
}

double AudioDuration() { return g.doc.hasAudio ? g.doc.duration() : 0.0; }

double ChartEndAudio() {
    EnsureCompiled();
    double endSec = 0.0;
    for (size_t i = 0; i < g.chart.lines.size(); i++) {
        const Line& L = g.chart.lines[i];
        double f = L.bpmFactor > 0.01 ? L.bpmFactor : 1.0;
        for (size_t k = 0; k < L.layers.size(); k++) {
            for (int t = 0; t < TR_COUNT; t++) {
                for (size_t j = 0; j < L.layers[k].tr[t].size(); j++) {
                    const Ev& ev = L.layers[k].tr[t][j];
                    double e = g.cc.tempo.Sec(ev.end, f);
                    if (e > endSec) endSec = e;
                }
            }
        }
        for (size_t j = 0; j < L.notes.size(); j++) {
            double e = g.cc.tempo.Sec(L.notes[j].type == 2 ? L.notes[j].end : L.notes[j].start, f);
            if (e > endSec) endSec = e;
        }
    }
    return AudioOfChartSec(endSec);
}

// 预览结束点：有音频时 = 音频结尾；没导入音频时 = 最后一个事件或最后一个音符（Hold 取尾帧）的最大帧，
// 不加额外的尾部时间（空谱面为 0）。
double PreviewEndAudio() {
    if (g.doc.hasAudio && !g.loading) return AudioDuration();
    double ce = ChartEndAudio();
    return ce > 0.0 ? ce : 0.0;
}

// 谱面时间轴：有音频时为音频 [0, 时长]；没音频时到最后一个事件 / 音符结束为止
double TotalDuration() {
    if (g.doc.hasAudio && !g.loading) return AudioDuration();
    double ce = ChartEndAudio();
    return ce > 0.0 ? ce : 0.0;
}

int MaxFrame() {
    double d = TotalDuration();
    if (d <= 0) return 0;
    return FrameOfAudioSec(d);
}

int SnapFrame(int f, bool quarter) {
    if (!quarter) return f;
    EnsureCompiled();
    double b = BeatOfFrame(f);
    b = floor(b * 4.0 + 0.5) / 4.0;
    if (b < 0) b = 0;
    int r = FrameOfBeat(b);
    if (r < 0) r = 0;
    if (r > MaxFrame()) r = MaxFrame();
    return r;
}

void SyncFrameText() { g.frameText = WFormat(L"%d", g.frame); }

void SetFrame(int f, bool ensureVisible) {
    if (f < 0) f = 0;
    if (f > MaxFrame()) f = MaxFrame();
    bool changed = (f != g.frame);
    g.frame = f;
    SyncFrameText();
    if (ensureVisible) EnsureFrameVisible();
    if (changed && g.playing) SeekFrame(f, false);
    Refresh();
}

// ---------------------------------------------------------------- 选中
int SelNoteCount() { return g.selKind == 1 ? (int)g.selNotes.size() : 0; }

bool IsNoteSel(int idx) {
    if (g.selKind != 1 || g.selLine != g.chart.curLine) return false;
    for (size_t i = 0; i < g.selNotes.size(); i++) if (g.selNotes[i] == idx) return true;
    return false;
}

void ClearSel() {
    g.selKind = 0;
    g.selNotes.clear();
    g.selNoteIdx = -1;
    g.selEvIdx = -1;
}

void SelectNote(int idx, bool add) {
    g.selKind = 1;
    g.selLine = g.chart.curLine;
    g.selEvIdx = -1;
    if (add) {
        bool found = false;
        for (size_t i = 0; i < g.selNotes.size(); i++) {
            if (g.selNotes[i] == idx) { g.selNotes.erase(g.selNotes.begin() + i); found = true; break; }
        }
        if (!found) g.selNotes.push_back(idx);
        if (!found) g.selNoteIdx = idx;
        else if (g.selNotes.empty()) { g.selKind = 0; g.selNoteIdx = -1; return; }
        else g.selNoteIdx = g.selNotes.back();
    } else {
        g.selNotes.clear();
        g.selNotes.push_back(idx);
        g.selNoteIdx = idx;
    }
    Refresh();
}

void SelectEvent(int track, int idx) {
    g.selKind = 2;
    g.selLine = g.chart.curLine;
    g.selLayer = g.chart.curLayer;
    g.selTrack = track;
    g.selEvIdx = idx;
    g.selNotes.clear();
    g.selNoteIdx = -1;
    Refresh();
}

int MinSelNoteFrame() {
    int mn = 1 << 30;
    if (g.selKind != 1 || g.selLine < 0 || g.selLine >= (int)g.chart.lines.size()) return 0;
    const Line& L = g.chart.lines[(size_t)g.selLine];
    double factor = L.bpmFactor > 0.01 ? L.bpmFactor : 1.0;
    EnsureCompiled();
    for (size_t i = 0; i < g.selNotes.size(); i++) {
        int idx = g.selNotes[i];
        if (idx < 0 || idx >= (int)L.notes.size()) continue;
        int f = FrameOfAudioSec(AudioOfChartSec(g.cc.tempo.Sec(L.notes[(size_t)idx].start, factor)));
        if (f < mn) mn = f;
    }
    return mn == (1 << 30) ? 0 : mn;
}

static void BuildClipFromSel(std::vector<ClipNote>& out) {
    out.clear();
    if (g.selKind != 1 || g.selNotes.empty()) return;
    if (g.selLine < 0 || g.selLine >= (int)g.chart.lines.size()) return;
    const Line& L = g.chart.lines[(size_t)g.selLine];
    double factor = L.bpmFactor > 0.01 ? L.bpmFactor : 1.0;
    EnsureCompiled();
    int base = MinSelNoteFrame();
    // 按 start 帧升序复制
    std::vector<int> idxs = g.selNotes;
    std::sort(idxs.begin(), idxs.end());
    for (size_t i = 0; i < idxs.size(); i++) {
        int idx = idxs[i];
        if (idx < 0 || idx >= (int)L.notes.size()) continue;
        const Note& n = L.notes[(size_t)idx];
        ClipNote c;
        c.type = n.type; c.above = n.above; c.isFake = n.isFake;
        int f0 = FrameOfAudioSec(AudioOfChartSec(g.cc.tempo.Sec(n.start, factor)));
        int f1 = n.type == 2 ? FrameOfAudioSec(AudioOfChartSec(g.cc.tempo.Sec(n.end, factor))) : f0;
        c.offMs = f0 - base;
        c.lenMs = f1 > f0 ? f1 - f0 : 0;
        c.x = n.x; c.yOff = n.yOff; c.alpha = n.alpha; c.size = n.size; c.speed = n.speed; c.visibleTime = n.visibleTime;
        out.push_back(c);
    }
}

void CopySelection() {
    if (g.selKind != 1 || g.selNotes.empty()) { Notice(L"请先选中音符再复制"); return; }
    BuildClipFromSel(g.noteClip);
    Notice(WFormat(L"已复制 %d 个音符", (int)g.noteClip.size()), 1500);
}

static void PasteClipAtCurrentFrame() {
    if (g.noteClip.empty()) { Notice(L"剪贴板为空（先选中音符 Ctrl+C）"); return; }
    PushUndo(WFormat(L"粘贴 %d 个音符", (int)g.noteClip.size()));
    Line& L = g.chart.CurLine();
    int maxF = MaxFrame();
    if (maxF < 1) maxF = g.frame + 60000;
    std::vector<int> added;
    for (size_t i = 0; i < g.noteClip.size(); i++) {
        const ClipNote& c = g.noteClip[i];
        int f0 = g.frame + c.offMs;
        if (f0 < 0) f0 = 0;
        if (f0 > maxF) f0 = maxF;
        Note n;
        n.type = c.type; n.above = c.above; n.isFake = c.isFake;
        n.start = BeatOfFrame(f0);
        n.end = n.start;
        if (c.type == 2) {
            int f1 = f0 + (c.lenMs > 0 ? c.lenMs : 1);
            n.end = BeatOfFrame(f1);
            if (n.end <= n.start) n.end = n.start + 0.001;
        }
        n.x = c.x; n.yOff = c.yOff; n.alpha = c.alpha; n.size = c.size; n.speed = c.speed; n.visibleTime = c.visibleTime;
        n.uid = g.chart.nextUid++;
        L.notes.push_back(n);
        FpAdd(FpOfNote(L, n));
        added.push_back((int)L.notes.size() - 1);
    }
    g.selKind = 1; g.selLine = g.chart.curLine; g.selNotes = added;
    g.selNoteIdx = added.empty() ? -1 : added.back();
    g.selEvIdx = -1;
    MarkChartChanged();
    Notice(WFormat(L"已粘贴 %d 个音符到帧 %d", (int)added.size(), g.frame), 2000);
}

void PasteClipboard() { PasteClipAtCurrentFrame(); }

void CutSelection() {
    if (g.selKind != 1 || g.selNotes.empty()) { Notice(L"请先选中音符再剪切"); return; }
    BuildClipFromSel(g.noteClip);
    DeleteSelection();
    Notice(WFormat(L"已剪切 %d 个音符", (int)g.noteClip.size()), 1500);
}

void DuplicateSelection() {
    if (g.selKind == 1 && !g.selNotes.empty()) {
        std::vector<ClipNote> clip;
        BuildClipFromSel(clip);
        std::vector<ClipNote> old = g.noteClip;
        g.noteClip = clip;
        PasteClipAtCurrentFrame();
        g.noteClip = old;
        return;
    }
    if (g.selKind == 2) {
        if (g.selLine < 0 || g.selLine >= (int)g.chart.lines.size()) return;
        Line& L = g.chart.lines[(size_t)g.selLine];
        if (g.selLayer < 0 || g.selLayer >= (int)L.layers.size()) return;
        std::vector<Ev>& v = L.layers[(size_t)g.selLayer].tr[g.selTrack];
        if (g.selEvIdx < 0 || g.selEvIdx >= (int)v.size()) return;
        Ev cp = v[(size_t)g.selEvIdx];
        double shift = BeatOfFrame(g.frame) - cp.start;
        cp.start += shift; cp.end += shift;
        if (cp.start < 0) { cp.end -= cp.start; cp.start = 0; }
        PushUndo(L"克隆事件");
        v.push_back(cp);
        SortEvents(v);
        FpAdd(FpOfEv(L, g.selLayer, g.selTrack, cp));
        int idx = -1;
        for (size_t i = 0; i < v.size(); i++) {
            if (fabs(v[i].start - cp.start) < 1e-9 && fabs(v[i].end - cp.end) < 1e-9 && fabs(v[i].s - cp.s) < 1e-9 && fabs(v[i].e - cp.e) < 1e-9) { idx = (int)i; break; }
        }
        g.selEvIdx = idx;
        MarkChartChanged();
        Notice(L"已克隆事件到当前帧");
    } else {
        Notice(L"没有选中对象");
    }
}

void DeleteSelection() {
    if (g.selKind == 1) {
        if (g.selLine < 0 || g.selLine >= (int)g.chart.lines.size()) { ClearSel(); return; }
        Line& L = g.chart.lines[(size_t)g.selLine];
        std::vector<int> idxs = g.selNotes;
        if (idxs.empty() && g.selNoteIdx >= 0) idxs.push_back(g.selNoteIdx);
        std::vector<int> valid;
        for (size_t i = 0; i < idxs.size(); i++)
            if (idxs[i] >= 0 && idxs[i] < (int)L.notes.size()) valid.push_back(idxs[i]);
        if (valid.empty()) { ClearSel(); return; }
        std::sort(valid.begin(), valid.end());
        valid.erase(std::unique(valid.begin(), valid.end()), valid.end());
        PushUndo(WFormat(L"删除 %d 个音符", (int)valid.size()));
        {
            Fp128 oldSum;
            for (size_t k = 0; k < valid.size(); k++) {
                Fp128 h = FpOfNote(L, L.notes[(size_t)valid[k]]);
                oldSum.a += h.a; oldSum.b += h.b;
            }
            FpSub(oldSum);
        }
        for (int i = (int)valid.size() - 1; i >= 0; i--) L.notes.erase(L.notes.begin() + valid[i]);
        ClearSel();
        MarkChartChanged();
        Notice(WFormat(L"已删除 %d 个音符", (int)valid.size()), 1800);
    } else if (g.selKind == 2) {
        if (g.selLine < 0 || g.selLine >= (int)g.chart.lines.size()) { ClearSel(); return; }
        Line& L = g.chart.lines[(size_t)g.selLine];
        if (g.selLayer < 0 || g.selLayer >= (int)L.layers.size()) { ClearSel(); return; }
        std::vector<Ev>& v = L.layers[(size_t)g.selLayer].tr[g.selTrack];
        if (g.selEvIdx < 0 || g.selEvIdx >= (int)v.size()) { ClearSel(); return; }
        PushUndo(L"删除事件");
        {
            Ev oldEv = v[(size_t)g.selEvIdx];
            FpSub(FpOfEv(L, g.selLayer, g.selTrack, oldEv));
        }
        v.erase(v.begin() + g.selEvIdx);
        ClearSel();
        MarkChartChanged();
        Notice(L"已删除事件", 1800);
    } else {
        Notice(L"没有选中对象");
    }
}

// ---------------------------------------------------------------- 输入框（与 mp3_analyzer 同款自绘）
BoxHit* FindBoxHitById(int id) {
    for (size_t i = 0; i < g.boxHits.size(); i++) if (g.boxHits[i].id == id) return &g.boxHits[i];
    return nullptr;
}

bool HitBoxArrow(POINT pt, int* id, int* dir) {
    for (size_t i = 0; i < g.boxHits.size(); i++) {
        const BoxHit& b = g.boxHits[i];
        if (!b.arrows) continue;
        if (PtIn(b.up, pt)) { *id = b.id; *dir = 1; return true; }
        if (PtIn(b.down, pt)) { *id = b.id; *dir = -1; return true; }
    }
    return false;
}

static bool PrimaryNote(int* lineIdx, int* noteIdx) {
    if (g.selKind != 1) return false;
    int li = g.selLine, ni = g.selNoteIdx;
    if (li < 0 || li >= (int)g.chart.lines.size()) return false;
    const Line& L = g.chart.lines[(size_t)li];
    if (ni < 0 || ni >= (int)L.notes.size()) {
        if (g.selNotes.empty()) return false;
        ni = g.selNotes[0];
        if (ni < 0 || ni >= (int)L.notes.size()) return false;
    }
    *lineIdx = li; *noteIdx = ni;
    return true;
}

static bool PrimaryEvent(int* lineIdx, int* layerIdx, int* track, int* evIdx) {
    if (g.selKind != 2) return false;
    int li = g.selLine, ly = g.selLayer, tr = g.selTrack, ei = g.selEvIdx;
    if (li < 0 || li >= (int)g.chart.lines.size()) return false;
    const Line& L = g.chart.lines[(size_t)li];
    if (ly < 0 || ly >= (int)L.layers.size()) return false;
    if (tr < 0 || tr >= TR_COUNT) return false;
    const std::vector<Ev>& v = L.layers[(size_t)ly].tr[tr];
    if (ei < 0 || ei >= (int)v.size()) return false;
    *lineIdx = li; *layerIdx = ly; *track = tr; *evIdx = ei;
    return true;
}

static void NoteFrameRange(const Line& L, const Note& n, int* f0, int* f1) {
    double factor = L.bpmFactor > 0.01 ? L.bpmFactor : 1.0;
    EnsureCompiled();
    *f0 = FrameOfAudioSec(AudioOfChartSec(g.cc.tempo.Sec(n.start, factor)));
    *f1 = (*f0);
    if (n.type == 2) *f1 = FrameOfAudioSec(AudioOfChartSec(g.cc.tempo.Sec(n.end, factor)));
}

bool BoxEnabled(int id) {
    if (id <= 0) return false;
    if (id >= BX_FIELD0) {
        int fi = id - BX_FIELD0;
        return fi >= 0 && fi < (int)g.fields.size();
    }
    switch (id) {
        case BX_FRAME: case BX_FRAME_TOP: case BX_X: case BX_LEN: case BX_SPEED: return true;
        case BX_N_START: case BX_N_X: case BX_N_SIZE: case BX_N_ALPHA: case BX_N_YOFF: case BX_N_SPEED: {
            int li, ni;
            return PrimaryNote(&li, &ni);
        }
        case BX_N_END: {
            int li, ni;
            if (!PrimaryNote(&li, &ni)) return false;
            return g.chart.lines[(size_t)li].notes[(size_t)ni].type == 2;
        }
        case BX_E_START: case BX_E_END: case BX_E_S: case BX_E_E: case BX_E_EASING: {
            int li, ly, tr, ei;
            return PrimaryEvent(&li, &ly, &tr, &ei);
        }
    }
    return false;
}

std::wstring BoxGetText(int id) {
    if (id >= BX_FIELD0) {
        int fi = id - BX_FIELD0;
        if (fi >= 0 && fi < (int)g.fields.size()) return g.fields[fi].text;
        return L"";
    }
    switch (id) {
        case BX_FRAME: case BX_FRAME_TOP: return WFormat(L"%d", g.frame);
        case BX_X: return g.quickXText;
        case BX_LEN: return g.quickLenText;
        case BX_SPEED: return WFormat(L"%.2f", g.playSpeed);
    }
    int li, ni;
    if (id >= BX_N_START && id <= BX_N_SPEED && PrimaryNote(&li, &ni)) {
        const Line& L = g.chart.lines[(size_t)li];
        const Note& n = L.notes[(size_t)ni];
        int f0, f1;
        NoteFrameRange(L, n, &f0, &f1);
        switch (id) {
            case BX_N_START: return WFormat(L"%d", f0);
            case BX_N_END: return WFormat(L"%d", f1);
            case BX_N_X: return FmtNum(n.x);
            case BX_N_SIZE: return FmtNum(n.size);
            case BX_N_ALPHA: return FmtNum(n.alpha);
            case BX_N_YOFF: return FmtNum(n.yOff);
            case BX_N_SPEED: return FmtNum(n.speed);
        }
    }
    int l2, y2, t2, e2;
    if (id >= BX_E_START && id <= BX_E_EASING && PrimaryEvent(&l2, &y2, &t2, &e2)) {
        const Line& L = g.chart.lines[(size_t)l2];
        const Ev& ev = L.layers[(size_t)y2].tr[t2][(size_t)e2];
        double factor = L.bpmFactor > 0.01 ? L.bpmFactor : 1.0;
        EnsureCompiled();
        int f0 = FrameOfAudioSec(AudioOfChartSec(g.cc.tempo.Sec(ev.start, factor)));
        int f1 = FrameOfAudioSec(AudioOfChartSec(g.cc.tempo.Sec(ev.end, factor)));
        switch (id) {
            case BX_E_START: return WFormat(L"%d", f0);
            case BX_E_END: return WFormat(L"%d", f1);
            case BX_E_S: return FmtNum(ev.s);
            case BX_E_E: return FmtNum(ev.e);
            case BX_E_EASING: return ev.bez ? L"0" : WFormat(L"%d", ev.easing);
        }
    }
    return L"";
}

int BoxModeOf(int id, bool* allowMinus) {
    *allowMinus = false;
    if (id >= BX_FIELD0) {
        int fi = id - BX_FIELD0;
        if (fi >= 0 && fi < (int)g.fields.size()) { *allowMinus = g.fields[fi].allowMinus; return g.fields[fi].mode; }
        return BM_INT;
    }
    switch (id) {
        case BX_FRAME: case BX_FRAME_TOP: case BX_LEN: case BX_N_START: case BX_N_END: case BX_N_ALPHA:
        case BX_E_START: case BX_E_END: case BX_E_EASING: return BM_INT;
        case BX_X: case BX_N_X: case BX_N_YOFF: case BX_E_S: case BX_E_E:
            *allowMinus = true; return BM_DOT;
        case BX_SPEED: case BX_N_SIZE: case BX_N_SPEED: return BM_DOT;
    }
    return BM_DOT;
}

double BoxStepOf(int id) {
    if (id >= BX_FIELD0) {
        bool am;
        int mode = BoxModeOf(id, &am);
        return mode == BM_INT ? 1.0 : 0.05;
    }
    switch (id) {
        case BX_FRAME: case BX_FRAME_TOP: return 1.0;
        case BX_X: return 1.0;
        case BX_LEN: return 10.0;
        case BX_SPEED: return 0.05;
        case BX_N_START: case BX_N_END: case BX_N_X: case BX_N_YOFF: return 1.0;
        case BX_N_SIZE: return 0.05;
        case BX_N_ALPHA: return 1.0;
        case BX_N_SPEED: return 0.1;
        case BX_E_START: case BX_E_END: case BX_E_S: case BX_E_E: return 1.0;
        case BX_E_EASING: return 1.0;
    }
    return 1.0;
}

void BoxRangeOf(int id, double* lo, double* hi) {
    *lo = -1e9; *hi = 1e9;
    switch (id) {
        case BX_FRAME: case BX_FRAME_TOP: case BX_N_START: case BX_N_END: case BX_E_START: case BX_E_END:
            *lo = 0; *hi = MaxFrame() > 0 ? (double)MaxFrame() : 0; break;
        case BX_X: *lo = -5000; *hi = 5000; break;
        case BX_LEN: *lo = 1; *hi = 600000; break;
        case BX_SPEED: *lo = 0.1; *hi = 4.0; break;
        case BX_N_X: *lo = -5000; *hi = 5000; break;
        case BX_N_SIZE: *lo = 0.05; *hi = 20; break;
        case BX_N_ALPHA: *lo = 0; *hi = 255; break;
        case BX_N_YOFF: *lo = -100000; *hi = 100000; break;
        case BX_N_SPEED: *lo = 0; *hi = 100; break;
        case BX_E_S: case BX_E_E: *lo = -1000000; *hi = 1000000; break;
        case BX_E_EASING: *lo = 0; *hi = 29; break;
    }
}

static int FindEvIndex(std::vector<Ev>& v, const Ev& target) {
    for (size_t i = 0; i < v.size(); i++) {
        if (fabs(v[i].start - target.start) < 1e-9 && fabs(v[i].end - target.end) < 1e-9 &&
            fabs(v[i].s - target.s) < 1e-9 && fabs(v[i].e - target.e) < 1e-9) return (int)i;
    }
    return -1;
}

bool BoxApplyText(int id, const std::wstring& text) {
    if (id >= BX_FIELD0) {
        int fi = id - BX_FIELD0;
        if (fi >= 0 && fi < (int)g.fields.size()) { g.fields[fi].text = text; return true; }
        return false;
    }
    if (id == BX_FRAME || id == BX_FRAME_TOP) {
        int v = ParseI(text, g.frame);
        if (v == g.frame) return true;      // 未改动：不跳转、不滚动视图
        SetFrame(v, true);
        return true;
    }
    if (id == BX_X) {
        double v = ParseD(text, ParseD(g.quickXText, 0));
        v = ClampD(v, -5000, 5000);
        g.quickXText = FmtNum(v);
        Refresh();
        return true;
    }
    if (id == BX_LEN) {
        int v = ParseI(text, ParseI(g.quickLenText, 250));
        if (v < 1) v = 1;
        if (v > 600000) v = 600000;
        g.quickLenText = WFormat(L"%d", v);
        Refresh();
        return true;
    }
    if (id == BX_SPEED) {
        double v = ParseD(text, g.playSpeed);
        SetPlaySpeed(v);
        return true;
    }
    int li, ni;
    if (id >= BX_N_START && id <= BX_N_SPEED && PrimaryNote(&li, &ni)) {
        Line& L = g.chart.lines[(size_t)li];
        Note& n = L.notes[(size_t)ni];
        int f0, f1;
        NoteFrameRange(L, n, &f0, &f1);
        int maxF = MaxFrame();
        std::vector<int> touched;
        touched.push_back(ni);
        if (id == BX_N_X) {
            for (size_t k = 0; k < g.selNotes.size(); k++) {
                int ix = g.selNotes[k];
                if (ix < 0 || ix >= (int)L.notes.size()) continue;
                bool dup = false;
                for (size_t q = 0; q < touched.size(); q++) if (touched[q] == ix) { dup = true; break; }
                if (!dup) touched.push_back(ix);
            }
        }
        Fp128 oldSum;
        for (size_t q = 0; q < touched.size(); q++) {
            Fp128 h = FpOfNote(L, L.notes[(size_t)touched[q]]);
            oldSum.a += h.a; oldSum.b += h.b;
        }
        const wchar_t* nLabel = L"修改音符";
        switch (id) {
            case BX_N_START: nLabel = L"修改音符起始帧"; break;
            case BX_N_END: nLabel = L"修改 Hold 尾帧"; break;
            case BX_N_X: nLabel = L"修改音符 X 坐标"; break;
            case BX_N_SIZE: nLabel = L"修改音符大小"; break;
            case BX_N_ALPHA: nLabel = L"修改音符透明度"; break;
            case BX_N_YOFF: nLabel = L"修改音符垂直偏移"; break;
            case BX_N_SPEED: nLabel = L"修改音符速度"; break;
        }
        PushUndo(nLabel);
        if (id == BX_N_START) {
            int v = ParseI(text, f0);
            if (v < 0) v = 0;
            if (maxF > 0 && v > maxF) v = maxF;
            n.start = BeatOfFrame(v);
            if (n.type == 2) {
                if (f1 <= v) n.end = BeatOfFrame(v + 1);
            } else n.end = n.start;
            FpSub(oldSum); FpAdd(FpOfNote(L, n));
            MarkChartChanged();
            Notice(WFormat(L"音符起始帧 → %d", v), 1200);
            return true;
        }
        if (id == BX_N_END) {
            if (n.type != 2) return false;
            int v = ParseI(text, f1);
            if (v <= f0) v = f0 + 1;
            n.end = BeatOfFrame(v);
            if (n.end <= n.start) n.end = n.start + 0.001;
            FpSub(oldSum); FpAdd(FpOfNote(L, n));
            MarkChartChanged();
            Notice(WFormat(L"Hold 尾帧 → %d（长 %d 帧）", v, v - f0), 1200);
            return true;
        }
        if (id == BX_N_X) {
            double v = ParseD(text, n.x);
            if (v < -5000) v = -5000;
            if (v > 5000) v = 5000;
            n.x = floor(v + 0.5);
            for (size_t k = 0; k < g.selNotes.size(); k++) {
                int ix = g.selNotes[k];
                if (ix >= 0 && ix < (int)L.notes.size()) L.notes[(size_t)ix].x = n.x;
            }
        } else if (id == BX_N_SIZE) {
            double v = ParseD(text, n.size);
            if (v < 0.05) v = 0.05;
            if (v > 20) v = 20;
            n.size = v;
        } else if (id == BX_N_ALPHA) {
            double v = ParseD(text, n.alpha);
            if (v < 0) v = 0;
            if (v > 255) v = 255;
            n.alpha = v;
        } else if (id == BX_N_YOFF) {
            double v = ParseD(text, n.yOff);
            n.yOff = floor(v + 0.5);
        } else if (id == BX_N_SPEED) {
            double v = ParseD(text, n.speed);
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            n.speed = v;
        }
        {
            Fp128 newSum;
            for (size_t q = 0; q < touched.size(); q++) {
                Fp128 h = FpOfNote(L, L.notes[(size_t)touched[q]]);
                newSum.a += h.a; newSum.b += h.b;
            }
            FpSub(oldSum); FpAdd(newSum);
        }
        MarkChartChanged();
        return true;
    }
    int l2, y2, t2, e2;
    if (id >= BX_E_START && id <= BX_E_EASING && PrimaryEvent(&l2, &y2, &t2, &e2)) {
        Line& L = g.chart.lines[(size_t)l2];
        std::vector<Ev>& v = L.layers[(size_t)y2].tr[t2];
        Ev& ev = v[(size_t)e2];
        double factor = L.bpmFactor > 0.01 ? L.bpmFactor : 1.0;
        EnsureCompiled();
        int f0 = FrameOfAudioSec(AudioOfChartSec(g.cc.tempo.Sec(ev.start, factor)));
        int f1 = FrameOfAudioSec(AudioOfChartSec(g.cc.tempo.Sec(ev.end, factor)));
        int maxF = MaxFrame();
        Fp128 oldEvH = FpOfEv(L, y2, t2, ev);
        const wchar_t* eLabel = L"修改事件";
        switch (id) {
            case BX_E_START: eLabel = L"修改事件起始帧"; break;
            case BX_E_END: eLabel = L"修改事件结束帧"; break;
            case BX_E_S: eLabel = L"修改事件起始值"; break;
            case BX_E_E: eLabel = L"修改事件结束值"; break;
            case BX_E_EASING: eLabel = L"修改事件缓动"; break;
        }
        PushUndo(eLabel);
        Ev cp = ev;
        if (id == BX_E_START) {
            int nv = ParseI(text, f0);
            if (nv < 0) nv = 0;
            if (nv > f1) nv = f1;
            cp.start = BeatOfFrame(nv);
        } else if (id == BX_E_END) {
            int nv = ParseI(text, f1);
            if (nv < f0) nv = f0;
            cp.end = BeatOfFrame(nv);
            if (cp.end < cp.start) cp.end = cp.start;
        } else if (id == BX_E_S) {
            cp.s = ParseD(text, ev.s);
        } else if (id == BX_E_E) {
            cp.e = ParseD(text, ev.e);
        } else if (id == BX_E_EASING) {
            int nv = ParseI(text, ev.bez ? 0 : ev.easing);
            if (nv < 0) nv = 0;
            if (nv > 29) nv = 29;
            cp.curve = CM_EASE;
            if (nv == 0) { if (!cp.bez) { cp.bez = true; cp.easing = 1; cp.bz[0] = 0.5f; cp.bz[1] = 0; cp.bz[2] = 0.5f; cp.bz[3] = 1; } }
            else { cp.bez = false; cp.easing = nv; }
        }
        ev = cp;
        SortEvents(v);
        FpSub(oldEvH); FpAdd(FpOfEv(L, y2, t2, cp));
        int idx = FindEvIndex(v, cp);
        if (idx >= 0) g.selEvIdx = idx;
        (void)maxF;
        MarkChartChanged();
        return true;
    }
    return false;
}

void BeginBoxEdit(int id, int clickX, bool selectAll) {
    if (!BoxEnabled(id)) { g.activeBox = 0; return; }
    if (g.activeBox && g.activeBox != id) CommitBox();
    EditBox& e = g.boxEd[id];
    std::wstring txt = BoxGetText(id);
    int pos = (int)txt.size();
    if (!selectAll && clickX >= 0 && g.hwnd) pos = UiCursorPosInBox(id, clickX);
    BoxBegin(e, txt, pos, selectAll);
    g.activeBox = id;
    if (id >= BX_FIELD0) g.focusField = id - BX_FIELD0;
    Refresh();
}

void CommitBox() {
    if (!g.activeBox) return;
    int id = g.activeBox;
    g.activeBox = 0;
    EditBox& e = g.boxEd[id];
    std::wstring t = e.buf;
    BoxEnd(e);
    if (id >= BX_FIELD0) {
        int fi = id - BX_FIELD0;
        if (fi >= 0 && fi < (int)g.fields.size()) g.fields[fi].text = t;
        if ((g.modal == M_EVENT_ADD || g.modal == M_EVENT_EDIT) && fi == 5) {
            UpdateEvFieldVisibility();
            LayoutModal();
        }
        if (g.modal == M_EVPOINTS && fi >= 0 && fi < 2) {
            SyncPtFieldsToDraft();
            Refresh();
        }
    } else if (t != BoxGetText(id)) {
        BoxApplyText(id, t);                // 内容没改就不应用（不跳帧、不滚动、不产生撤销步）
    }
    Refresh();
}

void CancelBox() {
    if (!g.activeBox) return;
    int id = g.activeBox;
    g.activeBox = 0;
    BoxEnd(g.boxEd[id]);
    Refresh();
}

void StepBox(int id, int dir) {
    if (!BoxEnabled(id)) return;
    bool am = false;
    int mode = BoxModeOf(id, &am);
    std::wstring cur = (g.activeBox == id) ? g.boxEd[id].buf : BoxGetText(id);
    double v = ParseD(cur, 0.0);
    double step = BoxStepOf(id);
    v += dir * step;
    double lo, hi;
    BoxRangeOf(id, &lo, &hi);
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    std::wstring t;
    if (mode == BM_INT) {
        v = floor(v + 0.5);
        if (v < lo) v = lo;
        if (v > hi) v = hi;
        t = WFormat(L"%d", (int)v);
    } else {
        v = floor(v * 1000.0 + 0.5) / 1000.0;
        t = FmtNum(v);
    }
    if (g.activeBox == id) {
        int keep = id;
        g.activeBox = 0;
        BoxEnd(g.boxEd[keep]);
    }
    if (id >= BX_FIELD0) {
        int fi = id - BX_FIELD0;
        if (fi >= 0 && fi < (int)g.fields.size()) g.fields[fi].text = t;
        if (g.modal == M_EVPOINTS) SyncPtFieldsToDraft();   // 箭头微调 X/Y 也立刻更新点并进入撤销栈
    } else {
        BoxApplyText(id, t);
    }
    Refresh();
}

// Tab：提交当前框并跳到下一个可编辑输入框（全选内容，直接键入即替换，与 mp3_analyzer 一致）
void FocusNextBox(int id, int dir) {
    static const int order[] = {
        BX_FRAME_TOP, BX_FRAME, BX_X, BX_LEN, BX_SPEED,
        BX_N_START, BX_N_END, BX_N_X, BX_N_SIZE, BX_N_ALPHA, BX_N_YOFF, BX_N_SPEED,
        BX_E_START, BX_E_END, BX_E_S, BX_E_E, BX_E_EASING
    };
    const int n = (int)(sizeof(order) / sizeof(order[0]));
    std::vector<int> avail;
    for (int i = 0; i < n; i++) if (BoxEnabled(order[i])) avail.push_back(order[i]);
    if (avail.empty()) return;
    if (g.activeBox) CommitBox();
    int cur = -1;
    for (int i = 0; i < (int)avail.size(); i++) if (avail[(size_t)i] == id) cur = i;
    int nx;
    if (cur < 0) nx = (dir >= 0) ? 0 : (int)avail.size() - 1;
    else nx = ((cur + dir) % (int)avail.size() + (int)avail.size()) % (int)avail.size();
    BeginBoxEdit(avail[(size_t)nx], -1, true);
}

// 不可编辑（例如未选中音符/事件）的输入框被点击时给出提示，而不是毫无反应
static void BoxDisabledHint(int id) {
    if (id >= BX_FIELD0) return;
    if (id >= BX_N_START && id <= BX_N_SPEED) {
        if (id == BX_N_END) Notice(L"请先选中一个音符（尾帧只对 Hold 有效）", 2200);
        else Notice(L"请先选中音符后再编辑该属性", 2200);
    } else if (id >= BX_E_START && id <= BX_E_EASING) {
        Notice(L"请先选中事件后再编辑该属性", 2200);
    }
}

bool BoxArrowClick(int id, int dir) {
    if (!BoxEnabled(id)) return false;
    StepBox(id, dir);
    return true;
}

// ---------------------------------------------------------------- 播放
void StopPlayback() {
    if (g.playing) {
        g.player.StopBuffer();
        g.playing = false;
        g.hitSnd.StopAll();
        Refresh();
    }
    g.effectsSince = 1e18;   // 暂停后清空命中特效（与 RPE Next 一致）
}

void TogglePlay() {
    if (g.loading) return;
    if (g.playing) { StopPlayback(); return; }
    double dur = PreviewEndAudio();
    double t = AudioSecOfFrame(g.frame);
    if (t >= dur - 0.02) { t = 0; g.frame = 0; SyncFrameText(); }
    g.playTime = t;
    g.lastHitAudio = t;
    g.effectsSince = ChartSecOfAudio(t) - 0.001;
    if (g.doc.hasAudio) {
        BuildPreviewHits();
        if (g.player.PlayFrom(t, g.playSpeed)) {
            g.playing = true;
            Refresh();
        } else {
            Notice(L"播放失败：无法打开音频输出设备", 4000);
        }
    } else {
        g.silentStartPos = t;
        g.silentStartTick = GetTickCount64();
        g.playing = true;
        Notice(L"静音预览：播放到最后一个事件或音符（取最大帧）为止", 2600);
        Refresh();
    }
}

void SeekFrame(int f, bool keepPlaying) {
    if (f < 0) f = 0;
    if (f > MaxFrame()) f = MaxFrame();
    g.frame = f;
    SyncFrameText();
    g.lastHitAudio = AudioSecOfFrame(f);
    if (keepPlaying && g.playing) {
        double t = AudioSecOfFrame(f), dur = PreviewEndAudio();
        if (t >= dur - 0.02) StopPlayback();
        else {
            if (g.doc.hasAudio) { BuildPreviewHits(); g.player.PlayFrom(t, g.playSpeed); }
            else { g.silentStartPos = t; g.silentStartTick = GetTickCount64(); }
            g.playTime = t;
            g.effectsSince = ChartSecOfAudio(t) - 0.001;
        }
    } else {
        g.effectsSince = 1e18;
    }
    Refresh();
}

void SetPlaySpeed(double s) {
    if (s < 0.1) s = 0.1;
    if (s > 4.0) s = 4.0;
    s = floor(s * 100.0 + 0.5) / 100.0;
    if (s == g.playSpeed) { g.speedText = WFormat(L"%.2f", g.playSpeed); return; }
    g.playSpeed = s;
    g.speedText = WFormat(L"%.2f", g.playSpeed);
    if (g.playing) {
        if (g.doc.hasAudio) { BuildPreviewHits(); g.player.PlayFrom(g.playTime, g.playSpeed); g.lastHitAudio = g.playTime; g.effectsSince = ChartSecOfAudio(g.playTime) - 0.001; }
        else { g.silentStartPos = g.playTime; g.silentStartTick = GetTickCount64(); }
    }
    Notice(WFormat(L"播放倍速 %.2f×", g.playSpeed), 1200);
    Refresh();
}

// ---------------------------------------------------------------- 对话框封装
static bool DlgOpen(HWND hwnd, std::wstring& out, const wchar_t* filter) {
    wchar_t buf[4096];
    buf[0] = 0;
    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = 4096;
    ofn.lpstrInitialDir = g.lastDir.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return false;
    out = buf;
    g.lastDir = DirOf(out);
    return true;
}

static bool DlgSave(HWND hwnd, std::wstring& out, const wchar_t* filter, const wchar_t* defExt) {
    // v15：lpstrFile 只放“文件名”，目录用 lpstrInitialDir 指定（直接传完整路径时部分系统对话框会忽略目录、退回上次访问目录）
    wchar_t buf[4096];
    std::wstring initName = FileNameOf(out);
    std::wstring initDir = DirOf(out);
    for (size_t i = 0; i < initName.size() && i < 4000; i++) buf[i] = initName[i];
    buf[initName.size() < 4000 ? initName.size() : 4000] = 0;
    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = 4096;
    ofn.lpstrInitialDir = initDir.c_str();
    ofn.lpstrDefExt = defExt;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn)) return false;
    std::wstring got = buf;
    // 若对话框只返回了文件名（没有目录），补回初始目录
    if (got.find(L'\\') == std::wstring::npos && got.find(L'/') == std::wstring::npos && (got.size() < 2 || got[1] != L':'))
        got = initDir + L"\\" + got;
    out = got;
    g.lastDir = DirOf(out);
    return true;
}

static const wchar_t* kChartFilter = L"谱面 / 谱面包 (*.pez;*.zip;*.json)\0*.pez;*.zip;*.json\0所有文件 (*.*)\0*.*\0";
static const wchar_t* kAudioFilter = L"音频文件 (*.mp3;*.wav;*.m4a;*.flac;*.ogg;*.aac)\0*.mp3;*.wav;*.m4a;*.flac;*.ogg;*.aac\0所有文件 (*.*)\0*.*\0";
static const wchar_t* kImgFilter = L"图片 (*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp\0所有文件 (*.*)\0*.*\0";
static const wchar_t* kDefaultPictureName = L"default_picture.png";

static std::wstring FullPathOf(const std::wstring& p) {
    wchar_t buf[1024];
    DWORD n = GetFullPathNameW(p.c_str(), 1024, buf, nullptr);
    if (n > 0 && n < 1024) return std::wstring(buf, n);
    return p;
}

// v18：程序目录里的 default_picture.png（对外：exe 同级；对内开发运行时：对内目录 = exe 上一级）
static std::wstring DefaultPicturePath() {
    std::wstring d = ExeDir();
    std::wstring c1 = d + L"\\" + kDefaultPictureName;
    if (GetFileAttributesW(c1.c_str()) != INVALID_FILE_ATTRIBUTES) return FullPathOf(c1);
    std::wstring c2 = d + L"\\..\\" + kDefaultPictureName;
    if (GetFileAttributesW(c2.c_str()) != INVALID_FILE_ATTRIBUTES) return FullPathOf(c2);
    return L"";
}

static bool ReadDefaultPicture(std::vector<u8>& out) {
    std::wstring p = DefaultPicturePath();
    if (!p.empty() && ReadFileBytes(p, out) && !out.empty()) return true;
    out = zip::Make1x1BlackPng();   // 文件缺失兜底：仍是标准 1×1 纯黑 PNG
    return !out.empty();
}

// 把预览背景（游玩背景）重新加载为当前 g.chart 设定的图；未设置时用 default_picture.png
static void ReloadPreviewBg() {
    BgUnload();
    if (!g.chart.bgPath.empty() && BgLoad(g.chart.bgPath)) return;
    std::wstring dp = DefaultPicturePath();
    if (!dp.empty()) BgLoad(dp);
}

// 谱面信息对话框里临时预览选中的游玩背景（取消时由 ReloadPreviewBg 还原）
static void PreviewBgFromPath(const std::wstring& path) {
    BgUnload();
    if (!path.empty() && BgLoad(path)) return;
    std::wstring dp = DefaultPicturePath();
    if (!dp.empty()) BgLoad(dp);
}

// ---------------------------------------------------------------- 文件命令
static void ClearKeyFrameState() {
    StopKeyFrameJob();
    g.kfBusy = false;
    g.kfProgress = 0.0f;
    g.kfWantedList = false;
    g.kfCache.Clear();
    g.keyFrames.clear();
    g.kfSharedDirty = false;
    g.kfPErAudioDirty = false;
    PushKeyFramesToAar();
    g.kfDirtyF0 = g.kfDirtyF1 = -1;
}
static bool StartAudioLoad(const std::wstring& path) {
    g.loader.Join();
    g.player.Close();
    g.hitSnd.StopAll();
    if (g.doc.hasAudio) { ac_free_audio(&g.doc.audio); g.doc.hasAudio = false; }
    ClearKeyFrameState();   // 换了音频：关键帧需要重新分析
    g.doc.fileName.clear(); g.doc.pathForLoad.clear();
    ResetAudioFp();
    g.loading = true;
    g.loadProgress = 0;
    if (!g.loader.Start(g.hwnd, path, &g.doc)) {
        g.loading = false;
        Notice(L"无法启动音频加载线程", 4000);
        return false;
    }
    Fp128 oldMeta = FpOfMeta(g.chart);
    g.chart.musicPath = path;
    g.chart.musicName = FileNameOf(path);
    FpMetaChanged(oldMeta);
    if (!g.filePath.empty()) { SyncDirtyFromFp(); UpdateTitle(); }
    Refresh();
    return true;
}

// v17：替换当前谱面（新建 / 打开）前的未保存检查。返回 false 表示用户取消，调用方应中止操作。
bool ConfirmDiscardOrSave() {
    if (g.activeBox) CommitBox();
    SyncDirtyFromFp();
    if (!g.dirty) return true;
    int r = MessageBoxW(g.hwnd, L"当前谱面有未保存的修改，是否保存？", L"PhiraEditor", MB_YESNOCANCEL | MB_ICONQUESTION);
    if (r == IDCANCEL) return false;
    if (r == IDYES) {
        CmdSave();               // 未命名会弹 PEZ 另存框
        return !g.dirty;         // 保存对话框里取消或保存失败 → 中止
    }
    return true;                 // IDNO：放弃修改
}

void CmdNewChart() {
    if (!ConfirmDiscardOrSave()) return;
    StopPlayback();
    g.loader.Join();
    g.player.Close();
    g.hitSnd.StopAll();
    if (g.doc.hasAudio) { ac_free_audio(&g.doc.audio); g.doc.hasAudio = false; }
    ClearKeyFrameState();
    g.doc.fileName.clear(); g.doc.pathForLoad.clear();
    ResetAudioFp();
    BgUnload();
    g.chart.NewDefault(L"未命名谱面");
    g.chart.musicPath.clear(); g.chart.musicName.clear();
    g.chart.illustPath.clear(); g.chart.illustName = kDefaultPictureName;
    g.chart.bgPath.clear(); g.chart.bgName = kDefaultPictureName;
    ReloadPreviewBg();
    g.undoStack.clear(); g.redoStack.clear();
    g.filePath.clear(); g.fileName.clear();
    FpRecomputeAll();
    SetFpBaseline();
    g.frame = 0; g.viewStart = 0; g.pxPerSec = 100;
    g.modal = M_NONE; g.activeBox = 0;
    g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1;
    SyncFrameText();
    g.chartRev++; g.ccRev = 0;
    UpdateTitle();
    Refresh();
    Notice(L"已新建谱面：请导入音频（谱面时间轴 = 音频 0 ~ 结尾）");
}

void CmdOpenFile() {
    if (g.activeBox) CommitBox();
    std::wstring path;
    if (!DlgOpen(g.hwnd, path, kChartFilter)) return;
    OpenAnyPath(path);
}

void CmdImportAudio() {
    if (g.activeBox) CommitBox();
    std::wstring path;
    if (!DlgOpen(g.hwnd, path, kAudioFilter)) return;
    if (StartAudioLoad(path)) Notice(L"正在加载音频…", 8000);
}

// v18：旧的独立“曲绘”按钮已删除，封面（illustration）与游玩背景（background）统一在“谱面信息”里选择。
// 这两个函数供对话框按钮调用（暂存到 g.metaCover* / g.metaBg*，点“确定”才写入谱面）。
static void MetaChooseImage(bool isCover) {
    std::wstring path;
    if (!DlgOpen(g.hwnd, path, kImgFilter)) return;
    std::vector<u8> chk;
    if (!ReadFileBytes(path, chk) || chk.empty()) { Notice(L"无法读取该图片", 3000); return; }
    if (isCover) {
        g.metaCoverPath = path;
        g.metaCoverName = FileNameOf(path);
    } else {
        if (!BgLoad(path)) { Notice(L"无法解码该图片，换一张试试", 3000); return; }
        g.metaBgPath = path;
        g.metaBgName = FileNameOf(path);
    }
    Refresh();
}

static void MetaResetImage(bool isCover) {
    std::wstring dp = DefaultPicturePath();
    if (isCover) {
        g.metaCoverPath = dp;
        g.metaCoverName = kDefaultPictureName;
    } else {
        g.metaBgPath = dp;
        g.metaBgName = kDefaultPictureName;
        PreviewBgFromPath(dp);
    }
    Refresh();
}

std::string JsonTextOfChart() {
    Json j = ChartToJson(g.chart, g.fitTolPct);
    return WriteJson(j, true);
}

// v19：改变某帧 / 某段 / 全曲响度（按 dB 线性增益，16 位 PCM 饱和截断到 [-32768, 32767]）
static int16_t ScaleSampleByGain(int16_t s, double gain) {
    if (s == 0 || gain == 0.0) return 0;
    double v = (double)s * gain;
    if (!(v == v)) return s > 0 ? 32767 : -32768;   // 极端增益导致 NaN 时按正负号饱和
    if (v > 32767.0) v = 32767.0;
    else if (v < -32768.0) v = -32768.0;
    long long r = (long long)floor(v + 0.5);
    if (r > 32767) r = 32767;
    if (r < -32768) r = -32768;
    return (int16_t)r;
}
// 把闭区间帧号 [f0, f1] 映射成 PCM 交错样本下标区间 [s0, s1)（1 帧 = 1 ms；全曲会 clamp 到音频末尾）
static bool SampleRangeForFrames(int f0, int f1, size_t* s0, size_t* s1) {
    if (!g.doc.hasAudio || !g.doc.audio.pcm || g.doc.audio.sampleRate <= 0 ||
        g.doc.audio.channels <= 0 || g.doc.audio.frameCount <= 0) return false;
    if (f0 < 0) f0 = 0;
    if (f1 < f0) f1 = f0;
    double sr = (double)g.doc.audio.sampleRate, ch = (double)g.doc.audio.channels;
    long long a = (long long)floor((double)f0 * sr / 1000.0 + 0.5);
    long long b = (long long)floor(((double)f1 + 1.0) * sr / 1000.0 + 0.5);
    long long lo = a * (long long)ch, hi = b * (long long)ch;
    long long total = (long long)g.doc.audio.frameCount * (long long)g.doc.audio.channels;
    if (lo < 0) lo = 0;
    if (hi > total) hi = total;
    if (lo >= hi) return false;
    *s0 = (size_t)lo; *s1 = (size_t)hi;
    return true;
}
// 先压入带音频片段的撤销条目（chart 与谱面指纹不变，只额外保存这段 PCM 旧值），再应用增益
static bool ApplyLoudnessDelta(int f0, int f1, double db, const std::wstring& label) {
    if (!g.doc.hasAudio || !g.doc.audio.pcm || g.loading) { Notice(L"请先导入音频"); return false; }
    if (!std::isfinite(db)) { Notice(L"响度变化不是有效数字"); return false; }
    if (fabs(db) < 1e-9) { Notice(L"响度变化为 0 dB，没有修改"); return false; }
    size_t s0 = 0, s1 = 0;
    if (!SampleRangeForFrames(f0, f1, &s0, &s1)) { Notice(L"帧范围不在音频内，没有修改"); return false; }
    double gain = pow(10.0, db / 20.0);   // 不限制 dB 范围；超出 16 位 PCM 的样本饱和截断
    int16_t* pcm = g.doc.audio.pcm;
    g.busy = true;
    g.busyText = L"正在调整音频响度… 0%";
    if (g.hwnd) UpdateWindow(g.hwnd);
    bool changed = false;
    for (size_t i = s0; i < s1; i++) {
        if (ScaleSampleByGain(pcm[i], gain) != pcm[i]) { changed = true; break; }
    }
    if (!changed) { g.busy = false; Notice(L"该范围内的样本没有变化（0 dB、全为静音或已到 16 位削波上限）", 3200); return false; }
    UndoEntry e;
    e.chart = g.chart;
    e.fpA = g.fpA; e.fpB = g.fpB;
    e.label = label;
    e.hasAudio = true;
    e.aStart = s0; e.aEnd = s1;
    e.aSamples.assign(pcm + s0, pcm + s1);
    e.audioFpA = g.audioFpA; e.audioFpB = g.audioFpB;
    g.undoStack.push_back(std::move(e));
    if (g.undoStack.size() > 100) g.undoStack.erase(g.undoStack.begin());
    g.redoStack.clear();
    size_t total = (s1 > s0) ? (s1 - s0) : 1;
    size_t nextReport = 0;
    for (size_t i = s0; i < s1; i++) {
        int16_t old = pcm[i];
        int16_t nv = ScaleSampleByGain(old, gain);
        if (nv == old) continue;
        Fp128 h0 = FpOfAudioSample(i, old), h1 = FpOfAudioSample(i, nv);
        g.audioFpA += h1.a - h0.a; g.audioFpB += h1.b - h0.b;
        pcm[i] = nv;
        if ((i - s0) >= nextReport) {
            int pct = (int)((i - s0) * 100 / total);
            g.busyText = WFormat(L"正在调整音频响度… %d%%", pct);
            if (g.hwnd) UpdateWindow(g.hwnd);
            nextReport = (i - s0) + 400000;
        }
    }
    g.busy = false;
    RebuildPlayerForAudio();
    SyncDirtyFromFp();
    UpdateTitle();
    OnAudioPcmRangeChanged(f0, f1);   // 关键帧缓存只重算受影响的窗口（在后台进行）
    Refresh();
    return true;
}
void CmdOpenLoudDialog() {
    if (g.activeBox) CommitBox();
    if (!g.doc.hasAudio || g.loading) { Notice(L"请先导入音频，再调整响度"); return; }
    OpenModal(M_LOUD, L"改变响度（按帧 / 某段 / 全曲）");
}
void CmdOpenHitVolumeDialog() {
    if (g.activeBox) CommitBox();
    OpenModal(M_HITVOL, L"预览打击音效音量");
}

// v18：把当前谱面打包成 PEZ 写入 out（chart.json + info.yml + 音乐 + 封面 illustration + 游玩背景 background）
static bool AddPezEntry(std::vector<zip::Entry>& entries, const std::wstring& wname, const std::vector<u8>& data) {
    std::string name = U8FromW(FileNameOf(wname).empty() ? wname : FileNameOf(wname));
    for (size_t i = 0; i < entries.size(); i++)
        if (entries[i].name == name) return true;   // 同名条目只打包一次（例如封面与背景都用 default_picture.png）
    zip::Entry e;
    e.name = name;
    e.data = data;
    entries.push_back(e);
    return true;
}

// v19：当前内存 PCM 编码成标准 16 位 WAV（小端 44 字节 RIFF 头）；响度改过时导出 PEZ / 存 JSON 用
static void PutU32LE(std::vector<u8>& v, unsigned int x) {
    v.push_back((u8)(x & 0xFF)); v.push_back((u8)((x >> 8) & 0xFF));
    v.push_back((u8)((x >> 16) & 0xFF)); v.push_back((u8)((x >> 24) & 0xFF));
}
static void PutU16LE(std::vector<u8>& v, unsigned short x) {
    v.push_back((u8)(x & 0xFF)); v.push_back((u8)((x >> 8) & 0xFF));
}
static bool EncodeWav16(const AcAudio& a, std::vector<u8>& out) {
    if (!a.pcm || a.sampleRate <= 0 || a.channels <= 0 || a.frameCount <= 0) return false;
    unsigned long long dataBytes64 = (unsigned long long)a.frameCount * (unsigned long long)a.channels * 2ULL;
    if (dataBytes64 > 0xFFFFFFD0ULL) return false;
    unsigned int dataBytes = (unsigned int)dataBytes64;
    unsigned int sr = (unsigned int)a.sampleRate;
    unsigned short ch = (unsigned short)a.channels;
    out.clear();
    out.reserve(44 + (size_t)dataBytes);
    out.insert(out.end(), { 'R', 'I', 'F', 'F' });
    PutU32LE(out, 36U + dataBytes);
    out.insert(out.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
    PutU32LE(out, 16);
    PutU16LE(out, 1);                    // PCM
    PutU16LE(out, ch);
    PutU32LE(out, sr);
    PutU32LE(out, sr * (unsigned int)ch * 2U);
    PutU16LE(out, (unsigned short)(ch * 2));
    PutU16LE(out, 16);
    out.insert(out.end(), { 'd', 'a', 't', 'a' });
    PutU32LE(out, dataBytes);
    const u8* p = (const u8*)a.pcm;
    out.insert(out.end(), p, p + (size_t)dataBytes);
    return true;
}
static std::wstring EditedWavNameForPez(const std::wstring& origName) {
    std::wstring fn = FileNameOf(origName);
    if (fn.empty()) fn = L"music";
    if (ExtLower(fn) == L".wav") return fn;
    size_t p = fn.find_last_of(L'.');
    if (p != std::wstring::npos && p > 0) fn = fn.substr(0, p);
    return fn + L".wav";
}

static bool WritePezFile(const std::wstring& out, int* fileCount) {
    std::vector<zip::Entry> entries;
    bool edited = AudioIsEdited();
    std::wstring srcMusicName = g.chart.musicName.empty() ? FileNameOf(g.chart.musicPath) : g.chart.musicName;
    std::wstring packMusicName = edited ? EditedWavNameForPez(srcMusicName) : srcMusicName;
    {
        zip::Entry e;
        e.name = "chart.json";
        std::string txt = JsonTextOfChart();
        e.data.assign(txt.begin(), txt.end());
        entries.push_back(e);
    }
    {
        zip::Entry e;
        e.name = "info.yml";
        Chart infoChart = g.chart;
        if (edited) infoChart.musicName = packMusicName;
        std::string txt = U8FromW(WriteInfoYml(infoChart));
        e.data.assign(txt.begin(), txt.end());
        entries.push_back(e);
    }
    if (edited) {
        std::vector<u8> wav;
        if (!EncodeWav16(g.doc.audio, wav) || wav.empty()) { Notice(L"音频太长，无法导出为 WAV", 5000); return false; }
        zip::Entry e;
        e.name = U8FromW(packMusicName);
        e.data.swap(wav);
        entries.push_back(e);
    } else if (!g.chart.musicPath.empty()) {
        std::vector<u8> bytes;
        if (ReadFileBytes(g.chart.musicPath, bytes) && !bytes.empty()) {
            zip::Entry e;
            e.name = U8FromW(g.chart.musicName.empty() ? FileNameOf(g.chart.musicPath) : g.chart.musicName);
            e.data.swap(bytes);
            entries.push_back(e);
        }
    }
    // 封面 illustration 与 游玩背景 background：有自定义图用自定义图；否则统一打包 1×1 纯黑 default_picture.png
    std::vector<u8> defBytes;
    ReadDefaultPicture(defBytes);
    {
        std::vector<u8> coverBytes;
        std::wstring coverName = g.chart.illustName.empty() ? std::wstring(kDefaultPictureName) : FileNameOf(g.chart.illustName);
        if (coverName.empty()) coverName = kDefaultPictureName;
        if (g.chart.illustPath.empty() || !ReadFileBytes(g.chart.illustPath, coverBytes) || coverBytes.empty())
            coverBytes = defBytes;
        AddPezEntry(entries, coverName, coverBytes);
    }
    {
        std::vector<u8> bgBytes;
        std::wstring bgName = g.chart.bgName.empty() ? std::wstring(kDefaultPictureName) : FileNameOf(g.chart.bgName);
        if (bgName.empty()) bgName = kDefaultPictureName;
        if (g.chart.bgPath.empty() || !ReadFileBytes(g.chart.bgPath, bgBytes) || bgBytes.empty())
            bgBytes = defBytes;
        AddPezEntry(entries, bgName, bgBytes);
    }
    if (fileCount) *fileCount = (int)entries.size();
    return zip::WriteZipFile(out, entries);
}
static std::wstring DefaultSaveDir() {
    if (!g.filePath.empty()) return DirOf(g.filePath);
    return g.lastDir;
}
static std::wstring DefaultSaveBase() {
    if (!g.filePath.empty()) {
        std::wstring fn = FileNameOf(g.filePath);
        size_t p = fn.find_last_of(L'.');
        if (p != std::wstring::npos && p > 0) return fn.substr(0, p);
        if (!fn.empty()) return fn;
    }
    return g.chart.name.empty() ? std::wstring(L"chart") : g.chart.name;
}

// v19：写 JSON 谱面。若音频改过响度，JSON 本身装不下音频，就在同目录写一个 <JSON名>_edited.wav 侧车文件，
// 并把谱面的 music 指向它（下次打开同目录 JSON 时会自动加载）；随后把这份 WAV 记为新的音频源。
static bool SaveJsonTo(const std::wstring& out, bool adoptAudioSource = true) {
    if (g.activeBox) CommitBox();
    bool sidecar = false;
    std::wstring oldMusicName = g.chart.musicName, oldMusicPath = g.chart.musicPath;
    std::wstring oldDocPath = g.doc.pathForLoad, oldDocName = g.doc.fileName;
    unsigned long long oldSrcA = g.srcAudioFpA, oldSrcB = g.srcAudioFpB;
    Fp128 oldMeta = FpOfMeta(g.chart);
    if (AudioIsEdited()) {
        std::wstring base = FileNameOf(out);
        size_t p = base.find_last_of(L'.');
        if (p != std::wstring::npos && p > 0) base = base.substr(0, p);
        if (base.empty()) base = L"chart";
        std::wstring wavName = base + L"_edited.wav";
        std::wstring wavPath = DirOf(out) + L"\\" + wavName;
        if ((!g.chart.musicPath.empty() && _wcsicmp(wavPath.c_str(), g.chart.musicPath.c_str()) == 0) ||
            _wcsicmp(wavPath.c_str(), out.c_str()) == 0) {
            wavName = base + L"_edited_1.wav";
            wavPath = DirOf(out) + L"\\" + wavName;
        }
        std::vector<u8> wav;
        if (!EncodeWav16(g.doc.audio, wav) || wav.empty()) { Notice(L"音频太长，无法保存为 WAV", 5000); return false; }
        if (!WriteFileBytes(wavPath, &wav[0], wav.size())) { Notice(L"保存侧车音频失败：" + wavPath, 5000); return false; }
        sidecar = true;
        g.chart.musicName = wavName;
        g.chart.musicPath = wavPath;
        if (adoptAudioSource) {
            FpMetaChanged(oldMeta);
            g.srcAudioFpA = g.audioFpA; g.srcAudioFpB = g.audioFpB;
            g.doc.pathForLoad = wavPath; g.doc.fileName = wavName;
        }
    }
    std::string txt = JsonTextOfChart();
    if (sidecar && !adoptAudioSource) {
        // 另存为：只把音乐路径写进导出的 JSON，当前打开的项目保持原状（包括音频修改状态）
        g.chart.musicName = oldMusicName;
        g.chart.musicPath = oldMusicPath;
        g.doc.pathForLoad = oldDocPath;
        g.doc.fileName = oldDocName;
        g.srcAudioFpA = oldSrcA; g.srcAudioFpB = oldSrcB;
    }
    if (!WriteFileBytes(out, txt.data(), txt.size())) { Notice(L"保存失败：" + out, 5000); return false; }
    return true;
}
static bool SaveChartToPath(const std::wstring& out, bool adoptAudioSource, int* outCount) {
    if (outCount) *outCount = 0;
    if (ExtLower(out) == L".json") return SaveJsonTo(out, adoptAudioSource);
    int cnt = 0;
    if (!WritePezFile(out, &cnt)) return false;
    if (outCount) *outCount = cnt;
    return true;
}

// “另存为…”按钮：把当前谱面另存为 .pez / .zip / .json。另存后不改变当前打开的文件与撤销/修改状态
void CmdSaveAs() {
    if (g.activeBox) CommitBox();
    std::wstring out = DefaultSaveDir() + L"\\" + DefaultSaveBase() + L".pez";
    if (!DlgSave(g.hwnd, out,
                 L"Phira 谱面包 (*.pez)\0*.pez\0ZIP 谱面包 (*.zip)\0*.zip\0Phira 谱面 (*.json)\0*.json\0所有文件 (*.*)\0*.*\0",
                 L"pez")) return;
    if (ExtLower(out) != L".json" && ExtLower(out) != L".zip" && ExtLower(out) != L".pez") {
        // 其余扩展名仍按谱面包写出（用户明确输入的名称）
    }
    int cnt = 0;
    if (SaveChartToPath(out, false, &cnt)) {
        Notice(L"已另存为：" + FileNameOf(out) + L"（当前仍打开原文件）", 3200);
    } else {
        Notice(L"另存失败：" + out, 5000);
    }
}

// Ctrl+S / “保存”按钮：未创建文件则弹出另存为并保存；已打开文件则原地保存（按扩展名写 JSON 或 PEZ/ZIP 谱面包）
void CmdSave() {
    if (g.activeBox) CommitBox();
    if (g.filePath.empty()) {
        std::wstring out = DefaultSaveDir() + L"\\" + DefaultSaveBase() + L".pez";
        if (!DlgSave(g.hwnd, out,
                     L"Phira 谱面包 (*.pez)\0*.pez\0ZIP 谱面包 (*.zip)\0*.zip\0Phira 谱面 (*.json)\0*.json\0所有文件 (*.*)\0*.*\0",
                     L"pez")) return;
        int cnt = 0;
        if (!SaveChartToPath(out, true, &cnt)) { Notice(L"保存失败：" + out, 5000); return; }
        g.filePath = out; g.fileName = FileNameOf(out);
        SetFpBaseline(); UpdateTitle();
        if (ExtLower(out) == L".json") Notice(L"已保存 JSON：" + g.fileName, 3000);
        else Notice(WFormat(L"已保存谱面包：%s（%d 个文件）", g.fileName.c_str(), cnt), 3500);
        return;
    }
    int cnt = 0;
    if (SaveChartToPath(g.filePath, true, &cnt)) {
        SetFpBaseline(); UpdateTitle();
        if (ExtLower(g.filePath) == L".json") Notice(L"已保存 JSON：" + g.fileName, 2500);
        else Notice(WFormat(L"已保存谱面包：%s（%d 个文件）", g.fileName.c_str(), cnt), 3500);
    } else {
        Notice(L"保存失败：" + g.filePath, 5000);
    }
}

// ---------------------------------------------------------------- PEZ / JSON 打开
static std::string LowerAscii(const std::string& s) {
    std::string t = s;
    for (size_t i = 0; i < t.size(); i++) {
        if (t[i] >= 'A' && t[i] <= 'Z') t[i] = (char)(t[i] - 'A' + 'a');
        if (t[i] == '\\') t[i] = '/';
    }
    return t;
}

static int FindZipItem(const zip::Reader& r, const std::wstring& name) {
    if (name.empty()) return -1;
    std::string want = LowerAscii(U8FromW(name));
    for (size_t i = 0; i < r.items.size(); i++) {
        if (LowerAscii(r.items[i].name) == want) return (int)i;
    }
    for (size_t i = 0; i < r.items.size(); i++) {
        std::string n = LowerAscii(r.items[i].name);
        if (n.size() > want.size() && n.compare(n.size() - want.size(), want.size(), want) == 0 &&
            n[n.size() - want.size() - 1] == '/') return (int)i;
    }
    for (size_t i = 0; i < r.items.size(); i++) {
        std::string n = LowerAscii(r.items[i].name);
        size_t sl = n.find_last_of('/');
        std::string base = sl == std::string::npos ? n : n.substr(sl + 1);
        if (base == want) return (int)i;
    }
    return -1;
}

static std::wstring ExtOf(const std::wstring& name) {
    size_t p = name.find_last_of(L'.');
    return p == std::wstring::npos ? L"" : name.substr(p);
}

bool LoadChartFromJsonText(const std::string& utf8In, const std::wstring& srcName) {
    std::string utf8 = utf8In;
    if (utf8.size() >= 3 && (u8)utf8[0] == 0xEF && (u8)utf8[1] == 0xBB && (u8)utf8[2] == 0xBF) utf8.erase(0, 3);
    Json j;
    std::string perr;
    if (!ParseJson(utf8, j, &perr)) {
        Notice(L"谱面 JSON 解析失败：" + WFromU8(perr), 5000);
        return false;
    }
    std::wstring err;
    Chart nc;
    if (!ChartFromJson(j, nc, &err)) {
        Notice(L"谱面解析失败：" + err, 5000);
        return false;
    }
    StopPlayback();
    if (g.activeBox) CancelBox();
    // v19：如果当前音频改过响度，打开别的谱面时不再沿用（避免把上一张谱的响度修改带过去）
    bool keepAudio = g.doc.hasAudio && g.loading == false && !AudioIsEdited();
    if (!keepAudio && g.doc.hasAudio && !g.loading) {
        g.player.Close(); g.hitSnd.StopAll();
        ac_free_audio(&g.doc.audio); g.doc.hasAudio = false;
        ClearKeyFrameState();
        g.doc.fileName.clear(); g.doc.pathForLoad.clear();
        ResetAudioFp();
    }
    std::wstring musicPath = keepAudio ? g.doc.pathForLoad : L"";
    std::wstring origMusicName = nc.musicName;
    g.chart = nc;
    g.chart.musicPath = musicPath;
    g.chart.musicName = keepAudio ? (origMusicName.empty() ? FileNameOf(g.doc.pathForLoad) : origMusicName) : origMusicName;
    g.undoStack.clear(); g.redoStack.clear();
    FpRecomputeAll();
    SetFpBaseline();
    g.frame = 0; SyncFrameText(); g.viewStart = 0;
    g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1;
    g.chartRev++; g.ccRev = 0;
    g.filePath = srcName;
    g.fileName = FileNameOf(srcName);
    UpdateTitle();
    Refresh();
    return true;
}

static bool EndsWithNoCase(const std::string& s, const char* suf) {
    size_t n = strlen(suf);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; i++) {
        char a = s[s.size() - n + i], b = suf[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

// 社区谱面包没有强制文件名：找不到 info 里写的名字时，按类型在压缩包里兜底找一个
static int FindZipByExt(const zip::Reader& r, const char* exts[], int nExts, int skip = -1) {
    for (int e = 0; e < nExts; e++) {
        for (size_t i = 0; i < r.items.size(); i++) {
            if ((int)i == skip) continue;
            if (r.items[i].name.empty() || r.items[i].name.back() == '/') continue;
            if (EndsWithNoCase(r.items[i].name, exts[e])) return (int)i;
        }
    }
    return -1;
}

static void EndBusy() {
    if (!g.busy) return;
    g.busy = false;
    if (g.hwnd) { InvalidateRect(g.hwnd, nullptr, FALSE); UpdateWindow(g.hwnd); }
}
static void BusySet(const wchar_t* text) {
    g.busy = true;
    g.busyText = text ? text : L"";
    if (g.hwnd) { InvalidateRect(g.hwnd, nullptr, FALSE); UpdateWindow(g.hwnd); }
}
struct BusyScope {
    BusyScope(const wchar_t* text) { BusySet(text); }
    ~BusyScope() { EndBusy(); }
    void Set(const wchar_t* text) { BusySet(text); }
};

static bool OpenPez(const std::wstring& path) {
    BusyScope busy(L"正在打开谱面包（读取压缩包）…");
    std::vector<u8> bytes;
    if (!ReadFileBytes(path, bytes)) { Notice(L"无法读取文件：" + path, 4000); return false; }
    zip::Reader r;
    if (!r.Open(bytes)) { Notice(L"不是有效的 ZIP/PEZ 压缩包", 4000); return false; }
    std::wstring nm, chartFile = L"chart.json", music, illust, bgField, level, charter, composer, illustrator;
    int iInfo = FindZipItem(r, L"info.yml");
    if (iInfo < 0) iInfo = FindZipItem(r, L"info.txt");
    if (iInfo < 0) {
        const char* txtExts[] = { ".yml", ".yaml", ".txt" };
        iInfo = FindZipByExt(r, txtExts, 3);
        if (iInfo >= 0 && EndsWithNoCase(r.items[(size_t)iInfo].name, ".txt")) {
            // 只在没有 info.yml 时把 .txt 当信息文件，避免误读说明文件
        } else if (iInfo >= 0) {
            const std::string& bn = r.items[(size_t)iInfo].name;
            if (bn.find("info") == std::string::npos && bn.find("readme") != std::string::npos) iInfo = -1;
        }
    }
    if (iInfo >= 0) {
        std::vector<u8> ib;
        if (r.Extract((size_t)iInfo, ib)) {
            std::string t(ib.begin(), ib.end());
            ParseInfoYml(t, &nm, &chartFile, &music, &illust, &bgField, &level, &charter, &composer, &illustrator);
        }
    }
    int iChart = FindZipItem(r, chartFile);
    if (iChart < 0) iChart = FindZipItem(r, L"chart.json");
    if (iChart < 0) {
        const char* jsonExts[] = { ".json" };
        iChart = FindZipByExt(r, jsonExts, 1, iInfo);
    }
    if (iChart < 0) { Notice(L"压缩包里没有找到谱面 JSON 文件（chart.json 等）", 4000); return false; }
    busy.Set(L"正在解压谱面 JSON…");
    std::vector<u8> cb;
    if (!r.Extract((size_t)iChart, cb)) { Notice(L"chart.json 解压失败", 4000); return false; }
    std::string chartText(cb.begin(), cb.end());
    busy.Set(L"正在解析谱面（判定线/音符/事件/噪域）…");
    if (!LoadChartFromJsonText(chartText, path)) return false;
    if (!nm.empty()) g.chart.name = nm;
    if (!level.empty()) g.chart.level = level;
    if (!charter.empty()) g.chart.charter = charter;
    if (!composer.empty()) g.chart.composer = composer;
    if (!illustrator.empty()) g.chart.illustrator = illustrator;
    if (g.chart.musicName.empty() && !music.empty()) g.chart.musicName = music;
    int iMusic = FindZipItem(r, music.empty() ? g.chart.musicName : music);
    if (iMusic < 0) {
        const char* audioExts[] = { ".ogg", ".mp3", ".wav", ".flac", ".m4a", ".aac", ".opus" };
        iMusic = FindZipByExt(r, audioExts, 7);
    }
    if (iMusic >= 0) {
        busy.Set(L"正在解压音频…");
        std::vector<u8> mb;
        if (r.Extract((size_t)iMusic, mb) && !mb.empty()) {
            std::wstring mname = FileNameOf(WFromU8(r.items[(size_t)iMusic].name));
            std::wstring tmp = TempFilePath(ExtOf(mname).empty() ? std::wstring(L".mp3") : ExtOf(mname));
            if (WriteFileBytes(tmp, mb.empty() ? nullptr : &mb[0], mb.size())) {
                g.chart.musicPath = tmp;
                g.chart.musicName = mname;
            }
        }
    }
    // v18：封面（illustration）与游玩背景（background）分别解压；旧包若无 background 字段则游玩背景沿用封面
    busy.Set(L"正在加载曲绘与游玩背景…");
    BgUnload();
    g.chart.illustPath.clear(); g.chart.illustName = kDefaultPictureName;
    g.chart.bgPath.clear(); g.chart.bgName = kDefaultPictureName;
    auto ExtractImg = [&](const std::wstring& ref, std::wstring& outPath, std::wstring& outName, bool asBg) -> bool {
        std::wstring want = ref.empty() ? std::wstring(kDefaultPictureName) : ref;
        int idx = FindZipItem(r, want);
        if (idx < 0 && !want.empty()) {
            // info 里写的图片名找不到：按常见命名或压缩包内第一张图片兜底（社区谱面命名不统一）
            const wchar_t* cand[] = { L"illustration.png", L"defaultImage.png", L"default.png", L"cover.png", L"bg.png" };
            for (int ci = 0; ci < 5 && idx < 0; ci++) idx = FindZipItem(r, cand[ci]);
        }
        if (idx < 0) {
            const char* imgExts[] = { ".png", ".jpg", ".jpeg", ".webp", ".bmp" };
            idx = FindZipByExt(r, imgExts, 5);
        }
        if (idx < 0 && want != kDefaultPictureName) idx = FindZipItem(r, kDefaultPictureName);
        if (idx < 0) return false;
        std::vector<u8> ib;
        if (!r.Extract((size_t)idx, ib) || ib.empty()) return false;
        std::wstring iname = FileNameOf(WFromU8(r.items[(size_t)idx].name));
        if (iname.empty()) iname = want;
        std::wstring ext = ExtOf(iname);
        if (ext.empty()) ext = L".png";
        std::wstring tmp = TempFilePath(ext);
        if (!WriteFileBytes(tmp, &ib[0], ib.size())) return false;
        if (asBg && !BgLoad(tmp)) return false;
        outPath = tmp; outName = iname;
        return true;
    };
    std::wstring coverRef = illust;
    std::wstring bgRef = bgField;
    if (bgRef.empty() && !coverRef.empty()) bgRef = coverRef;   // 兼容旧版 PEZ：只有 illustration
    if (!ExtractImg(coverRef, g.chart.illustPath, g.chart.illustName, false)) {
        g.chart.illustPath.clear(); g.chart.illustName = kDefaultPictureName;
    }
    if (bgRef == coverRef && !g.chart.illustPath.empty()) {
        g.chart.bgPath = g.chart.illustPath;
        g.chart.bgName = g.chart.illustName;
        PreviewBgFromPath(g.chart.bgPath);
    } else if (!ExtractImg(bgRef, g.chart.bgPath, g.chart.bgName, true)) {
        if (!g.chart.illustPath.empty()) {
            // 没有单独的背景图时，用封面当游玩背景
            g.chart.bgPath = g.chart.illustPath;
            g.chart.bgName = g.chart.illustName;
            PreviewBgFromPath(g.chart.bgPath);
        } else {
            g.chart.bgPath = DefaultPicturePath();
            g.chart.bgName = kDefaultPictureName;
            if (!g.chart.bgPath.empty() && !BgLoad(g.chart.bgPath)) BgUnload();
        }
    }
    Notice(WFormat(L"已打开谱面包：%s（%d 条判定线）", FileNameOf(path).c_str(), (int)g.chart.lines.size()), 4000);
    if (!g.chart.musicPath.empty()) {
        std::wstring mp = g.chart.musicPath, mn = g.chart.musicName;
        StartAudioLoad(mp);
        g.chart.musicName = mn;
    }
    FpRecomputeAll();
    SetFpBaseline();
    UpdateTitle();
    Refresh();
    return true;
}

void OpenAnyPath(const std::wstring& path, bool createIfAudio) {
    if (!path.empty()) g.lastDir = DirOf(path);
    std::wstring ext = ExtLower(path);
    // v17：打开其他谱面会替换当前谱面，先检查未保存修改
    if (ext == L".pez" || ext == L".zip" || ext == L".json") {
        if (!ConfirmDiscardOrSave()) return;
    }
    if (ext == L".pez" || ext == L".zip") { OpenPez(path); return; }
    if (ext == L".json") {
        BusyScope busy(L"正在打开谱面 JSON…");
        std::vector<u8> bytes;
        if (!ReadFileBytes(path, bytes)) { Notice(L"无法读取文件", 4000); return; }
        std::string t(bytes.begin(), bytes.end());
        if (LoadChartFromJsonText(t, path)) {
            // v18：JSON 只有 META.background 文件名；同目录若有该图就作为游玩背景加载
            if (g.chart.bgPath.empty() && !g.chart.bgName.empty() && g.chart.bgName != kDefaultPictureName) {
                std::wstring bp = DirOf(path) + L"\\" + g.chart.bgName;
                if (GetFileAttributesW(bp.c_str()) != INVALID_FILE_ATTRIBUTES) g.chart.bgPath = bp;
            }
            ReloadPreviewBg();
            Notice(L"已打开谱面：" + FileNameOf(path));
            // 同目录同名音乐：自动加载，让谱面与音频同时开始/结束
            if (!g.doc.hasAudio && !g.chart.musicName.empty()) {
                std::wstring mp = DirOf(path) + L"\\" + g.chart.musicName;
                if (GetFileAttributesW(mp.c_str()) != INVALID_FILE_ATTRIBUTES) StartAudioLoad(mp);
            }
        }
        return;
    }
    if (createIfAudio) {
        StartAudioLoad(path);
        Notice(L"正在加载音频…", 8000);
    }
}

// ---------------------------------------------------------------- 打开后的完成回调
void OnLoadDone() {
    g.loading = false;
    if (g.loader.done == -1) {
        Notice(L"音频加载失败：" + g.loader.err, 6000);
        return;
    }
    g.loadProgress = 1.0f;
    // v19：音频正常加载完成 → 计算 PCM 指纹，当前/基准/源文件三者一致（刚加载的音频是干净的）
    {
        Fp128 af = FpOfAudioCompute(g.doc.audio);
        g.audioFpA = g.baseAudioFpA = g.srcAudioFpA = af.a;
        g.audioFpB = g.baseAudioFpB = g.srcAudioFpB = af.b;
    }
    int st = g.doc.audio.channels;
    bool ok = g.player.Open(g.doc.audio.pcm, (size_t)g.doc.audio.frameCount * (size_t)st, g.doc.audio.sampleRate, st);
    g.chartRev++; g.ccRev = 0;
    g.frame = 0;
    g.effectsSince = 1e18;
    SyncFrameText();
    InitViewOnOpen();
    if (g.showKeyFrames) EnsureKeyFrames();   // 勾选状态跨音频加载保留：新音频加载完成后重新分析
    if (g.workPage == 1) SyncAarAudio();
    Refresh();
    std::wstring msg = WFormat(L"音频已加载：%s  时长 %.3fs（时间轴 = 音频 0 ~ 结尾，帧号 0 ~ %d）", g.doc.fileName.c_str(), AudioDuration(), MaxFrame());
    if (!ok) msg += L"  （播放设备不可用）";
    Notice(msg + L"  — 空格试听，按 Q/W/E/R 在指定帧添加音符", 8000);
}

// ---------------------------------------------------------------- 判定线 / 层 / 属性
void CmdSwitchLine(int delta) {
    int n = (int)g.chart.lines.size();
    if (n <= 0) return;
    if (g.activeBox) CommitBox();
    g.chart.curLine = ((g.chart.curLine + delta) % n + n) % n;
    g.chart.curLayer = 0;
    g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1;
    Refresh();
    Notice(WFormat(L"当前判定线 %d/%d「%s」", g.chart.curLine + 1, n, g.chart.CurLine().name.c_str()), 1500);
}

void CmdAddLine() {
    PushUndo(L"添加判定线");
    int n = (int)g.chart.lines.size();
    std::wstring nm = WFormat(L"判定线 %d", n + 1);
    Line nl = g.chart.MakeLine(nm);
    nl.uid = g.chart.nextUid++;
    g.chart.lines.push_back(nl);
    FpAdd(FpOfLineFull(g.chart.lines.back()));
    g.chart.curLine = n;
    g.chart.curLayer = 0;
    g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1;
    MarkChartChanged();
    Notice(L"已添加判定线：" + nm);
}

void CmdDuplicateLine() {
    PushUndo(L"复制判定线");
    Line cp = g.chart.CurLine();
    cp.name += L" 副本";
    cp.uid = g.chart.nextUid++;
    g.chart.lines.push_back(cp);
    FpAdd(FpOfLineFull(g.chart.lines.back()));
    g.chart.curLine = (int)g.chart.lines.size() - 1;
    g.chart.curLayer = 0;
    g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1;
    MarkChartChanged();
    Notice(L"已复制当前判定线（含事件与音符）");
}

void CmdDeleteLine() {
    if (g.chart.lines.size() <= 1) { Notice(L"至少保留一条判定线"); return; }
    PushUndo(L"删除判定线");
    int rm = g.chart.curLine;
    FpSub(FpOfLineFull(g.chart.lines[rm]));
    g.chart.lines.erase(g.chart.lines.begin() + rm);
    for (size_t i = 0; i < g.chart.lines.size(); i++) {
        int f = g.chart.lines[i].father;
        int nf = f;
        if (f == rm) nf = -1;
        else if (f > rm) nf = f - 1;
        if (nf != f) {
            Fp128 oh = FpOfLineHead(g.chart.lines[i]);
            g.chart.lines[i].father = nf;
            FpSub(oh); FpAdd(FpOfLineHead(g.chart.lines[i]));
        }
    }
    if (g.chart.curLine >= (int)g.chart.lines.size()) g.chart.curLine = (int)g.chart.lines.size() - 1;
    g.chart.curLayer = 0;
    g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1;
    MarkChartChanged();
    Notice(L"已删除判定线");
}

void CmdCopyNotes() {
    PushUndo(L"复制音符到新判定线");
    Line cp = g.chart.MakeLine(g.chart.CurLine().name + L" 音符");
    cp.uid = g.chart.nextUid++;
    cp.notes = g.chart.CurLine().notes;
    g.chart.lines.push_back(cp);
    FpAdd(FpOfLineFull(g.chart.lines.back()));
    g.chart.curLine = (int)g.chart.lines.size() - 1;
    g.chart.curLayer = 0;
    g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1;
    MarkChartChanged();
    Notice(L"已把当前线的音符复制到新判定线");
}

void CmdAddLayer() {
    Line& L = g.chart.CurLine();
    if (L.layers.size() >= 5) { Notice(L"Phira 标准最多 5 个事件层"); return; }
    PushUndo(L"添加事件层");
    Fp128 oh = FpOfLineHead(L);
    L.layers.push_back(Layer());
    FpSub(oh); FpAdd(FpOfLineHead(L));
    g.chart.curLayer = (int)L.layers.size() - 1;
    g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1;
    MarkChartChanged();
    Notice(WFormat(L"已添加事件层（共 %d 层）", (int)L.layers.size()));
}

void CmdRemoveLayer() {
    Line& L = g.chart.CurLine();
    if (L.layers.size() <= 1) { Notice(L"至少保留一个事件层"); return; }
    PushUndo(L"删除事件层");
    int rl = g.chart.curLayer;
    Fp128 oh = FpOfLineHead(L);
    FpSub(oh);
    // 删除第 rl 层：该层事件全部减去；其后各层事件下标前移 1，逐个减旧加新（k = 受影响事件数）
    for (int ly = rl; ly < (int)L.layers.size(); ly++)
        for (int tr = 0; tr < TR_COUNT; tr++) {
            const std::vector<Ev>& v = L.layers[(size_t)ly].tr[tr];
            for (size_t i = 0; i < v.size(); i++) FpSub(FpOfEv(L, ly, tr, v[i]));
        }
    L.layers.erase(L.layers.begin() + rl);
    for (int ly = rl; ly < (int)L.layers.size(); ly++)
        for (int tr = 0; tr < TR_COUNT; tr++) {
            const std::vector<Ev>& v = L.layers[(size_t)ly].tr[tr];
            for (size_t i = 0; i < v.size(); i++) FpAdd(FpOfEv(L, ly, tr, v[i]));
        }
    FpAdd(FpOfLineHead(L));
    if (g.chart.curLayer >= (int)L.layers.size()) g.chart.curLayer = (int)L.layers.size() - 1;
    g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1;
    MarkChartChanged();
    Notice(L"已删除当前事件层");
}

void CmdSetNoteType(int type) {
    int li, ni;
    if (!PrimaryNote(&li, &ni)) { Notice(L"请先选中音符"); return; }
    Line& L = g.chart.lines[(size_t)li];
    PushUndo(L"修改音符类型");
    std::vector<int> idxs = g.selNotes.empty() ? std::vector<int>(1, ni) : g.selNotes;
    for (size_t k = 0; k < idxs.size(); k++) {
        int ix = idxs[k];
        if (ix < 0 || ix >= (int)L.notes.size()) continue;
        Note& n = L.notes[(size_t)ix];
        if (n.type == type) continue;
        Fp128 oldH = FpOfNote(L, n);
        int f0, f1;
        NoteFrameRange(L, n, &f0, &f1);
        n.type = type;
        if (type == 2) {
            int len = f1 > f0 ? (f1 - f0) : ParseI(g.quickLenText, 250);
            if (len < 1) len = 1;
            n.end = BeatOfFrame(f0 + len);
            if (n.end <= n.start) n.end = n.start + 0.001;
        } else {
            n.end = n.start;
        }
        FpSub(oldH); FpAdd(FpOfNote(L, n));
    }
    MarkChartChanged();
    Notice(WFormat(L"音符类型 → %s", NoteTypeName(type).c_str()), 1500);
}

void CmdToggleAbove() {
    int li, ni;
    if (!PrimaryNote(&li, &ni)) return;
    Line& L = g.chart.lines[(size_t)li];
    PushUndo(L"切换音符上下");
    std::vector<int> idxs = g.selNotes.empty() ? std::vector<int>(1, ni) : g.selNotes;
    int newVal = L.notes[(size_t)ni].above ? 0 : 1;
    for (size_t k = 0; k < idxs.size(); k++) {
        int ix = idxs[k];
        if (ix >= 0 && ix < (int)L.notes.size()) {
            Note& n = L.notes[(size_t)ix];
            Fp128 oldH = FpOfNote(L, n);
            n.above = newVal;
            FpSub(oldH); FpAdd(FpOfNote(L, n));
        }
    }
    MarkChartChanged();
    Notice(newVal ? L"音符切换到判定线上方" : L"音符切换到判定线下方", 1500);
}

void CmdToggleFake() {
    int li, ni;
    if (!PrimaryNote(&li, &ni)) return;
    Line& L = g.chart.lines[(size_t)li];
    PushUndo(L"切换假音符");
    std::vector<int> idxs = g.selNotes.empty() ? std::vector<int>(1, ni) : g.selNotes;
    int newVal = L.notes[(size_t)ni].isFake ? 0 : 1;
    for (size_t k = 0; k < idxs.size(); k++) {
        int ix = idxs[k];
        if (ix >= 0 && ix < (int)L.notes.size()) {
            Note& n = L.notes[(size_t)ix];
            Fp128 oldH = FpOfNote(L, n);
            n.isFake = newVal;
            FpSub(oldH); FpAdd(FpOfNote(L, n));
        }
    }
    MarkChartChanged();
    Notice(newVal ? L"已设为假音符（Fake，无打击音效）" : L"已取消假音符", 1500);
}

// ---------------------------------------------------------------- 快速添加音符（指定帧数）
static void QuickAddNoteWithX(int type, double x) {
    int f0 = g.frame;
    double b0 = BeatOfFrame(f0);
    Note n;
    n.type = type;
    n.above = 1;
    n.start = b0;
    n.end = b0;
    int lenF = 0;
    if (type == 2) {
        lenF = ParseI(g.quickLenText, 250);
        if (lenF < 1) lenF = 1;
        n.end = BeatOfFrame(f0 + lenF);
        if (n.end <= n.start) n.end = n.start + 0.001;
    }
    n.x = x;
    n.uid = g.chart.nextUid++;
    g.lastAddType = type;
    PushUndo(WFormat(L"添加%s（帧 %d）", NoteTypeName(type).c_str(), f0));
    Line& L = g.chart.CurLine();
    L.notes.push_back(n);
    FpAdd(FpOfNote(L, n));
    int idx = (int)L.notes.size() - 1;
    g.selKind = 1; g.selLine = g.chart.curLine; g.selNotes.clear(); g.selNotes.push_back(idx); g.selNoteIdx = idx; g.selEvIdx = -1;
    MarkChartChanged();
    if (type == 2)
        Notice(WFormat(L"已添加 %s：帧 %d → %d（长 %d 帧）X=%s", NoteTypeName(type).c_str(), f0, f0 + lenF, lenF, FmtNum(x).c_str()), 2200);
    else
        Notice(WFormat(L"已添加 %s：帧 %d（%.3fs）X=%s", NoteTypeName(type).c_str(), f0, AudioSecOfFrame(f0), FmtNum(x).c_str()), 2200);
    (void)lenF;
}

// 打开“添加音符”弹窗，可预置类型（1 Tap / 2 Hold / 3 Flick / 4 Drag）与可选的 X 坐标
static void OpenAddNoteDialogPreset(int type, bool hasX, double x) {
    if (g.activeBox) CommitBox();
    g.editingNote = false;
    int t = ClampI(type, 1, 4);
    g.lastAddType = t;
    g.noteTypeSel = t - 1;
    if (hasX) g.quickXText = FmtNum(floor(x + 0.5));
    else if (g.quickXText.empty()) g.quickXText = L"0";
    OpenModal(M_NOTE_ADD, WFormat(L"添加%s音符（弹窗编辑）", NoteTypeName(t).c_str()));
}

void CmdQuickAddNote(int type) {
    OpenAddNoteDialogPreset(type, false, 0.0);
}

// v16：把预览区鼠标位置反变换到当前判定线的局部 X（-675~675）
static double PreviewLocalX(POINT pt) {
    RECT in = PreviewInnerRect();
    if (in.right - in.left < 2) return 0.0;
    if (g.chart.lines.empty()) return 0.0;
    EnsureCompiled();
    double s = (double)(in.right - in.left) / 1350.0;
    double cx = (in.left + in.right) * 0.5, cy = (in.top + in.bottom) * 0.5;
    double sec = ChartSecOfAudio(AudioSecOfFrame(g.frame));
    LState ls = EvalLineAt(g.cc, g.chart, g.chart.curLine, sec);
    double du = ((double)pt.x - cx) / s - ls.x;
    double dw = (-((double)pt.y - cy) / s) - ls.y;
    double ang = ls.rot * 3.14159265358979323846 / 180.0;
    double cs = cos(ang), sn = sin(ang);
    double u = du * cs - dw * sn;
    if (u < -675) u = -675;
    if (u > 675) u = 675;
    return floor(u + 0.5);
}

// v16：Ctrl+左键在预览区按当前帧添加音符（类型 = 最近一次添加的类型，默认 Tap），X 取鼠标在判定线上的投影
void CmdQuickAddNoteAtMouse(POINT pt) {
    if (g.activeBox) CommitBox();
    double u = PreviewLocalX(pt);
    int type = g.lastAddType;
    if (type < 1 || type > 4) type = 1;
    OpenAddNoteDialogPreset(type, true, u);   // 打开弹窗并预填鼠标处的 X，不直接改谱面
}

// ---------------------------------------------------------------- 模态框公共
void AddField(const std::wstring& label, const std::wstring& text, int mode, bool allowMinus) {
    Field f;
    f.label = label;
    f.text = text;
    f.mode = mode;
    f.allowMinus = allowMinus;
    g.fields.push_back(f);
}

bool ParseBezierPacked(const std::wstring& in, float out[4]) {
    std::wstring s = in;
    for (size_t i = 0; i < s.size(); i++) {
        wchar_t c = s[i];
        if (c == L',' || c == L'，' || c == L';' || c == L'；' || c == L'/' || c == L' ' || c == L'\t') s[i] = L' ';
    }
    size_t i = 0;
    for (int k = 0; k < 4; k++) {
        while (i < s.size() && s[i] == L' ') i++;
        if (i >= s.size()) return false;
        wchar_t* endp = nullptr;
        double v = wcstod(s.c_str() + i, &endp);
        if (!endp || endp == s.c_str() + i) return false;
        out[k] = (float)v;
        i = (size_t)(endp - s.c_str());
        if (i < s.size() && s[i] != L' ') return false;
    }
    while (i < s.size() && s[i] == L' ') i++;
    return i >= s.size();
}

void OpenModal(int kind, const std::wstring& title) {
    // 切换模态框时静默清理旧状态（M_EVPOINTS 的取消返回逻辑由 ModalCancel 单独处理）
    if (g.activeBox >= BX_FIELD0) { int id = g.activeBox; g.activeBox = 0; BoxEnd(g.boxEd[id]); }
    g.modal = M_NONE;
    g.fields.clear();
    g.mbtns.clear();
    g.modal = kind;
    g.modalTitle = title;
    g.focusField = 0;
    g.caret = 0;
    g.activeBox = 0;
    g.tipVisible = false;
    g.hoverBtn = 0;
    g.helpScroll = 0;                       // v14：每次打开模态框，帮助滚动条回到顶部
    g.dragHelpScroll = false;
    BuildModalFields();
    LayoutModal();
    g.tipVisible = false;
    g.hoverBtn = 0;
    if (g.modal != M_HELP && !g.fields.empty()) {
        int first = -1;
        for (int i = 0; i < (int)g.fields.size(); i++) if (g.fields[(size_t)i].visible) { first = i; break; }
        if (first >= 0) BeginBoxEdit(BX_FIELD0 + first, -1, false);
    }
    Refresh();
}

void ModalCancel() {
    if (g.modal == M_EVPOINTS) {
        // 取消点曲线窗口：丢弃草稿修改，回到事件对话框（保留其它字段不变）
        if (g.ptDrag) { g.ptDrag = false; g.ptDragIdx = -1; ReleaseCapture(); }
        g.ptAddMode = false;
        g.ptCtrlHold = false;
        g.ptDragChanged = false;
        g.ptUndo.clear();
        g.ptRedo.clear();
        if (g.activeBox >= BX_FIELD0) { int id = g.activeBox; g.activeBox = 0; BoxEnd(g.boxEd[id]); }
        g.activeBox = 0;
        OpenEventDialogFromDraft();
        return;
    }
    if (g.activeBox >= BX_FIELD0) { int id = g.activeBox; g.activeBox = 0; BoxEnd(g.boxEd[id]); }
    bool wasMeta = (g.modal == M_META);
    g.modal = M_NONE;
    if (wasMeta) ReloadPreviewBg();   // v18：丢弃对话框里临时预览的背景
    g.fields.clear();
    g.mbtns.clear();
    g.hoverBtn = 0;
    g.tipVisible = false;
    LayoutModal();
    Refresh();
}

static std::wstring FieldStr(int i) { return (i >= 0 && i < (int)g.fields.size()) ? g.fields[i].text : std::wstring(); }
static double FieldD(int i, double def) { return ParseD(FieldStr(i), def); }
static int FieldI(int i, int def) { return ParseI(FieldStr(i), def); }

void BuildModalFields() {
    g.fields.clear();
    g.mbtns.clear();
    g.focusField = 0;
    switch (g.modal) {
        case M_NOTE_ADD: {
            double b0 = BeatOfFrame(g.frame);
            double bpm = g.cc.tempo.BpmAtBeat(b0 > 0 ? b0 : 0);
            if (bpm < 1) bpm = 120.0;
            int defEnd = FrameOfBeat(b0 + 60.0 / bpm);
            AddField(L"起始帧（1 ms/帧）", WFormat(L"%d", g.frame), BM_INT, false);
            AddField(L"Hold 尾帧（仅 Hold）", WFormat(L"%d", defEnd), BM_INT, false);
            AddField(L"X 坐标（-675~675）", g.quickXText.empty() ? L"0" : g.quickXText, BM_DOT, true);
            AddField(L"垂直偏移 yOffset", L"0", BM_DOT, true);
            AddField(L"大小 size", L"1", BM_DOT, false);
            AddField(L"透明度 alpha（0~255）", L"255", BM_INT, false);
            AddField(L"单音符速度 speed", L"1", BM_DOT, false);
            AddField(L"可见时间（秒）", L"999999", BM_DOT, false);
            AddField(L"假音符 isFake（0/1）", L"0", BM_INT, false);
            AddField(L"在判定线上方（1 上 / 0 下）", L"1", BM_INT, false);
            break;
        }
        case M_NOTE_EDIT: {
            if (!g.editingNote) break;
            const Note& n = g.editingNoteTmp;
            AddField(L"起始帧（1 ms/帧）", WFormat(L"%d", FrameOfBeat(n.start)), BM_INT, false);
            AddField(L"Hold 尾帧（仅 Hold）", WFormat(L"%d", FrameOfBeat(n.type == 2 ? n.end : n.start)), BM_INT, false);
            AddField(L"X 坐标（-675~675）", FmtNum(n.x), BM_DOT, true);
            AddField(L"垂直偏移 yOffset", FmtNum(n.yOff), BM_DOT, true);
            AddField(L"大小 size", FmtNum(n.size), BM_DOT, false);
            AddField(L"透明度 alpha（0~255）", FmtNum(n.alpha), BM_INT, false);
            AddField(L"单音符速度 speed", FmtNum(n.speed), BM_DOT, false);
            AddField(L"可见时间（秒）", FmtNum(n.visibleTime), BM_DOT, false);
            AddField(L"假音符 isFake（0/1）", WFormat(L"%d", n.isFake), BM_INT, false);
            AddField(L"在判定线上方（1 上 / 0 下）", WFormat(L"%d", n.above), BM_INT, false);
            break;
        }
        case M_EVENT_ADD: {
            const Ev& ev = g.editingEvTmp;
            AddField(L"轨道（1透 2X 3Y 4转 5速）", WFormat(L"%d", g.evTrackSel + 1), BM_INT, false);
            AddField(L"起始帧（1 ms/帧）", WFormat(L"%d", FrameOfBeat(ev.start)), BM_INT, false);
            AddField(L"结束帧（1 ms/帧）", WFormat(L"%d", FrameOfBeat(ev.end)), BM_INT, false);
            AddField(L"起始值", FmtNum(ev.s), BM_DOT, true);
            AddField(L"结束值", FmtNum(ev.e), BM_DOT, true);
            AddField(L"内置缓动 1~29（0 = 贝塞尔）", WFormat(L"%d", ev.bez ? 0 : ev.easing), BM_INT, false);
            AddField(L"贝塞尔 x1, y1, x2, y2", WFormat(L"%s, %s, %s, %s", FmtNum(ev.bz[0]).c_str(), FmtNum(ev.bz[1]).c_str(), FmtNum(ev.bz[2]).c_str(), FmtNum(ev.bz[3]).c_str()), BM_TEXT, false);
            AddField(L"表达式 y = f(x)（x: 0~100）", ev.expr, BM_TEXT, false);
            UpdateEvFieldVisibility();
            break;
        }
        case M_EVENT_EDIT: {
            if (!g.editingEv) break;
            const Ev& ev = g.editingEvTmp;
            AddField(L"轨道（1透 2X 3Y 4转 5速）", WFormat(L"%d", g.selTrack + 1), BM_INT, false);
            AddField(L"起始帧（1 ms/帧）", WFormat(L"%d", FrameOfBeat(ev.start)), BM_INT, false);
            AddField(L"结束帧（1 ms/帧）", WFormat(L"%d", FrameOfBeat(ev.end)), BM_INT, false);
            AddField(L"起始值", FmtNum(ev.s), BM_DOT, true);
            AddField(L"结束值", FmtNum(ev.e), BM_DOT, true);
            AddField(L"内置缓动 1~29（0 = 贝塞尔）", WFormat(L"%d", ev.bez ? 0 : ev.easing), BM_INT, false);
            AddField(L"贝塞尔 x1, y1, x2, y2", WFormat(L"%s, %s, %s, %s", FmtNum(ev.bz[0]).c_str(), FmtNum(ev.bz[1]).c_str(), FmtNum(ev.bz[2]).c_str(), FmtNum(ev.bz[3]).c_str()), BM_TEXT, false);
            AddField(L"表达式 y = f(x)（x: 0~100）", ev.expr, BM_TEXT, false);
            UpdateEvFieldVisibility();
            break;
        }
        case M_EVPOINTS: {
            // 画布上已可视化显示全部点；右侧只放当前选中点的 X/Y 数值
            if (g.ptSel >= 0 && g.ptSel < (int)g.ptEdit.size()) {
                AddField(L"选中点 X%（0~100）", FmtNum(g.ptEdit[(size_t)g.ptSel].x * 100.0), BM_DOT, false);
                AddField(L"选中点 Y%（0~100）", FmtNum(g.ptEdit[(size_t)g.ptSel].y * 100.0), BM_DOT, false);
            }
            break;
        }
        case M_LINE: {
            const Line& L = g.chart.CurLine();
            AddField(L"判定线名称", L.name, BM_TEXT, false);
            AddField(L"贴图名 texture（默认 line.png）", L.texture, BM_TEXT, false);
            AddField(L"锚点 X（默认 0.5）", FmtNum(L.anchorX), BM_DOT, true);
            AddField(L"锚点 Y（默认 0.5）", FmtNum(L.anchorY), BM_DOT, true);
            AddField(L"父线索引（-1 = 无）", WFormat(L"%d", L.father), BM_INT, true);
            AddField(L"遮罩 isCover（0/1）", WFormat(L"%d", L.isCover), BM_INT, false);
            AddField(L"层叠顺序 zOrder", FmtNum(L.zOrder), BM_DOT, true);
            AddField(L"BPM 倍率 bpmfactor（默认 1）", FmtNum(L.bpmFactor), BM_DOT, false);
            break;
        }
        case M_META: {
            AddField(L"曲名 name", g.chart.name, BM_TEXT, false);
            AddField(L"曲师 composer", g.chart.composer, BM_TEXT, false);
            AddField(L"谱师 charter", g.chart.charter, BM_TEXT, false);
            AddField(L"曲绘师 illustrator", g.chart.illustrator, BM_TEXT, false);
            AddField(L"等级 level", g.chart.level, BM_TEXT, false);
            AddField(L"偏移 offset（毫秒）", WFormat(L"%d", (int)floor(g.chart.offset + 0.5)), BM_INT, true);
            // v19：RPEVersion 固定输出 150，不再让用户填写
            break;
        }
        case M_LOUD: {
            int maxF = MaxFrame();
            int cf = g.frame;
            if (cf < 0) cf = 0;
            if (maxF > 0 && cf > maxF) cf = maxF;
            AddField(L"起始帧（1 ms/帧）", WFormat(L"%d", cf), BM_INT, false);
            AddField(L"结束帧（含，1 ms/帧）", WFormat(L"%d", cf), BM_INT, false);
            AddField(L"响度变化 dB（+更响 / -更轻）", L"3.0", BM_DOT, true);
            break;
        }
        case M_HITVOL: {
            int pct = (int)floor(g.hitVolume * 100.0 + 0.5);
            if (pct < 0) pct = 0;
            if (pct > 200) pct = 200;
            AddField(L"打击音效音量（% 0~200）", WFormat(L"%d", pct), BM_INT, false);
            break;
        }
        case M_BLOCK: {
            int nb = (int)g.chart.blocks.size();
            int idx = 0;
            if (nb > 0) {
                int cb = g.chart.curBlock;
                if (cb < 0) cb = 0;
                if (cb >= nb) cb = nb - 1;
                idx = cb + 1;
            }
            BlockArea a;
            if (nb > 0 && idx >= 1) a = g.chart.blocks[(size_t)(idx - 1)];
            AddField(L"噪域序号（0=新建，1..N=编辑）", WFormat(L"%d", idx), BM_INT, false);
            AddField(L"左下 X（0~1 归一化）", FmtNum(a.x1), BM_DOT, true);
            AddField(L"左下 Y（0~1 归一化）", FmtNum(a.y1), BM_DOT, true);
            AddField(L"右上 X（0~1 归一化）", FmtNum(a.x2), BM_DOT, true);
            AddField(L"右上 Y（0~1 归一化）", FmtNum(a.y2), BM_DOT, true);
            AddField(L"出现时间 appearTime（秒）", FmtNum(a.appearTime), BM_DOT, true);
            AddField(L"激活时间 enableTime（秒）", FmtNum(a.enableTime), BM_DOT, true);
            AddField(L"停止时间 disableTime（秒）", FmtNum(a.disableTime), BM_DOT, true);
            AddField(L"消失时间 disappearTime（秒）", FmtNum(a.disappearTime), BM_DOT, true);
            AddField(L"反转噪域 isSubtract（0/1）", WFormat(L"%d", a.isSubtract ? 1 : 0), BM_INT, false);
            break;
        }
        case M_FIT: {
            AddField(L"拟合误差上限（进度 %）", FmtNum(g.fitTolPct), BM_DOT, false);
            break;
        }
        case M_BPM: {
            for (size_t i = 0; i < g.bpmEdit.size(); i++) {
                AddField(WFormat(L"BPM %d", (int)i + 1), FmtNum(g.bpmEdit[i].bpm), BM_DOT, false);
                AddField(WFormat(L"起始帧 %d", (int)i + 1), WFormat(L"%d", FrameOfBeat(g.bpmEdit[i].beat)), BM_INT, false);
            }
            break;
        }
        default: break;
    }
}

void CmdOpenNoteDialog(bool edit) {
    if (g.activeBox) CommitBox();
    if (edit) {
        int li, ni;
        if (!PrimaryNote(&li, &ni)) { Notice(L"请先在时间轴或预览中选中一个音符"); return; }
        Line& L = g.chart.lines[(size_t)li];
        g.selLine = li; g.selNoteIdx = ni;
        g.editingNote = true;
        g.editingNoteTmp = L.notes[(size_t)ni];
        g.noteTypeSel = ClampI(g.editingNoteTmp.type - 1, 0, 3);
        OpenModal(M_NOTE_EDIT, L"编辑音符属性（帧）");
    } else {
        int type = g.lastAddType;
        if (type < 1 || type > 4) type = 1;
        OpenAddNoteDialogPreset(type, false, 0.0);
    }
}

void UpdateEvFieldVisibility() {
    if (g.fields.size() < 8) return;
    int mode = g.editingEvTmp.curve;
    bool ease = (mode == CM_EASE);
    int ez = ParseI(g.fields[5].text, 1);
    g.fields[6].visible = (ease && ez <= 0);
    g.fields[7].visible = (mode == CM_EXPR);
}

static bool PtXNear(const std::vector<CurvePoint>& pts, int skip, double x) {
    for (size_t i = 0; i < pts.size(); i++) {
        if ((int)i == skip) continue;
        if (fabs(pts[i].x - x) < 2e-4) return true;
    }
    return false;
}

// 取一个不与其它点 X 重合的坐标；若重合就在附近找最近的空位（避免确定时因重复 X 被拦下）
static double FreePtX(const std::vector<CurvePoint>& pts, int skip, double x) {
    x = ClampD(x, 0.001, 0.999);
    if (!PtXNear(pts, skip, x)) return x;
    for (int k = 1; k <= 400; k++) {
        double step = k * 0.0005;
        double a = x + step, b = x - step;
        if (a <= 0.999 && !PtXNear(pts, skip, a)) return a;
        if (b >= 0.001 && !PtXNear(pts, skip, b)) return b;
    }
    return x;
}

static void NormalizePtXs(std::vector<CurvePoint>& pts) {
    for (size_t i = 0; i < pts.size(); i++) {
        pts[i].x = ClampD(pts[i].x, 0.001, 0.999);
        pts[i].y = ClampD(pts[i].y, 0.0, 1.0);
    }
    std::sort(pts.begin(), pts.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.x < b.x; });
    const double gap = 0.0005;
    for (size_t i = 1; i < pts.size(); i++)
        if (pts[i].x - pts[i - 1].x < gap) pts[i].x = pts[i - 1].x + gap;
    if (!pts.empty() && pts.back().x > 0.999) {
        pts.back().x = 0.999;
        for (int i = (int)pts.size() - 2; i >= 0; i--)
            if (pts[i].x > pts[i + 1].x - gap) pts[i].x = pts[i + 1].x - gap;
    }
}

static PtSnapshot MakePtSnap() {
    PtSnapshot s;
    s.pts = g.ptEdit;
    s.interp = g.ptInterp;
    s.sel = g.ptSel;
    return s;
}

static bool PtSnapEqual(const PtSnapshot& a, const PtSnapshot& b) {
    if (a.interp != b.interp || a.sel != b.sel || a.pts.size() != b.pts.size()) return false;
    for (size_t i = 0; i < a.pts.size(); i++)
        if (fabs(a.pts[i].x - b.pts[i].x) > 1e-12 || fabs(a.pts[i].y - b.pts[i].y) > 1e-12) return false;
    return true;
}

// 把一次点曲线操作前的快照压入窗口内部撤销栈（与整个事件对话框的撤销互不影响）
static void PushPtUndoSnap(const PtSnapshot& before) {
    if (PtSnapEqual(before, MakePtSnap())) return;
    g.ptUndo.push_back(before);
    if (g.ptUndo.size() > 100) g.ptUndo.erase(g.ptUndo.begin());
    g.ptRedo.clear();
}

static void PushPtUndo() { PushPtUndoSnap(MakePtSnap()); }

void SyncPtFieldsToDraft() {
    if (g.modal != M_EVPOINTS) return;
    if (g.ptSel < 0 || g.ptSel >= (int)g.ptEdit.size() || g.fields.size() < 2) return;
    double x = ClampD(ParseD(g.fields[0].text, g.ptEdit[(size_t)g.ptSel].x * 100.0), 0.0, 100.0);
    double y = ClampD(ParseD(g.fields[1].text, g.ptEdit[(size_t)g.ptSel].y * 100.0), 0.0, 100.0);
    double nx = FreePtX(g.ptEdit, g.ptSel, x / 100.0);
    double ny = y / 100.0;
    if (fabs(nx - g.ptEdit[(size_t)g.ptSel].x) > 1e-12 || fabs(ny - g.ptEdit[(size_t)g.ptSel].y) > 1e-12) {
        PushPtUndo();
        g.ptEdit[(size_t)g.ptSel].x = nx;
        g.ptEdit[(size_t)g.ptSel].y = ny;
    }
    g.fields[0].text = FmtNum(nx * 100.0);
}

static void RebuildPtModal() {
    if (g.activeBox >= BX_FIELD0) { int id = g.activeBox; g.activeBox = 0; BoxEnd(g.boxEd[id]); }
    g.activeBox = 0;
    g.fields.clear();
    g.mbtns.clear();
    BuildModalFields();
    LayoutModal();
    Refresh();
}

static void ResetPtHistory() {
    g.ptUndo.clear();
    g.ptRedo.clear();
}

static void ApplyPtSnap(const PtSnapshot& s) {
    g.ptEdit = s.pts;
    g.ptInterp = s.interp ? 1 : 0;
    g.ptSel = (s.sel >= 0 && s.sel < (int)g.ptEdit.size()) ? s.sel : -1;
    g.ptAddMode = false;
    g.ptCtrlHold = false;
    g.ptDrag = false;
    g.ptDragIdx = -1;
    g.ptDragChanged = false;
    RebuildPtModal();
}

static void PtUndo() {
    if (g.ptUndo.empty()) { Notice(L"点曲线没有可撤销的操作", 1400); Refresh(); return; }
    g.ptRedo.push_back(MakePtSnap());
    PtSnapshot s = g.ptUndo.back();
    g.ptUndo.pop_back();
    ApplyPtSnap(s);
    Notice(L"已撤销：点曲线操作（Ctrl+Y / Ctrl+Shift+Z 重做）", 1600);
}

static void PtRedo() {
    if (g.ptRedo.empty()) { Notice(L"点曲线没有可重做的操作", 1400); Refresh(); return; }
    g.ptUndo.push_back(MakePtSnap());
    PtSnapshot s = g.ptRedo.back();
    g.ptRedo.pop_back();
    ApplyPtSnap(s);
    Notice(L"已重做：点曲线操作", 1400);
}

static void SortPtDraft() {
    std::stable_sort(g.ptEdit.begin(), g.ptEdit.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.x < b.x; });
}

static int HitPtInPreview(POINT pt) {
    RECT plot;
    CurvePlotRectFor(g.rcPtPrev, &plot);
    int best = -1, bestD = 11;   // 11px 命中半径
    for (size_t i = 0; i < g.ptEdit.size(); i++) {
        int px = plot.left + (int)(g.ptEdit[i].x * (plot.right - plot.left) + 0.5);
        int py = plot.bottom - (int)((g.ptEdit[i].y - g.ptPrevYMin) * (plot.bottom - plot.top) + 0.5);
        int dx = abs(px - pt.x), dy = abs(py - pt.y);
        int d = dx > dy ? dx : dy;
        if (d <= bestD) { bestD = d; best = (int)i; }
    }
    return best;
}

void OpenEventDialogFromDraft() {
    if (g.evReturnEdit) {
        g.editingEv = true;
        OpenModal(M_EVENT_EDIT, L"编辑事件（帧）");
    } else {
        g.editingEv = false;
        g.evTrackSel = ClampI(g.editingEvTmp.curve == CM_EASE ? g.evTrackSel : g.evTrackSel, 0, TR_COUNT - 1);
        OpenModal(M_EVENT_ADD, WFormat(L"添加事件 — %s", TrackName(g.evTrackSel)));
    }
}

void CmdOpenEventDialog(bool edit, int track) {
    if (g.activeBox) CommitBox();
    if (edit) {
        int li, ly, tr, ei;
        if (!PrimaryEvent(&li, &ly, &tr, &ei)) { Notice(L"请先在时间轴上选中一个事件"); return; }
        Line& L = g.chart.lines[(size_t)li];
        g.selLine = li; g.selLayer = ly; g.selTrack = tr; g.selEvIdx = ei;
        g.editingEv = true;
        g.editingEvTmp = L.layers[(size_t)ly].tr[tr][(size_t)ei];
        g.evReturnEdit = 1;
        g.evPrevYMin = 0.0;
        OpenModal(M_EVENT_EDIT, L"编辑事件（帧）");
    } else {
        g.editingEv = false;
        g.evTrackSel = ClampI(track, 0, TR_COUNT - 1);
        double b0 = BeatOfFrame(g.frame);
        double bpm = g.cc.tempo.BpmAtBeat(b0 > 0 ? b0 : 0);
        if (bpm < 1) bpm = 120.0;
        Ev ev;
        ev.start = b0;
        ev.end = BeatOfFrame(FrameOfBeat(b0 + 60.0 / bpm));
        double defV = (g.evTrackSel == TR_ALPHA) ? 255.0 : (g.evTrackSel == TR_SPEED ? 10.0 : 0.0);
        ev.s = defV; ev.e = defV; ev.easing = 1; ev.curve = CM_EASE;
        ev.bz[0] = 0.5f; ev.bz[1] = 0.0f; ev.bz[2] = 0.5f; ev.bz[3] = 1.0f;
        g.editingEvTmp = ev;
        g.evReturnEdit = 0;
        g.evPrevYMin = 0.0;
        OpenModal(M_EVENT_ADD, WFormat(L"添加事件 — %s", TrackName(g.evTrackSel)));
    }
}

void CmdOpenLineDialog() { if (g.activeBox) CommitBox(); OpenModal(M_LINE, WFormat(L"判定线属性 — %s", g.chart.CurLine().name.c_str())); }
// ============================================================================
//  噪域事件模块（独立窗口）：噪域列表 + 基础属性 + 移动/缩放/旋转事件列表
//  像判定线事件一样：选中、新建、克隆、删除、逐条编辑、双击跳到时间，
//  所有修改都进入主窗口的撤销/重做栈，并实时刷新预览与谱面脏状态。
// ============================================================================
namespace {
enum {
    NUI_BLOCK_LIST = 2101, NUI_BLOCK_NEW, NUI_BLOCK_DUP, NUI_BLOCK_DEL,
    NUI_BLOCK_JAPPEAR, NUI_BLOCK_JENABLE, NUI_BLOCK_JDISABLE, NUI_BLOCK_JDISAPPEAR,
    NUI_BLOCK_SETAPPEAR, NUI_BLOCK_SETENABLE, NUI_BLOCK_SETDISABLE, NUI_BLOCK_SETDISAPPEAR,
    NUI_BLOCK_CHK, NUI_BLOCK_APPLY,
    NUI_BASE_EDIT0 = 2140,
    NUI_EV_BASE = 2200,
    NUI_EV_STRIDE = 24
};
static const int kNuiBlockApply = NUI_BLOCK_APPLY;
}

struct NoiseUIState {
    HWND wnd;
    HWND blkList;
    HWND edBase[8];
    HWND btnSub;
    HWND evList[3];
    HWND evEd[3][7];
    int evSel[3];
    HFONT font;
    HFONT fontB;
    HBRUSH brBg, brEdit, brList;
    bool subOn;
    bool loading;
    unsigned syncedRev;
    NoiseUIState() : wnd(nullptr), blkList(nullptr), btnSub(nullptr), font(nullptr), fontB(nullptr),
                     brBg(nullptr), brEdit(nullptr), brList(nullptr), subOn(false), loading(false), syncedRev(0) {
        for (int i = 0; i < 8; i++) edBase[i] = nullptr;
        for (int t = 0; t < 3; t++) {
            evList[t] = nullptr;
            evSel[t] = -1;
            for (int j = 0; j < 7; j++) evEd[t][j] = nullptr;
        }
    }
};
static NoiseUIState nu;
static bool nuSkipSync = false;

static const wchar_t* kNoiseBaseLabels[8] = {
    L"左下 X", L"左下 Y", L"右上 X", L"右上 Y",
    L"出现(s)", L"激活(s)", L"停止(s)", L"消失(s)"
};
static const wchar_t* kNoiseEvNames[3] = { L"移动事件 moveEvents", L"缩放事件 scaleEvents", L"旋转事件 rotateEvents" };
static const wchar_t* kNoiseEvFieldLabels[3][7] = {
    { L"时间(s)", L"目标 X", L"目标 Y", L"缓动 X", L"缓动 Y", nullptr, nullptr },
    { L"时间(s)", L"中心 X", L"中心 Y", L"缩放 X", L"缩放 Y", L"缓动 X", L"缓动 Y" },
    { L"时间(s)", L"中心 X", L"中心 Y", L"角度",   L"缓动",   nullptr, nullptr }
};
static const int kNoiseEvFieldCount[3] = { 5, 7, 5 };
static const wchar_t* kNoiseEvShort[3] = { L"添加噪域移动事件", L"添加噪域缩放事件", L"添加噪域旋转事件" };

static int NoiseCurBlock() {
    int n = (int)g.chart.blocks.size();
    if (n <= 0) return -1;
    int b = g.chart.curBlock;
    if (b < 0) b = 0;
    if (b >= n) b = n - 1;
    return b;
}
static double NoiseCurChartSec() {
    double t = ChartSecOfAudio(AudioSecOfFrame(g.frame));
    return t < 0 ? 0.0 : t;
}
static double NoiseEditD(HWND h, double def) {
    if (!h) return def;
    wchar_t buf[128];
    GetWindowTextW(h, buf, 128);
    return ParseD(buf, def);
}
static int NoiseEditI(HWND h, int def) {
    double d = NoiseEditD(h, (double)def);
    if (d < -1e9) d = -1e9;
    if (d > 1e9) d = 1e9;
    return (int)floor(d + 0.5);
}
static void NoiseSetEdit(HWND h, const std::wstring& s) { if (h) SetWindowTextW(h, s.c_str()); }
static void NoiseSetEditD(HWND h, double v) { if (h) SetWindowTextW(h, FmtNum(v).c_str()); }
static std::wstring NoiseTimeStr(double t) { return t >= 1e8 ? std::wstring(L"∞") : WFormat(L"%.3f", t); }
static std::wstring NoiseSec(double t) { return t >= 1e8 ? std::wstring(L"∞") : (FmtNum(t) + L"s"); }

// 左栏卡片：3 行全部关键信息（宽度按 372px 设计，绝不截断）
static std::wstring NoiseBlockRow(int i, const BlockArea& a) {
    return WFormat(L"#%d  [%s]  出现 %s  消失 %s\n区域 (%.2f, %.2f) → (%.2f, %.2f)\n激活 %s  停止 %s  事件 %d/%d/%d",
                   i + 1, a.isSubtract ? L"反转" : L"普通",
                   NoiseSec(a.appearTime).c_str(), NoiseSec(a.disappearTime).c_str(),
                   a.x1, a.y1, a.x2, a.y2,
                   NoiseSec(a.enableTime).c_str(), NoiseSec(a.disableTime).c_str(),
                   (int)a.moveEvents.size(), (int)a.scaleEvents.size(), (int)a.rotateEvents.size());
}
static std::wstring NoiseMoveRow(const BlockMoveEv& e) {
    return WFormat(L"时间 %s  缓动 X%d / Y%d\n目标中心 (%.2f, %.2f)", NoiseSec(e.time).c_str(), e.easeX, e.easeY, e.x, e.y);
}
static std::wstring NoiseScaleRow(const BlockScaleEv& e) {
    return WFormat(L"时间 %s  缓动 X%d / Y%d\n中心 (%.2f, %.2f)  缩放 %.2f×%.2f", NoiseSec(e.time).c_str(), e.easeX, e.easeY, e.ax, e.ay, e.sx, e.sy);
}
static std::wstring NoiseRotRow(const BlockRotEv& e) {
    return WFormat(L"时间 %s  缓动 %d\n中心 (%.2f, %.2f)  角度 %.1f°", NoiseSec(e.time).c_str(), e.ease, e.ax, e.ay, e.rot);
}

static void NoiseSeekSec(double sec) {
    if (sec >= 1e8) { Notice(L"该时间为无限（∞），无需跳转", 1800); return; }
    int f = FrameOfAudioSec(AudioOfChartSec(sec));
    if (f < 0) f = 0;
    if (f > MaxFrame()) f = MaxFrame();
    SetFrame(f, true);
    if (g.hwnd) SetForegroundWindow(g.hwnd);
}

static void NoiseLoadBaseFields(int bi) {
    if (bi < 0 || bi >= (int)g.chart.blocks.size()) {
        for (int i = 0; i < 8; i++) NoiseSetEdit(nu.edBase[i], L"");
        nu.subOn = false;
        if (nu.btnSub) {
            SetWindowTextW(nu.btnSub, L"反转噪域 isSubtract：关");
            InvalidateRect(nu.btnSub, nullptr, TRUE);
        }
        return;
    }
    const BlockArea& a = g.chart.blocks[(size_t)bi];
    NoiseSetEditD(nu.edBase[0], a.x1);
    NoiseSetEditD(nu.edBase[1], a.y1);
    NoiseSetEditD(nu.edBase[2], a.x2);
    NoiseSetEditD(nu.edBase[3], a.y2);
    NoiseSetEditD(nu.edBase[4], a.appearTime);
    NoiseSetEditD(nu.edBase[5], a.enableTime);
    NoiseSetEditD(nu.edBase[6], a.disableTime);
    NoiseSetEditD(nu.edBase[7], a.disappearTime);
    nu.subOn = a.isSubtract;
    if (nu.btnSub) {
        SetWindowTextW(nu.btnSub, nu.subOn ? L"反转噪域 isSubtract：开" : L"反转噪域 isSubtract：关");
        InvalidateRect(nu.btnSub, nullptr, TRUE);
    }
}

static void NoiseClearEventFields(int t) {
    for (int j = 0; j < kNoiseEvFieldCount[t]; j++) NoiseSetEdit(nu.evEd[t][j], L"");
}

static void NoiseLoadEventFields(int t) {
    int bi = NoiseCurBlock();
    int sel = (int)SendMessageW(nu.evList[t], LB_GETCURSEL, 0, 0);
    nu.evSel[t] = sel;
    if (bi < 0 || sel < 0) { NoiseClearEventFields(t); return; }
    const BlockArea& a = g.chart.blocks[(size_t)bi];
    if (t == 0) {
        if (sel >= (int)a.moveEvents.size()) { NoiseClearEventFields(t); return; }
        const BlockMoveEv& e = a.moveEvents[(size_t)sel];
        NoiseSetEditD(nu.evEd[t][0], e.time); NoiseSetEditD(nu.evEd[t][1], e.x); NoiseSetEditD(nu.evEd[t][2], e.y);
        NoiseSetEditD(nu.evEd[t][3], e.easeX); NoiseSetEditD(nu.evEd[t][4], e.easeY);
    } else if (t == 1) {
        if (sel >= (int)a.scaleEvents.size()) { NoiseClearEventFields(t); return; }
        const BlockScaleEv& e = a.scaleEvents[(size_t)sel];
        NoiseSetEditD(nu.evEd[t][0], e.time); NoiseSetEditD(nu.evEd[t][1], e.ax); NoiseSetEditD(nu.evEd[t][2], e.ay);
        NoiseSetEditD(nu.evEd[t][3], e.sx); NoiseSetEditD(nu.evEd[t][4], e.sy);
        NoiseSetEditD(nu.evEd[t][5], e.easeX); NoiseSetEditD(nu.evEd[t][6], e.easeY);
    } else {
        if (sel >= (int)a.rotateEvents.size()) { NoiseClearEventFields(t); return; }
        const BlockRotEv& e = a.rotateEvents[(size_t)sel];
        NoiseSetEditD(nu.evEd[t][0], e.time); NoiseSetEditD(nu.evEd[t][1], e.ax); NoiseSetEditD(nu.evEd[t][2], e.ay);
        NoiseSetEditD(nu.evEd[t][3], e.rot); NoiseSetEditD(nu.evEd[t][4], e.ease);
    }
}

static int NoiseNearestMove(const BlockArea& a, double t) {
    int best = -1; double bd = 1e30;
    for (size_t i = 0; i < a.moveEvents.size(); i++) {
        double d = fabs(a.moveEvents[i].time - t);
        if (d < bd) { bd = d; best = (int)i; }
    }
    return best;
}
static int NoiseNearestScale(const BlockArea& a, double t) {
    int best = -1; double bd = 1e30;
    for (size_t i = 0; i < a.scaleEvents.size(); i++) {
        double d = fabs(a.scaleEvents[i].time - t);
        if (d < bd) { bd = d; best = (int)i; }
    }
    return best;
}
static int NoiseNearestRot(const BlockArea& a, double t) {
    int best = -1; double bd = 1e30;
    for (size_t i = 0; i < a.rotateEvents.size(); i++) {
        double d = fabs(a.rotateEvents[i].time - t);
        if (d < bd) { bd = d; best = (int)i; }
    }
    return best;
}

// evSelIn == nullptr：沿用上次选中的事件；某类型为 -1 时选离当前播放位置最近的事件
static void NoisePopulateEvents(const int* evSelIn) {
    int bi = NoiseCurBlock();
    for (int t = 0; t < 3; t++) {
        SendMessageW(nu.evList[t], LB_RESETCONTENT, 0, 0);
        nu.evSel[t] = -1;
        if (bi < 0 || bi >= (int)g.chart.blocks.size()) { NoiseClearEventFields(t); continue; }
        const BlockArea& a = g.chart.blocks[(size_t)bi];
        if (t == 0) {
            for (size_t i = 0; i < a.moveEvents.size(); i++)
                SendMessageW(nu.evList[t], LB_ADDSTRING, 0, (LPARAM)NoiseMoveRow(a.moveEvents[i]).c_str());
        } else if (t == 1) {
            for (size_t i = 0; i < a.scaleEvents.size(); i++)
                SendMessageW(nu.evList[t], LB_ADDSTRING, 0, (LPARAM)NoiseScaleRow(a.scaleEvents[i]).c_str());
        } else {
            for (size_t i = 0; i < a.rotateEvents.size(); i++)
                SendMessageW(nu.evList[t], LB_ADDSTRING, 0, (LPARAM)NoiseRotRow(a.rotateEvents[i]).c_str());
        }
        int cnt = (int)SendMessageW(nu.evList[t], LB_GETCOUNT, 0, 0);
        int idx = evSelIn ? evSelIn[t] : nu.evSel[t];
        if (idx < 0 || idx >= cnt) {
            double ct = NoiseCurChartSec();
            if (t == 0) idx = NoiseNearestMove(a, ct);
            else if (t == 1) idx = NoiseNearestScale(a, ct);
            else idx = NoiseNearestRot(a, ct);
        }
        if (cnt > 0 && idx >= 0 && idx < cnt) {
            SendMessageW(nu.evList[t], LB_SETCURSEL, (WPARAM)idx, 0);
            nu.evSel[t] = idx;
            // 先设置 nu.evSel 再加载字段（NoiseLoadEventFields 会从列表读一次，保持一致）
            NoiseLoadEventFields(t);
        } else {
            nu.evSel[t] = -1;
            NoiseClearEventFields(t);
        }
    }
}

static void NoiseReloadAll(int blockSel, const int* evSelIn) {
    nu.loading = true;
    int nb = (int)g.chart.blocks.size();
    if (blockSel < 0) blockSel = NoiseCurBlock();
    if (nb <= 0) blockSel = -1;
    if (blockSel >= nb) blockSel = nb - 1;
    g.chart.curBlock = blockSel >= 0 ? blockSel : 0;
    SendMessageW(nu.blkList, LB_RESETCONTENT, 0, 0);
    for (int i = 0; i < nb; i++)
        SendMessageW(nu.blkList, LB_ADDSTRING, 0, (LPARAM)NoiseBlockRow(i, g.chart.blocks[(size_t)i]).c_str());
    if (blockSel >= 0) SendMessageW(nu.blkList, LB_SETCURSEL, (WPARAM)blockSel, 0);
    NoiseLoadBaseFields(blockSel);
    NoisePopulateEvents(evSelIn);
    nu.loading = false;
}

static void NoiseAfterEdit(int blockSel, const int* evSelIn, const wchar_t* notice) {
    FpRecomputeAll();
    nuSkipSync = true;
    MarkChartChanged();          // 内部 Refresh() 时会命中 nuSkipSync，只记录 syncedRev 不重建控件
    nu.syncedRev = g.chartRev;
    nuSkipSync = false;
    NoiseReloadAll(blockSel, evSelIn);
    if (notice && *notice) Notice(notice, 1800);
}

static void NoiseEditorSyncIfStale() {
    if (!nu.wnd || !IsWindow(nu.wnd)) return;
    if (nu.syncedRev == (unsigned)g.chartRev) return;
    nu.syncedRev = (unsigned)g.chartRev;
    if (nuSkipSync) { nuSkipSync = false; return; }
    int evs[3] = { nu.evSel[0], nu.evSel[1], nu.evSel[2] };
    NoiseReloadAll(-1, evs);
}

// ---- 基础属性 ----
static void NoiseApplyBase() {
    int bi = NoiseCurBlock();
    if (bi < 0) { MessageBoxW(nu.wnd, L"当前谱面还没有噪域，请先点“新建噪域”。", L"噪域事件", MB_OK | MB_ICONINFORMATION); return; }
    BlockArea a = g.chart.blocks[(size_t)bi];
    a.x1 = NoiseEditD(nu.edBase[0], a.x1); a.y1 = NoiseEditD(nu.edBase[1], a.y1);
    a.x2 = NoiseEditD(nu.edBase[2], a.x2); a.y2 = NoiseEditD(nu.edBase[3], a.y2);
    if (a.x1 > a.x2) { double t = a.x1; a.x1 = a.x2; a.x2 = t; }
    if (a.y1 > a.y2) { double t = a.y1; a.y1 = a.y2; a.y2 = t; }
    a.x1 = ClampD(a.x1, 0.0, 1.0); a.x2 = ClampD(a.x2, 0.0, 1.0);
    a.y1 = ClampD(a.y1, 0.0, 1.0); a.y2 = ClampD(a.y2, 0.0, 1.0);
    if (a.x2 - a.x1 < 1e-4 || a.y2 - a.y1 < 1e-4) {
        MessageBoxW(nu.wnd, L"噪域矩形的宽度和高度必须大于 0（左下角与右上角不能重合）。", L"噪域事件", MB_OK | MB_ICONWARNING);
        return;
    }
    a.appearTime = NoiseEditD(nu.edBase[4], a.appearTime);
    a.enableTime = NoiseEditD(nu.edBase[5], a.enableTime);
    a.disableTime = NoiseEditD(nu.edBase[6], a.disableTime);
    a.disappearTime = NoiseEditD(nu.edBase[7], a.disappearTime);
    if (a.appearTime < 0) a.appearTime = 0;
    if (a.enableTime < a.appearTime) a.enableTime = a.appearTime;
    if (a.disableTime < a.enableTime) a.disableTime = a.enableTime;
    if (a.disappearTime < a.disableTime) a.disappearTime = a.disableTime;
    a.isSubtract = nu.subOn;
    PushUndo(L"修改噪域属性");
    g.chart.blocks[(size_t)bi] = a;
    int evs[3] = { nu.evSel[0], nu.evSel[1], nu.evSel[2] };
    NoiseAfterEdit(bi, evs, L"已应用噪域基础属性");
}

static void NoiseSetBaseTimeField(int field, double sec) {
    if (field < 4 || field > 7) return;
    if (field > 0 && NoiseCurBlock() < 0) return;
    NoiseSetEditD(nu.edBase[field], sec);
    NoiseApplyBase();
}

static void NoiseNewBlock() {
    BlockArea a;
    double t = NoiseCurChartSec();
    a.appearTime = t; a.enableTime = t;
    a.disableTime = t + 1.0; a.disappearTime = t + 2.0;
    PushUndo(L"新建噪域");
    g.chart.blocks.push_back(a);
    int ni = (int)g.chart.blocks.size() - 1;
    int none[3] = { -1, -1, -1 };
    NoiseAfterEdit(ni, none, L"已新建噪域（起点=当前帧，默认持续 2 秒）");
}

static void NoiseDupBlock() {
    int bi = NoiseCurBlock();
    if (bi < 0) { MessageBoxW(nu.wnd, L"没有可复制的噪域。", L"噪域事件", MB_OK | MB_ICONINFORMATION); return; }
    BlockArea a = g.chart.blocks[(size_t)bi];
    double srcT = a.appearTime;
    double cur = NoiseCurChartSec();
    double dEn = a.enableTime - srcT; if (dEn < 0) dEn = 0;
    double dDis = a.disableTime >= 1e8 ? 1e9 : (a.disableTime - srcT);
    double dGone = a.disappearTime >= 1e8 ? 1e9 : (a.disappearTime - srcT);
    if (dDis < dEn) dDis = dEn;
    if (dGone < dDis) dGone = dDis;
    double shift = cur - srcT;
    a.appearTime = cur;
    a.enableTime = cur + dEn;
    a.disableTime = dDis >= 1e8 ? 1e9 : cur + dDis;
    a.disappearTime = dGone >= 1e8 ? 1e9 : cur + dGone;
    for (size_t i = 0; i < a.moveEvents.size(); i++) a.moveEvents[i].time = std::max(0.0, a.moveEvents[i].time + shift);
    for (size_t i = 0; i < a.scaleEvents.size(); i++) a.scaleEvents[i].time = std::max(0.0, a.scaleEvents[i].time + shift);
    for (size_t i = 0; i < a.rotateEvents.size(); i++) a.rotateEvents[i].time = std::max(0.0, a.rotateEvents[i].time + shift);
    PushUndo(L"复制噪域到当前帧");
    g.chart.blocks.push_back(a);
    int ni = (int)g.chart.blocks.size() - 1;
    int none[3] = { -1, -1, -1 };
    NoiseAfterEdit(ni, none, L"已复制噪域到当前帧");
}

static void NoiseDelBlock() {
    int bi = NoiseCurBlock();
    if (bi < 0) return;
    wchar_t msg[256];
    _snwprintf(msg, 255, L"确定删除噪域 #%d（连同它的移动/缩放/旋转事件）吗？\n可以用主窗口 Ctrl+Z 撤销。", bi + 1);
    msg[255] = 0;
    if (MessageBoxW(nu.wnd, msg, L"删除噪域", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    PushUndo(WFormat(L"删除噪域 #%d", bi + 1));
    g.chart.blocks.erase(g.chart.blocks.begin() + bi);
    int nb = (int)g.chart.blocks.size();
    int ni = bi < nb ? bi : nb - 1;
    int none[3] = { -1, -1, -1 };
    NoiseAfterEdit(ni, none, WFormat(L"已删除噪域 #%d", bi + 1).c_str());
}

// ---- 子事件 ----
static int NoiseFindMove(const std::vector<BlockMoveEv>& v, const BlockMoveEv& e) {
    for (int i = (int)v.size() - 1; i >= 0; i--)
        if (fabs(v[(size_t)i].time - e.time) < 1e-9 && fabs(v[(size_t)i].x - e.x) < 1e-9 && fabs(v[(size_t)i].y - e.y) < 1e-9) return i;
    return v.empty() ? -1 : 0;
}
static int NoiseFindScale(const std::vector<BlockScaleEv>& v, const BlockScaleEv& e) {
    for (int i = (int)v.size() - 1; i >= 0; i--)
        if (fabs(v[(size_t)i].time - e.time) < 1e-9 && fabs(v[(size_t)i].sx - e.sx) < 1e-9 && fabs(v[(size_t)i].sy - e.sy) < 1e-9) return i;
    return v.empty() ? -1 : 0;
}
static int NoiseFindRot(const std::vector<BlockRotEv>& v, const BlockRotEv& e) {
    for (int i = (int)v.size() - 1; i >= 0; i--)
        if (fabs(v[(size_t)i].time - e.time) < 1e-9 && fabs(v[(size_t)i].rot - e.rot) < 1e-9) return i;
    return v.empty() ? -1 : 0;
}
static bool MoveLess(const BlockMoveEv& a, const BlockMoveEv& b) { return a.time < b.time; }
static bool ScaleLess(const BlockScaleEv& a, const BlockScaleEv& b) { return a.time < b.time; }
static bool RotLess(const BlockRotEv& a, const BlockRotEv& b) { return a.time < b.time; }

static void NoiseEvAdd(int t) {
    int bi = NoiseCurBlock();
    if (bi < 0) return;
    BlockArea a = g.chart.blocks[(size_t)bi];
    double cur = NoiseCurChartSec();
    BlockEvalState st = EvalBlockArea(a, cur);
    double cx = (a.x1 + a.x2) * 0.5, cy = (a.y1 + a.y2) * 0.5;
    if (st.visible) { cx = (st.x[0] + st.x[1] + st.x[2] + st.x[3]) * 0.25; cy = (st.y[0] + st.y[1] + st.y[2] + st.y[3]) * 0.25; }
    int idx = -1;
    PushUndo(kNoiseEvShort[t]);
    if (t == 0) {
        BlockMoveEv e; e.time = cur; e.x = ClampD(cx, 0.0, 1.0); e.y = ClampD(cy, 0.0, 1.0); e.easeX = 0; e.easeY = 0;
        g.chart.blocks[(size_t)bi].moveEvents.push_back(e);
        std::stable_sort(g.chart.blocks[(size_t)bi].moveEvents.begin(), g.chart.blocks[(size_t)bi].moveEvents.end(), MoveLess);
        idx = NoiseFindMove(g.chart.blocks[(size_t)bi].moveEvents, e);
    } else if (t == 1) {
        BlockScaleEv e; e.time = cur; e.ax = ClampD(cx, 0.0, 1.0); e.ay = ClampD(cy, 0.0, 1.0); e.sx = 1; e.sy = 1; e.easeX = 0; e.easeY = 0;
        g.chart.blocks[(size_t)bi].scaleEvents.push_back(e);
        std::stable_sort(g.chart.blocks[(size_t)bi].scaleEvents.begin(), g.chart.blocks[(size_t)bi].scaleEvents.end(), ScaleLess);
        idx = NoiseFindScale(g.chart.blocks[(size_t)bi].scaleEvents, e);
    } else {
        BlockRotEv e; e.time = cur; e.ax = ClampD(cx, 0.0, 1.0); e.ay = ClampD(cy, 0.0, 1.0); e.rot = 0; e.ease = 0;
        g.chart.blocks[(size_t)bi].rotateEvents.push_back(e);
        std::stable_sort(g.chart.blocks[(size_t)bi].rotateEvents.begin(), g.chart.blocks[(size_t)bi].rotateEvents.end(), RotLess);
        idx = NoiseFindRot(g.chart.blocks[(size_t)bi].rotateEvents, e);
    }
    int evs[3] = { nu.evSel[0], nu.evSel[1], nu.evSel[2] };
    evs[t] = idx;
    NoiseAfterEdit(bi, evs, kNoiseEvShort[t]);
}

static void NoiseEvDup(int t) {
    int bi = NoiseCurBlock();
    if (bi < 0) return;
    int sel = (int)SendMessageW(nu.evList[t], LB_GETCURSEL, 0, 0);
    if (sel < 0) { MessageBoxW(nu.wnd, L"请先在事件列表里选中一条事件。", L"噪域事件", MB_OK | MB_ICONINFORMATION); return; }
    BlockArea& a = g.chart.blocks[(size_t)bi];
    double cur = NoiseCurChartSec();
    int idx = -1;
    PushUndo(L"克隆噪域事件到当前帧");
    if (t == 0) {
        if (sel >= (int)a.moveEvents.size()) return;
        BlockMoveEv e = a.moveEvents[(size_t)sel]; e.time = cur;
        a.moveEvents.push_back(e); std::stable_sort(a.moveEvents.begin(), a.moveEvents.end(), MoveLess);
        idx = NoiseFindMove(a.moveEvents, e);
    } else if (t == 1) {
        if (sel >= (int)a.scaleEvents.size()) return;
        BlockScaleEv e = a.scaleEvents[(size_t)sel]; e.time = cur;
        a.scaleEvents.push_back(e); std::stable_sort(a.scaleEvents.begin(), a.scaleEvents.end(), ScaleLess);
        idx = NoiseFindScale(a.scaleEvents, e);
    } else {
        if (sel >= (int)a.rotateEvents.size()) return;
        BlockRotEv e = a.rotateEvents[(size_t)sel]; e.time = cur;
        a.rotateEvents.push_back(e); std::stable_sort(a.rotateEvents.begin(), a.rotateEvents.end(), RotLess);
        idx = NoiseFindRot(a.rotateEvents, e);
    }
    int evs[3] = { nu.evSel[0], nu.evSel[1], nu.evSel[2] };
    evs[t] = idx;
    NoiseAfterEdit(bi, evs, L"已克隆噪域事件到当前帧");
}

static void NoiseEvDel(int t) {
    int bi = NoiseCurBlock();
    if (bi < 0) return;
    int sel = (int)SendMessageW(nu.evList[t], LB_GETCURSEL, 0, 0);
    if (sel < 0) return;
    BlockArea& a = g.chart.blocks[(size_t)bi];
    PushUndo(L"删除噪域事件");
    int cntAfter = 0;
    if (t == 0 && sel < (int)a.moveEvents.size()) { a.moveEvents.erase(a.moveEvents.begin() + sel); cntAfter = (int)a.moveEvents.size(); }
    else if (t == 1 && sel < (int)a.scaleEvents.size()) { a.scaleEvents.erase(a.scaleEvents.begin() + sel); cntAfter = (int)a.scaleEvents.size(); }
    else if (t == 2 && sel < (int)a.rotateEvents.size()) { a.rotateEvents.erase(a.rotateEvents.begin() + sel); cntAfter = (int)a.rotateEvents.size(); }
    int evs[3] = { nu.evSel[0], nu.evSel[1], nu.evSel[2] };
    evs[t] = cntAfter > 0 ? std::min(sel, cntAfter - 1) : -1;
    NoiseAfterEdit(bi, evs, L"已删除噪域事件");
}

static void NoiseEvApply(int t) {
    int bi = NoiseCurBlock();
    if (bi < 0) return;
    int sel = (int)SendMessageW(nu.evList[t], LB_GETCURSEL, 0, 0);
    if (sel < 0) {
        MessageBoxW(nu.wnd, L"请先在左边的事件列表里选中一条事件再应用。", L"噪域事件", MB_OK | MB_ICONINFORMATION);
        return;
    }
    BlockArea a = g.chart.blocks[(size_t)bi];
    int idx = -1;
    if (t == 0) {
        if (sel >= (int)a.moveEvents.size()) return;
        BlockMoveEv e = a.moveEvents[(size_t)sel];
        e.time = NoiseEditD(nu.evEd[t][0], e.time);
        e.x = ClampD(NoiseEditD(nu.evEd[t][1], e.x), 0.0, 1.0);
        e.y = ClampD(NoiseEditD(nu.evEd[t][2], e.y), 0.0, 1.0);
        e.easeX = ClampI(NoiseEditI(nu.evEd[t][3], e.easeX), 0, 29);
        e.easeY = ClampI(NoiseEditI(nu.evEd[t][4], e.easeY), 0, 29);
        if (e.time < 0) e.time = 0;
        PushUndo(L"修改噪域移动事件");
        a.moveEvents[(size_t)sel] = e;
        std::stable_sort(a.moveEvents.begin(), a.moveEvents.end(), MoveLess);
        idx = NoiseFindMove(a.moveEvents, e);
    } else if (t == 1) {
        if (sel >= (int)a.scaleEvents.size()) return;
        BlockScaleEv e = a.scaleEvents[(size_t)sel];
        e.time = NoiseEditD(nu.evEd[t][0], e.time);
        e.ax = ClampD(NoiseEditD(nu.evEd[t][1], e.ax), 0.0, 1.0);
        e.ay = ClampD(NoiseEditD(nu.evEd[t][2], e.ay), 0.0, 1.0);
        e.sx = NoiseEditD(nu.evEd[t][3], e.sx);
        e.sy = NoiseEditD(nu.evEd[t][4], e.sy);
        e.easeX = ClampI(NoiseEditI(nu.evEd[t][5], e.easeX), 0, 29);
        e.easeY = ClampI(NoiseEditI(nu.evEd[t][6], e.easeY), 0, 29);
        if (e.time < 0) e.time = 0;
        PushUndo(L"修改噪域缩放事件");
        a.scaleEvents[(size_t)sel] = e;
        std::stable_sort(a.scaleEvents.begin(), a.scaleEvents.end(), ScaleLess);
        idx = NoiseFindScale(a.scaleEvents, e);
    } else {
        if (sel >= (int)a.rotateEvents.size()) return;
        BlockRotEv e = a.rotateEvents[(size_t)sel];
        e.time = NoiseEditD(nu.evEd[t][0], e.time);
        e.ax = ClampD(NoiseEditD(nu.evEd[t][1], e.ax), 0.0, 1.0);
        e.ay = ClampD(NoiseEditD(nu.evEd[t][2], e.ay), 0.0, 1.0);
        e.rot = NoiseEditD(nu.evEd[t][3], e.rot);
        e.ease = ClampI(NoiseEditI(nu.evEd[t][4], e.ease), 0, 29);
        if (e.time < 0) e.time = 0;
        PushUndo(L"修改噪域旋转事件");
        a.rotateEvents[(size_t)sel] = e;
        std::stable_sort(a.rotateEvents.begin(), a.rotateEvents.end(), RotLess);
        idx = NoiseFindRot(a.rotateEvents, e);
    }
    g.chart.blocks[(size_t)bi] = a;
    int evs[3] = { nu.evSel[0], nu.evSel[1], nu.evSel[2] };
    evs[t] = idx;
    NoiseAfterEdit(bi, evs, L"已应用噪域事件");
}

static void NoiseEvJump(int t) {
    int bi = NoiseCurBlock();
    int sel = (int)SendMessageW(nu.evList[t], LB_GETCURSEL, 0, 0);
    if (bi < 0 || sel < 0) return;
    const BlockArea& a = g.chart.blocks[(size_t)bi];
    double tm = 0;
    if (t == 0 && sel < (int)a.moveEvents.size()) tm = a.moveEvents[(size_t)sel].time;
    else if (t == 1 && sel < (int)a.scaleEvents.size()) tm = a.scaleEvents[(size_t)sel].time;
    else if (t == 2 && sel < (int)a.rotateEvents.size()) tm = a.rotateEvents[(size_t)sel].time;
    else return;
    NoiseSeekSec(tm);
}

// ---- 窗口控件（暗色主题：自绘列表卡片 / 自绘按钮 / 暗色输入框）----
enum {
    NUI_ST_LEFT_HDR = 2300, NUI_ST_BASE_HDR, NUI_ST_EV_HDR,
    NUI_ST_EVCOL0, NUI_ST_EVCOL1, NUI_ST_EVCOL2,
    NUI_ST_NOTE, NUI_ST_INF
};
static const COLORREF NC_BG     = RGB(13, 18, 28);
static const COLORREF NC_EDIT   = RGB(9, 13, 21);
static const COLORREF NC_LIST   = RGB(18, 25, 37);
static const COLORREF NC_BORDER = RGB(48, 64, 86);
static const COLORREF NC_ACCENT = RGB(255, 198, 84);
static const COLORREF NC_BLUE   = RGB(128, 204, 255);

static HWND NoiseAddLabel(HWND p, int id, const wchar_t* text, int x, int y, int w, int h,
                          bool bold = false, bool rightAlign = false) {
    DWORD st = WS_CHILD | WS_VISIBLE | (rightAlign ? SS_RIGHT : SS_LEFT);
    HWND c = CreateWindowExW(0, L"STATIC", text, st, x, y, w, h, p,
                             (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    if (c) SendMessageW(c, WM_SETFONT, (WPARAM)((bold && nu.fontB) ? nu.fontB : nu.font), TRUE);
    return c;
}
static HWND NoiseAddEdit(HWND p, int id, int x, int y, int w, int h) {
    HWND c = CreateWindowExW(0, L"EDIT", L"",
                             WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP,
                             x, y, w, h, p, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    if (c) SendMessageW(c, WM_SETFONT, (WPARAM)nu.font, TRUE);
    return c;
}
static HWND NoiseAddBtn(HWND p, int id, const wchar_t* text, int x, int y, int w, int h) {
    HWND c = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                             x, y, w, h, p, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    if (c) SendMessageW(c, WM_SETFONT, (WPARAM)nu.font, TRUE);
    return c;
}
static HWND NoiseAddList(HWND p, int id, int x, int y, int w, int h) {
    HWND c = CreateWindowExW(0, L"LISTBOX", L"",
                             WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT |
                             LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | WS_TABSTOP,
                             x, y, w, h, p, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    if (c) SendMessageW(c, WM_SETFONT, (WPARAM)nu.font, TRUE);
    return c;
}

enum { NBK_NORMAL = 0, NBK_ADD, NBK_PRIMARY, NBK_DANGER, NBK_SEEK, NBK_TOGGLE };
static int NoiseBtnKind(int id) {
    if (id == NUI_BLOCK_CHK) return NBK_TOGGLE;
    if (id == NUI_BLOCK_DEL) return NBK_DANGER;
    if (id == NUI_BLOCK_NEW) return NBK_ADD;
    if (id == NUI_BLOCK_APPLY) return NBK_PRIMARY;
    if (id >= NUI_BLOCK_JAPPEAR && id <= NUI_BLOCK_JDISAPPEAR) return NBK_SEEK;
    if (id >= NUI_BLOCK_SETAPPEAR && id <= NUI_BLOCK_SETDISAPPEAR) return NBK_SEEK;
    if (id >= NUI_EV_BASE && id < NUI_EV_BASE + 3 * NUI_EV_STRIDE) {
        int sub = (id - NUI_EV_BASE) % NUI_EV_STRIDE;
        if (sub == 1) return NBK_ADD;
        if (sub == 2) return NBK_NORMAL;
        if (sub == 3) return NBK_DANGER;
        if (sub == 4) return NBK_PRIMARY;
    }
    return NBK_NORMAL;
}

static void NoiseDrawButton(const DRAWITEMSTRUCT* dis) {
    HDC dc = dis->hDC;
    RECT rc = dis->rcItem;
    int id = (int)dis->CtlID;
    int kind = NoiseBtnKind(id);
    bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    COLORREF fill = RGB(30, 40, 56), border = RGB(58, 76, 100), text = RGB(212, 224, 242);
    if (kind == NBK_ADD) { fill = RGB(24, 48, 74); border = RGB(54, 108, 156); text = RGB(170, 224, 255); }
    else if (kind == NBK_PRIMARY) { fill = RGB(232, 178, 64); border = RGB(255, 210, 116); text = RGB(22, 25, 32); }
    else if (kind == NBK_DANGER) { fill = RGB(54, 26, 32); border = RGB(118, 56, 64); text = RGB(255, 154, 154); }
    else if (kind == NBK_SEEK) { fill = RGB(22, 30, 44); border = RGB(44, 58, 78); text = RGB(174, 192, 216); }
    else if (kind == NBK_TOGGLE) {
        if (nu.subOn) { fill = RGB(70, 48, 20); border = RGB(232, 178, 64); text = RGB(255, 216, 136); }
        else { fill = RGB(22, 30, 44); border = RGB(50, 64, 86); text = RGB(158, 176, 200); }
    }
    if (pressed) {
        if (kind == NBK_PRIMARY) { fill = RGB(198, 148, 48); border = RGB(255, 210, 116); }
        else if (kind == NBK_DANGER) { fill = RGB(76, 34, 42); }
        else if (kind == NBK_TOGGLE && nu.subOn) { fill = RGB(88, 62, 28); }
        else { fill = RGB(38, 52, 72); }
    }
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
    RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, 8, 8);
    SelectObject(dc, ob); SelectObject(dc, op);
    DeleteObject(br); DeleteObject(pen);

    wchar_t txt[256];
    GetWindowTextW(dis->hwndItem, txt, 256);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, text);
    HFONT of = (HFONT)SelectObject(dc, nu.font);
    RECT tr = rc;
    tr.left += 4; tr.right -= 4;
    if (pressed) OffsetRect(&tr, 0, 1);
    DrawTextW(dc, txt, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, of);
}

static void NoiseDrawListItem(const DRAWITEMSTRUCT* dis) {
    HDC dc = dis->hDC;
    RECT rc = dis->rcItem;
    bool sel = (dis->itemState & ODS_SELECTED) != 0;
    bool isBlock = (dis->CtlID == NUI_BLOCK_LIST);
    COLORREF fill = sel ? RGB(34, 52, 78) : (((dis->itemID & 1) == 0) ? RGB(20, 28, 42) : RGB(17, 24, 36));
    HBRUSH br = CreateSolidBrush(fill);
    FillRect(dc, &rc, br);
    DeleteObject(br);
    if (sel) {
        RECT bar = { rc.left, rc.top, rc.left + 4, rc.bottom };
        HBRUSH ab = CreateSolidBrush(isBlock ? NC_ACCENT : NC_BLUE);
        FillRect(dc, &bar, ab);
        DeleteObject(ab);
    }
    RECT sep = { rc.left + 8, rc.bottom - 1, rc.right - 8, rc.bottom };
    HBRUSH sb = CreateSolidBrush(RGB(34, 46, 64));
    FillRect(dc, &sep, sb);
    DeleteObject(sb);

    wchar_t buf[512];
    buf[0] = 0;
    SendMessageW(dis->hwndItem, LB_GETTEXT, (WPARAM)dis->itemID, (LPARAM)buf);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, sel ? RGB(246, 250, 255) : RGB(204, 218, 236));
    HFONT of = (HFONT)SelectObject(dc, nu.font);
    RECT tr = { rc.left + 14, rc.top + (isBlock ? 5 : 4), rc.right - 10, rc.bottom - 2 };
    DrawTextW(dc, buf, -1, &tr, DT_LEFT | DT_TOP | DT_NOPREFIX | DT_NOFULLWIDTHCHARBREAK);
    SelectObject(dc, of);
}

static void NoiseDrawBorderRect(HDC dc, RECT r) {
    HBRUSH br = CreateSolidBrush(NC_BORDER);
    RECT t;
    t = r; t.bottom = r.top + 1; FillRect(dc, &t, br);
    t = r; t.top = r.bottom - 1; FillRect(dc, &t, br);
    t = r; t.right = r.left + 1; FillRect(dc, &t, br);
    t = r; t.left = r.right - 1; FillRect(dc, &t, br);
    DeleteObject(br);
}

static void NoiseCreateControls(HWND wnd) {
    // ---- 左栏：噪域卡片列表与操作 ----
    NoiseAddLabel(wnd, NUI_ST_LEFT_HDR, L"噪域列表  ·  双击卡片跳到出现时间", 16, 10, 372, 22, true);
    nu.blkList = NoiseAddList(wnd, NUI_BLOCK_LIST, 16, 36, 372, 344);
    SendMessageW(nu.blkList, LB_SETITEMHEIGHT, 0, (LPARAM)66);

    int bw3 = (372 - 8) / 3;
    NoiseAddBtn(wnd, NUI_BLOCK_NEW, L"＋ 新建噪域", 16, 386, bw3, 30);
    NoiseAddBtn(wnd, NUI_BLOCK_DUP, L"复制到当前", 16 + bw3 + 4, 386, bw3, 30);
    NoiseAddBtn(wnd, NUI_BLOCK_DEL, L"删除噪域", 16 + (bw3 + 4) * 2, 386, bw3, 30);

    NoiseAddLabel(wnd, NUI_ST_NOTE, L"跳转到时间", 16, 424, 372, 18);
    int bw4 = (372 - 12) / 4;
    NoiseAddBtn(wnd, NUI_BLOCK_JAPPEAR, L"▶ 出现", 16, 442, bw4, 26);
    NoiseAddBtn(wnd, NUI_BLOCK_JENABLE, L"▶ 激活", 16 + (bw4 + 4), 442, bw4, 26);
    NoiseAddBtn(wnd, NUI_BLOCK_JDISABLE, L"▶ 停止", 16 + (bw4 + 4) * 2, 442, bw4, 26);
    NoiseAddBtn(wnd, NUI_BLOCK_JDISAPPEAR, L"▶ 消失", 16 + (bw4 + 4) * 3, 442, bw4, 26);

    NoiseAddLabel(wnd, NUI_ST_NOTE, L"把时间设为当前播放帧", 16, 476, 372, 18);
    NoiseAddBtn(wnd, NUI_BLOCK_SETAPPEAR, L"出现=当前", 16, 494, bw4, 26);
    NoiseAddBtn(wnd, NUI_BLOCK_SETENABLE, L"激活=当前", 16 + (bw4 + 4), 494, bw4, 26);
    NoiseAddBtn(wnd, NUI_BLOCK_SETDISABLE, L"停止=当前", 16 + (bw4 + 4) * 2, 494, bw4, 26);
    NoiseAddBtn(wnd, NUI_BLOCK_SETDISAPPEAR, L"消失=当前", 16 + (bw4 + 4) * 3, 494, bw4, 26);

    NoiseAddLabel(wnd, NUI_ST_NOTE,
        L"说明：时间单位为秒（1 帧 = 0.001 秒）\n· 停止/消失填 1000000000 表示 ∞\n· 事件多条时，相邻按后一条的缓动过渡\n· 双击列表跳到对应时间\n· 修改可用 Ctrl+Z / Ctrl+Y 撤销重做",
        16, 530, 372, 104);

    // ---- 右上：基础属性 ----
    NoiseAddLabel(wnd, NUI_ST_BASE_HDR, L"基础属性", 412, 10, 200, 22, true);
    NoiseAddLabel(wnd, NUI_ST_INF, L"坐标 0~1 归一化  ·  时间单位：秒  ·  ∞ 填 1000000000", 690, 13, 514, 18, false, true);
    static const wchar_t* baseLabels[8] = {
        L"左下 X", L"左下 Y", L"右上 X", L"右上 Y",
        L"出现时间 (s)", L"激活时间 (s)", L"停止时间 (s)", L"消失时间 (s)"
    };
    for (int i = 0; i < 8; i++) {
        int col = i % 4, row = i / 4;
        int cx = 412 + col * 200;
        int ly = row == 0 ? 38 : 90;
        int ey = row == 0 ? 56 : 108;
        NoiseAddLabel(wnd, 0, baseLabels[i], cx, ly, 190, 18);
        nu.edBase[i] = NoiseAddEdit(wnd, NUI_BASE_EDIT0 + i, cx, ey, 190, 26);
    }
    nu.btnSub = NoiseAddBtn(wnd, NUI_BLOCK_CHK, L"反转噪域 isSubtract：关", 412, 142, 236, 30);
    NoiseAddBtn(wnd, NUI_BLOCK_APPLY, L"应用基础属性", 982, 142, 220, 30);

    // ---- 右下：三类动画事件 ----
    NoiseAddLabel(wnd, NUI_ST_EV_HDR, L"噪域动画事件", 412, 180, 210, 22, true);
    NoiseAddLabel(wnd, NUI_ST_INF, L"每栏独立：＋当前帧 / 克隆 / 删除，改完点应用  ·  双击列表跳到事件时间", 620, 183, 584, 18, false, true);
    for (int t = 0; t < 3; t++) {
        int cx = 412 + t * 269;
        int base = NUI_EV_BASE + t * NUI_EV_STRIDE;
        NoiseAddLabel(wnd, NUI_ST_EVCOL0 + t, kNoiseEvNames[t], cx, 206, 254, 20, true);
        nu.evList[t] = NoiseAddList(wnd, base, cx, 228, 254, 134);
        SendMessageW(nu.evList[t], LB_SETITEMHEIGHT, 0, (LPARAM)44);
        NoiseAddBtn(wnd, base + 1, L"＋ 当前帧", cx, 366, 106, 26);
        NoiseAddBtn(wnd, base + 2, L"克隆", cx + 112, 366, 68, 26);
        NoiseAddBtn(wnd, base + 3, L"删除", cx + 186, 366, 68, 26);
        for (int j = 0; j < kNoiseEvFieldCount[t]; j++) {
            int fy = 396 + j * 28;
            NoiseAddLabel(wnd, 0, kNoiseEvFieldLabels[t][j], cx, fy + 5, 64, 18);
            nu.evEd[t][j] = NoiseAddEdit(wnd, base + 10 + j, cx + 68, fy, 186, 24);
        }
        NoiseAddBtn(wnd, base + 4, t == 0 ? L"应用移动事件" : (t == 1 ? L"应用缩放事件" : L"应用旋转事件"), cx, 606, 254, 30);
    }
}

static void NoiseOnBlockSelChanged() {
    if (nu.loading) return;
    int sel = (int)SendMessageW(nu.blkList, LB_GETCURSEL, 0, 0);
    if (sel < 0 || sel >= (int)g.chart.blocks.size()) return;
    g.chart.curBlock = sel;
    for (int t = 0; t < 3; t++) nu.evSel[t] = -1;
    NoiseLoadBaseFields(sel);
    NoisePopulateEvents(nullptr);
}

static LRESULT CALLBACK NoiseWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        HWND ctl = (HWND)lp;
        int id = ctl ? GetDlgCtrlID(ctl) : 0;
        SetBkMode(dc, TRANSPARENT);
        if (id == NUI_ST_LEFT_HDR || id == NUI_ST_BASE_HDR || id == NUI_ST_EV_HDR)
            SetTextColor(dc, NC_ACCENT);
        else if (id >= NUI_ST_EVCOL0 && id <= NUI_ST_EVCOL2)
            SetTextColor(dc, NC_BLUE);
        else if (id == NUI_ST_NOTE || id == NUI_ST_INF)
            SetTextColor(dc, RGB(132, 152, 178));
        else
            SetTextColor(dc, RGB(178, 194, 216));
        return (LRESULT)(nu.brBg ? nu.brBg : GetStockObject(BLACK_BRUSH));
    }
    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)wp;
        SetTextColor(dc, RGB(232, 240, 250));
        SetBkColor(dc, NC_EDIT);
        return (LRESULT)(nu.brEdit ? nu.brEdit : GetStockObject(BLACK_BRUSH));
    }
    case WM_CTLCOLORLISTBOX: {
        HDC dc = (HDC)wp;
        SetTextColor(dc, RGB(220, 230, 244));
        SetBkColor(dc, NC_LIST);
        return (LRESULT)(nu.brList ? nu.brList : GetStockObject(BLACK_BRUSH));
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT cr;
        GetClientRect(hwnd, &cr);
        HBRUSH bg = nu.brBg ? nu.brBg : (HBRUSH)GetStockObject(BLACK_BRUSH);
        FillRect(dc, &cr, bg);
        RECT lr = { 15, 35, 389, 381 };
        NoiseDrawBorderRect(dc, lr);
        for (int t = 0; t < 3; t++) {
            int cx = 412 + t * 269;
            RECT er = { cx - 1, 227, cx + 255, 363 };
            NoiseDrawBorderRect(dc, er);
        }
        // 左右分栏的细竖线
        RECT vl = { 401, 12, 402, 642 };
        HBRUSH vb = CreateSolidBrush(RGB(34, 46, 64));
        FillRect(dc, &vl, vb);
        DeleteObject(vb);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT* dis = (DRAWITEMSTRUCT*)lp;
        if (!dis) break;
        int id = (int)dis->CtlID;
        if (dis->CtlType == ODT_BUTTON) { NoiseDrawButton(dis); return TRUE; }
        if (id == NUI_BLOCK_LIST || (id >= NUI_EV_BASE && id < NUI_EV_BASE + 3 * NUI_EV_STRIDE &&
                                     ((id - NUI_EV_BASE) % NUI_EV_STRIDE) == 0)) {
            NoiseDrawListItem(dis);
            return TRUE;
        }
        break;
    }
    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT* m = (MEASUREITEMSTRUCT*)lp;
        if (m) {
            if (m->CtlID == NUI_BLOCK_LIST) { m->itemHeight = 66; return TRUE; }
            if (m->CtlID >= NUI_EV_BASE && m->CtlID < NUI_EV_BASE + 3 * NUI_EV_STRIDE &&
                ((m->CtlID - NUI_EV_BASE) % NUI_EV_STRIDE) == 0) { m->itemHeight = 44; return TRUE; }
        }
        break;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp), code = HIWORD(wp);
        if (id == NUI_BLOCK_LIST) {
            if (code == LBN_SELCHANGE) { NoiseOnBlockSelChanged(); return 0; }
            if (code == LBN_DBLCLK) {
                int sel = (int)SendMessageW(nu.blkList, LB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel < (int)g.chart.blocks.size()) { g.chart.curBlock = sel; NoiseSeekSec(g.chart.blocks[(size_t)sel].appearTime); }
                return 0;
            }
        }
        if (id >= NUI_EV_BASE && id < NUI_EV_BASE + 3 * NUI_EV_STRIDE) {
            int rel = id - NUI_EV_BASE;
            int t = rel / NUI_EV_STRIDE;
            int sub = rel % NUI_EV_STRIDE;
            if (sub == 0) {
                if (code == LBN_SELCHANGE) { NoiseLoadEventFields(t); return 0; }
                if (code == LBN_DBLCLK) { NoiseLoadEventFields(t); NoiseEvJump(t); return 0; }
            }
        }
        if (code == BN_CLICKED) {
            if (id == NUI_BLOCK_NEW) { NoiseNewBlock(); return 0; }
            if (id == NUI_BLOCK_DUP) { NoiseDupBlock(); return 0; }
            if (id == NUI_BLOCK_DEL) { NoiseDelBlock(); return 0; }
            if (id == NUI_BLOCK_APPLY) { NoiseApplyBase(); return 0; }
            if (id == NUI_BLOCK_CHK) {
                nu.subOn = !nu.subOn;
                if (nu.btnSub) {
                    SetWindowTextW(nu.btnSub, nu.subOn ? L"反转噪域 isSubtract：开" : L"反转噪域 isSubtract：关");
                    InvalidateRect(nu.btnSub, nullptr, TRUE);
                }
                return 0;
            }
            if (id >= NUI_BLOCK_JAPPEAR && id <= NUI_BLOCK_JDISAPPEAR) {
                int bi = NoiseCurBlock();
                if (bi < 0) return 0;
                const BlockArea& a = g.chart.blocks[(size_t)bi];
                double t = (id == NUI_BLOCK_JAPPEAR) ? a.appearTime : (id == NUI_BLOCK_JENABLE ? a.enableTime : (id == NUI_BLOCK_JDISABLE ? a.disableTime : a.disappearTime));
                NoiseSeekSec(t);
                return 0;
            }
            if (id >= NUI_BLOCK_SETAPPEAR && id <= NUI_BLOCK_SETDISAPPEAR) {
                double cur = NoiseCurChartSec();
                int fld = 4 + (id - NUI_BLOCK_SETAPPEAR);
                NoiseSetBaseTimeField(fld, cur);
                return 0;
            }
            if (id >= NUI_EV_BASE && id < NUI_EV_BASE + 3 * NUI_EV_STRIDE) {
                int rel = id - NUI_EV_BASE;
                int t = rel / NUI_EV_STRIDE;
                int sub = rel % NUI_EV_STRIDE;
                if (sub == 1) { NoiseEvAdd(t); return 0; }
                if (sub == 2) { NoiseEvDup(t); return 0; }
                if (sub == 3) { NoiseEvDel(t); return 0; }
                if (sub == 4) { NoiseEvApply(t); return 0; }
            }
        }
        break;
    }
    case WM_KEYDOWN: {
        if ((GetKeyState(VK_CONTROL) & 0x8000) && wp == 'Z') { Undo(); return 0; }
        if ((GetKeyState(VK_CONTROL) & 0x8000) && wp == 'Y') { Redo(); return 0; }
        if (wp == VK_ESCAPE) { DestroyWindow(hwnd); return 0; }
        break;
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        nu.wnd = nullptr;
        nu.blkList = nullptr;
        nu.btnSub = nullptr;
        for (int i = 0; i < 8; i++) nu.edBase[i] = nullptr;
        for (int t = 0; t < 3; t++) {
            nu.evList[t] = nullptr;
            nu.evSel[t] = -1;
            for (int j = 0; j < 7; j++) nu.evEd[t][j] = nullptr;
        }
        if (nu.font) { DeleteObject(nu.font); nu.font = nullptr; }
        if (nu.fontB) { DeleteObject(nu.fontB); nu.fontB = nullptr; }
        if (g.hwnd) SetFocus(g.hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void CloseNoiseWindow() {
    if (nu.wnd && IsWindow(nu.wnd)) DestroyWindow(nu.wnd);
    nu.wnd = nullptr;
}

void CmdOpenNoiseDialog() {
    if (g.activeBox) CommitBox();
    if (nu.wnd && IsWindow(nu.wnd)) { ShowWindow(nu.wnd, SW_SHOW); SetForegroundWindow(nu.wnd); NoiseReloadAll(-1, nullptr); nu.syncedRev = g.chartRev; return; }
    if (!nu.brBg) nu.brBg = CreateSolidBrush(NC_BG);
    if (!nu.brEdit) nu.brEdit = CreateSolidBrush(NC_EDIT);
    if (!nu.brList) nu.brList = CreateSolidBrush(NC_LIST);
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = NoiseWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, (LPCWSTR)(ULONG_PTR)IDC_ARROW);
        wc.hbrBackground = nu.brBg;
        wc.lpszClassName = L"PhiraEditorNoiseEventWnd";
        RegisterClassExW(&wc);
        registered = true;
    }
    nu.font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    nu.fontB = CreateFontW(-15, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    int clientW = 1220, clientH = 654;
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    RECT wr; wr.left = 0; wr.top = 0; wr.right = clientW; wr.bottom = clientH;
    AdjustWindowRectEx(&wr, style, FALSE, WS_EX_TOOLWINDOW);
    int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    int wx = 0, wy = 0;
    if (g.hwnd) {
        RECT mr; GetWindowRect(g.hwnd, &mr);
        wx = mr.left + (mr.right - mr.left - ww) / 2;
        wy = mr.top + (mr.bottom - mr.top - wh) / 2;
    }
    if (wx < 0) wx = 0;
    if (wy < 0) wy = 0;
    nu.wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_DLGMODALFRAME, L"PhiraEditorNoiseEventWnd",
                             L"噪域事件模块 — Phigros blockAreaList", style, wx, wy, ww, wh,
                             g.hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!nu.wnd) {
        if (nu.font) { DeleteObject(nu.font); nu.font = nullptr; }
        if (nu.fontB) { DeleteObject(nu.fontB); nu.fontB = nullptr; }
        return;
    }
    NoiseCreateControls(nu.wnd);
    NoiseReloadAll(NoiseCurBlock(), nullptr);
    nu.syncedRev = g.chartRev;
    ShowWindow(nu.wnd, SW_SHOW);
    UpdateWindow(nu.wnd);
    SetForegroundWindow(nu.wnd);
    if (nu.blkList) SetFocus(nu.blkList);
}

void CmdOpenMetaDialog() {
    if (g.activeBox) CommitBox();
    // v18：暂存封面 / 游玩背景选择；取消对话框时丢弃
    g.metaCoverPath = g.chart.illustPath;
    g.metaCoverName = g.chart.illustName.empty() ? std::wstring(kDefaultPictureName) : g.chart.illustName;
    g.metaBgPath = g.chart.bgPath;
    g.metaBgName = g.chart.bgName.empty() ? std::wstring(kDefaultPictureName) : g.chart.bgName;
    OpenModal(M_META, L"谱面信息");
}

void CmdOpenBpmDialog() {
    if (g.activeBox) CommitBox();
    g.bpmEdit = g.chart.bpms;
    g.modalInt = 0;
    OpenModal(M_BPM, L"BPM 列表");
}

void CmdOpenFitDialog() {
    if (g.activeBox) CommitBox();
    OpenModal(M_FIT, L"曲线导出拟合精度（标准 chart.json）");
}
void CmdOpenHelp() { if (g.activeBox) CommitBox(); OpenModal(M_HELP, L"PhiraEditor 使用帮助"); }

// ---------------------------------------------------------------- 关键帧（采音帧）列表
// 做谱时可以用来对齐音符的音头帧；只在打开这个列表时才统一分析音频，平时不计算。
static HFONT g_keyFont = nullptr;
static HBRUSH g_keyBg = nullptr;
static HBRUSH g_keyListBg = nullptr;

static void JumpToKeyFrame(int idx) {
    if (idx < 0 || idx >= (int)g.keyFrames.size()) return;
    int f = g.keyFrames[(size_t)idx].frame;
    if (f < 0) f = 0;
    SetFrame(f, true);
    Refresh();
    if (g.hwnd) SetForegroundWindow(g.hwnd);
}

// 焦点在 ListBox 上时 Enter 不会冒泡到父窗口，子类化直接接住
static WNDPROC g_keyListOldProc = nullptr;
static LRESULT CALLBACK KeyListSubProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_KEYDOWN) {
        if (wp == VK_RETURN) {
            int sel = (int)SendMessageW(h, LB_GETCURSEL, 0, 0);
            JumpToKeyFrame(sel);
            return 0;
        }
        if (wp == VK_ESCAPE) { HWND p = GetParent(h); if (p) DestroyWindow(p); return 0; }
    }
    return CallWindowProcW(g_keyListOldProc, h, msg, wp, lp);
}

static LRESULT CALLBACK KeyFrameWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_SIZE: {
        int W = LOWORD(lp), H = HIWORD(lp);
        if (g.keyList) MoveWindow(g.keyList, 8, 8, W - 16, H - 16, TRUE);
        return 0;
    }
    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT* mis = (MEASUREITEMSTRUCT*)lp;
        if (mis && mis->CtlID == 101) { mis->itemHeight = 24; return TRUE; }
        break;
    }
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT* dis = (const DRAWITEMSTRUCT*)lp;
        if (dis && dis->CtlID == 101) {
            HDC dc = dis->hDC;
            RECT rr = dis->rcItem;
            bool sel = (dis->itemState & ODS_SELECTED) != 0;
            SetDCBrushColor(dc, sel ? RGB(36, 70, 110) : RGB(18, 24, 34));
            FillRect(dc, &rr, (HBRUSH)GetStockObject(DC_BRUSH));
            int idx = (int)dis->itemID;
            if (idx >= 0 && idx < (int)g.keyFrames.size()) {
                const KeyFrameInfo& k = g.keyFrames[(size_t)idx];
                wchar_t buf[256];
                float kp = 0.0f;
                if (k.frame >= 0 && k.frame < (int)g.kfCache.prob.size()) kp = g.kfCache.prob[(size_t)k.frame];
                swprintf(buf, 256, L"第 %d 个    帧 %d    强度 %.3f",
                         idx + 1, k.frame, kp);
                SetBkMode(dc, TRANSPARENT);
                SetTextColor(dc, sel ? RGB(255, 255, 255) : RGB(220, 232, 244));
                HFONT old = (HFONT)SelectObject(dc, g_keyFont ? g_keyFont : GetStockObject(DEFAULT_GUI_FONT));
                RECT tr = rr; tr.left += 6; tr.right -= 4;
                DrawTextW(dc, buf, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                SelectObject(dc, old);
            }
            return TRUE;
        }
        break;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        SetTextColor(dc, RGB(200, 214, 230));
        SetBkMode(dc, TRANSPARENT);
        return (LRESULT)(g_keyBg ? g_keyBg : GetStockObject(BLACK_BRUSH));
    }
    case WM_CTLCOLORLISTBOX: {
        HDC dc = (HDC)wp;
        SetTextColor(dc, RGB(220, 232, 244));
        SetBkColor(dc, RGB(18, 24, 34));
        return (LRESULT)(g_keyListBg ? g_keyListBg : GetStockObject(BLACK_BRUSH));
    }
    case WM_COMMAND: {
        int id = LOWORD(wp), code = HIWORD(wp);
        if (id == 101 && code == LBN_DBLCLK) {
            int sel = g.keyList ? (int)SendMessageW(g.keyList, LB_GETCURSEL, 0, 0) : -1;
            JumpToKeyFrame(sel);
            return 0;
        }
        break;
    }
    case WM_KEYDOWN: {
        if (wp == VK_RETURN) {
            int sel = g.keyList ? (int)SendMessageW(g.keyList, LB_GETCURSEL, 0, 0) : -1;
            JumpToKeyFrame(sel);
            return 0;
        }
        if (wp == VK_ESCAPE) { DestroyWindow(hwnd); return 0; }
        break;
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        g.keyWnd = nullptr;
        g.keyList = nullptr;
        if (g_keyFont) { DeleteObject(g_keyFont); g_keyFont = nullptr; }
        if (g.hwnd) SetFocus(g.hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void CloseKeyFrameWindow() {
    if (g.keyWnd) DestroyWindow(g.keyWnd);
    g.keyWnd = nullptr; g.keyList = nullptr;
}

// ---- 关键帧后台分析 / 缓存：PEr 与 AAr 共用同一套后台线程与同一份结果 ----
// v12 模型每个目标帧概率只取决于 [t-99, t+99] 的频谱，因此音频修改后：
// 1) 重算每帧 256 频带 q；2) 与上次分析的 hash 比较，找出频谱变化的帧；
// 3) 只重算变化帧及受其 ±99 帧影响的输出帧概率，其余沿用上次结果。
static const float KF_THRESH = 0.495f;
static const int KF_RADIUS = 99;

static int KfCountFrames(int frameCount, int sampleRate) {
    if (sampleRate <= 0 || frameCount <= 0) return 0;
    long long n44 = (sampleRate == 44000) ? (long long)frameCount
                                          : (long long)llround((double)frameCount * 44000.0 / (double)sampleRate);
    int t = (int)((n44 + 43) / 44);
    if (t < 1) t = 1;
    return t;
}

static void KfFrameDims(int* T) {
    *T = KfCountFrames(g.doc.audio.frameCount, g.doc.audio.sampleRate);
}

static float KfRmsDbAtEndFrameIn(const int16_t* pcm, int frameCount, int sampleRate, int channels, int frame) {
    if (!pcm || frameCount <= 0 || sampleRate <= 0 || channels <= 0) return -120.0f;
    long long total = (long long)frameCount * channels;
    long long sr = sampleRate;
    long long end = (long long)floor((double)(frame + 1) * sr / 1000.0);
    long long start = end - (long long)floor(sr * 15.0 / 1000.0);
    if (start < 0) start = 0;
    if (end > (long long)frameCount) end = frameCount;
    if (end <= start) return -120.0f;
    double s = 0.0;
    for (long long i = start; i < end; i++) {
        double m = 0.0;
        for (int c = 0; c < channels; c++) m += pcm[i * channels + c];
        m /= (channels * 32768.0);
        s += m * m;
    }
    double r = sqrt(s / (double)(end - start));
    if (r < 1e-6) r = 1e-6;
    float db = (float)(20.0 * log10(r));
    if (db < -120.0f) db = -120.0f;
    if (db > 0.0f) db = 0.0f;
    return db;
}

static std::vector<KeyFrameInfo> KfBuildEventsFromProb(const std::vector<float>& prob, int T,
                                                       const int16_t* pcm, int frameCount,
                                                       int sampleRate, int channels) {
    std::vector<KeyFrameInfo> events;
    if (T <= 0 || (int)prob.size() < T) return events;
    int i = 0;
    while (i < T) {
        if (prob[(size_t)i] > KF_THRESH) {
            int j = i, best = i;
            float bp = prob[(size_t)i];
            while (j < T && prob[(size_t)j] > KF_THRESH) {
                if (prob[(size_t)j] > bp) { bp = prob[(size_t)j]; best = j; }
                j++;
            }
            KeyFrameInfo k;
            k.frame = best;
            k.timeSec = best / 1000.0;
            k.db = KfRmsDbAtEndFrameIn(pcm, frameCount, sampleRate, channels, best);
            float prev = KfRmsDbAtEndFrameIn(pcm, frameCount, sampleRate, channels, best - 15);
            float jd = k.db - prev;
            if (jd < 0.0f) jd = 0.0f;
            k.jumpDb = jd;
            events.push_back(k);
            i = j;
        } else {
            i++;
        }
    }
    return events;
}

struct KfProgressCtx {
    KeyFrameJob* j;
    int lo, hi;
};

static void __cdecl KfProgressScaled(int done, int total, void* user) {
    KfProgressCtx* ctx = (KfProgressCtx*)user;
    if (!ctx || !ctx->j) return;
    int v = (total > 0) ? (int)((long long)done * (ctx->hi - ctx->lo) / total + ctx->lo) : ctx->hi;
    if (v < ctx->lo) v = ctx->lo;
    if (v > ctx->hi) v = ctx->hi;
    InterlockedExchange(&ctx->j->progress, v);
}

// 每个 1ms PCM 帧（原采样率下的对应样本区间）的内容哈希：只用来判断“哪一帧被改过”，
// 比 FFT 快得多；AAr 删除/添加一个分量通常只会改变当前这一帧的 PCM。
static uint64_t KfHashPcmMsFrame(const int16_t* pcm, int frameCount, int channels, int T, int t) {
    uint64_t h = 1469598103934665603ULL;
    if (!pcm || frameCount <= 0 || channels <= 0 || T <= 0 || t < 0 || t >= T) return h;
    long long a = (long long)t * frameCount / T;
    long long b = (long long)(t + 1) * frameCount / T;
    if (b <= a) b = a + 1;
    if (a > frameCount) a = frameCount;
    if (b > frameCount) b = frameCount;
    size_t i0 = (size_t)a * (size_t)channels;
    size_t i1 = (size_t)b * (size_t)channels;
    for (size_t i = i0; i < i1; i++) {
        h ^= (uint64_t)(uint16_t)pcm[i];
        h *= 1099511628211ULL;
    }
    h ^= (uint64_t)(i1 - i0);
    h *= 1099511628211ULL;
    return h;
}

static DWORD WINAPI KfWorkerThread(LPVOID param) {
    KeyFrameJob* j = (KeyFrameJob*)param;
    KfBandsFn bandsFn = LoadKeyFrameBands();
    KfProbsMaskFn maskFn = LoadKeyFrameProbsMask();
    int T = j->T;
    if (!bandsFn || !maskFn || T <= 0 || j->pcm.empty() ||
        j->frameCount <= 0 || j->sampleRate <= 0 || j->channels <= 0) {
        InterlockedExchange(&j->done, -1);
        if (j->notifyWnd) PostMessageW(j->notifyWnd, WM_APP_KEYFRAME_DONE, 0, 0);
        return 0;
    }

    int baseN = (int)j->prevHash.size();
    if ((int)j->prevProb.size() < baseN) baseN = (int)j->prevProb.size();
    if (baseN > T) baseN = T;
    bool haveQ = (baseN > 0 && (int)j->prevQ.size() == baseN * 256 &&
                  (int)j->prevPcmHash.size() == baseN);
    if (!haveQ) baseN = 0;

    std::vector<uint8_t> q((size_t)T * 256u, 0);
    std::vector<unsigned long long> nh((size_t)T, 0);
    std::vector<unsigned long long> ph((size_t)T, 0);
    std::vector<uint8_t> mask((size_t)T, 0);
    std::vector<float> probs((size_t)T, 0.0f);

    // 0) 逐 1ms 帧 PCM 哈希（很快），确定这次到底改了哪几帧
    for (int t = 0; t < T; t++)
        ph[(size_t)t] = KfHashPcmMsFrame(&j->pcm[0], j->frameCount, j->channels, T, t);
    InterlockedExchange(&j->progress, 10);

    if (baseN > 0) {
        memcpy(&q[0], &j->prevQ[0], (size_t)baseN * 256u);
        for (int t = 0; t < baseN; t++) nh[(size_t)t] = j->prevHash[(size_t)t];
        for (int t = 0; t < baseN; t++) probs[(size_t)t] = j->prevProb[(size_t)t];

        bool anyChanged = false;
        std::vector<uint8_t> qDirty((size_t)T, 0);
        for (int t = 0; t < T; t++) {
            bool changed = (t >= baseN) || (ph[(size_t)t] != j->prevPcmHash[(size_t)t]);
            if (!changed) continue;
            anyChanged = true;
            mask[(size_t)t] = 1;          // 只重算被改动的那一帧目标概率，不做 ±99 邻域扩散
            int a = t - 5; if (a < 0) a = 0;
            for (int k = a; k <= t; k++) qDirty[(size_t)k] = 1; // 短窗 256 点会覆盖前面数帧的 q
        }
        if (!anyChanged) {
            j->newQ.swap(q);
            j->newHash.swap(nh);
            j->newPcmHash.swap(ph);
            j->probs.swap(probs);
            j->noChange = true;
            InterlockedExchange(&j->progress, 1000);
            InterlockedExchange(&j->done, 1);
            if (j->notifyWnd) PostMessageW(j->notifyWnd, WM_APP_KEYFRAME_DONE, 0, 0);
            return 0;
        }

        // 只对受改动 PCM 影响的 q 行重算频带；其余 q 行直接复用上次缓存
        int totalRows = 0;
        for (int t = 0; t < T; t++) if (qDirty[(size_t)t]) totalRows++;
        int doneRows = 0;
        int t = 0;
        while (t < T) {
            if (!qDirty[(size_t)t]) { t++; continue; }
            int a = t, b = t;
            while (b + 1 < T) {
                if (qDirty[(size_t)(b + 1)]) { b++; continue; }
                // 小间隔合并成一次调用，减少 kf_bands 的整曲预处理开销
                int gapEnd = b + 1;
                while (gapEnd < T && gapEnd <= b + 16 && !qDirty[(size_t)gapEnd]) gapEnd++;
                if (gapEnd < T && gapEnd <= b + 16 && qDirty[(size_t)gapEnd]) { b = gapEnd; continue; }
                break;
            }
            KfProgressCtx cbq = { j, 10 + (totalRows > 0 ? (int)((long long)doneRows * 140 / totalRows) : 0), 150 };
            int rq = bandsFn(&j->pcm[0], j->frameCount, j->sampleRate, j->channels,
                             a, b + 1, &q[(size_t)a * 256u], KfProgressScaled, &cbq, &j->cancel);
            if (rq != 0) {
                InterlockedExchange(&j->done, rq == -2 ? -2 : -1);
                if (j->notifyWnd) PostMessageW(j->notifyWnd, WM_APP_KEYFRAME_DONE, 0, 0);
                return 0;
            }
            doneRows += (b - a + 1);
            t = b + 1;
        }
        for (int k = 0; k < T; k++) {
            if (qDirty[(size_t)k]) nh[(size_t)k] = KfHashRow(&q[(size_t)k * 256u], 256);
            else if (k >= baseN) nh[(size_t)k] = KfHashRow(&q[(size_t)k * 256u], 256);
        }
    } else {
        // 首次分析（没有上次缓存）：全量算频带；频带很快，只占进度 ~1%~12%
        KfProgressCtx cb1 = { j, 10, 120 };
        int r = bandsFn(&j->pcm[0], j->frameCount, j->sampleRate, j->channels,
                        0, T, &q[0], KfProgressScaled, &cb1, &j->cancel);
        if (r != 0) {
            InterlockedExchange(&j->done, r == -2 ? -2 : -1);
            if (j->notifyWnd) PostMessageW(j->notifyWnd, WM_APP_KEYFRAME_DONE, 0, 0);
            return 0;
        }
        for (int k = 0; k < T; k++) {
            nh[(size_t)k] = KfHashRow(&q[(size_t)k * 256u], 256);
            mask[(size_t)k] = 1;
        }
    }
    if (j->cancel) {
        InterlockedExchange(&j->done, -2);
        if (j->notifyWnd) PostMessageW(j->notifyWnd, WM_APP_KEYFRAME_DONE, 0, 0);
        return 0;
    }

    // 只重算 mask 里的目标帧（占比很小；未改动帧保留上次概率）
    // 模型推理是最慢阶段，占进度 12%~100%，避免进度条在 2/3 处突然变慢
    int lo = (baseN > 0) ? 150 : 120;
    KfProgressCtx cb2 = { j, lo, 1000 };
    int r = maskFn(&q[0], T, &mask[0], &probs[0], KfProgressScaled, &cb2, &j->cancel);
    j->newQ.swap(q);
    j->newHash.swap(nh);
    j->newPcmHash.swap(ph);
    j->probs.swap(probs);
    InterlockedExchange(&j->done, r == 0 ? 1 : (r == -2 ? -2 : -1));
    if (j->notifyWnd) PostMessageW(j->notifyWnd, WM_APP_KEYFRAME_DONE, 0, 0);
    return 0;
}

void StopKeyFrameJob() {
    KeyFrameJob& j = g.kfJob;
    if (j.thread) {
        InterlockedExchange(&j.cancel, 1);
        WaitForSingleObject(j.thread, INFINITE);
        CloseHandle(j.thread);
        j.thread = nullptr;
    }
    InterlockedExchange(&j.done, 0);
    InterlockedExchange(&j.progress, 0);
    InterlockedExchange(&j.cancel, 0);
    j.fromAar = false;
    j.noChange = false;
    j.T = 0;
    j.pcm.clear();
    j.prevHash.clear();
    j.prevProb.clear();
    j.prevQ.clear();
    j.prevPcmHash.clear();
    j.newHash.clear();
    j.newQ.clear();
    j.newPcmHash.clear();
    j.probs.clear();
    j.events.clear();
}

static bool StartKeyFrameJobEx(bool fromAar, const int16_t* pcm, int frameCount, int sampleRate, int channels,
                               int T, const unsigned long long* prevHash, int hashCount,
                               const float* prevProb, int probCount,
                               const uint8_t* prevQ, int qRowCount,
                               const unsigned long long* prevPcmHash, int pcmHashCount,
                               unsigned long long fpA, unsigned long long fpB) {
    if (!pcm || frameCount <= 0 || sampleRate <= 0 || channels <= 0 || T <= 0) return false;
    StopKeyFrameJob();
    KeyFrameJob& j = g.kfJob;
    j.fromAar = fromAar;
    j.noChange = false;
    j.T = T;
    j.sampleRate = sampleRate;
    j.channels = channels;
    j.frameCount = frameCount;
    size_t totalSamples = (size_t)frameCount * (size_t)channels;
    j.pcm.assign(pcm, pcm + totalSamples);
    j.prevHash.clear(); j.prevProb.clear(); j.prevQ.clear(); j.prevPcmHash.clear();
    int baseN = hashCount < probCount ? hashCount : probCount;
    if (baseN > T) baseN = T;
    if (prevHash && prevProb && baseN > 0) {
        j.prevHash.assign(prevHash, prevHash + baseN);
        j.prevProb.assign(prevProb, prevProb + baseN);
    } else {
        baseN = 0;
    }
    if (baseN > 0 && prevQ && qRowCount >= baseN && prevPcmHash && pcmHashCount >= baseN) {
        j.prevQ.assign(prevQ, prevQ + (size_t)baseN * 256u);
        j.prevPcmHash.assign(prevPcmHash, prevPcmHash + baseN);
    }
    j.newHash.clear(); j.newQ.clear(); j.newPcmHash.clear(); j.probs.clear(); j.events.clear();
    j.audioFpA = fpA; j.audioFpB = fpB;
    j.notifyWnd = g.hwnd;
    InterlockedExchange(&j.progress, 0);
    InterlockedExchange(&j.cancel, 0);
    InterlockedExchange(&j.done, 0);
    g.kfBusy = true;
    g.kfProgress = 0.0f;
    j.thread = CreateThread(nullptr, 0, KfWorkerThread, &j, 0, nullptr);
    if (!j.thread) {
        g.kfBusy = false;
        Notice(L"无法创建关键帧分析线程", 4000);
        return false;
    }
    Refresh();
    return true;
}

static bool StartKeyFrameJobPEr() {
    if (!g.doc.hasAudio || !g.doc.audio.pcm || g.doc.audio.frameCount <= 0 ||
        g.doc.audio.sampleRate <= 0 || g.doc.audio.channels <= 0) return false;
    int T = KfCountFrames(g.doc.audio.frameCount, g.doc.audio.sampleRate);
    if (T <= 0) return false;
    const KeyFrameCache& c = g.kfCache;
    int baseN = 0;
    if (c.valid && c.T > 0 && !c.hash.empty() && c.hash.size() == c.prob.size()) {
        baseN = (int)c.hash.size(); if (baseN > T) baseN = T;
    }
    bool haveQ = (baseN > 0 && (int)c.q.size() >= baseN * 256 && (int)c.pcmHash.size() >= baseN);
    return StartKeyFrameJobEx(false, g.doc.audio.pcm, g.doc.audio.frameCount,
                              g.doc.audio.sampleRate, g.doc.audio.channels, T,
                              baseN > 0 ? &c.hash[0] : nullptr, baseN,
                              baseN > 0 ? &c.prob[0] : nullptr, baseN,
                              haveQ ? &c.q[0] : nullptr, haveQ ? baseN : 0,
                              haveQ ? &c.pcmHash[0] : nullptr, haveQ ? baseN : 0,
                              g.audioFpA, g.audioFpB);
}

// AAr 的“分析关键帧”请求：拷贝 AAr 当前 PCM 与上次频谱基准，交给 PEr 的统一后台线程分析
void OnAarKeyFrameAnalyzeRequest(const KfAnalyzeRequest* req) {
    if (!req || !req->pcm || req->frameCount <= 0 || req->sampleRate <= 0 || req->channels <= 0) return;
    // 如果最近一次音频修改发生在 PEr 侧，则 AAr 请求也以 PEr 当前 PCM 为准（最新修改优先）
    if (g.kfPErAudioDirty && g.doc.hasAudio && g.doc.audio.pcm && g.doc.audio.frameCount > 0) {
        if (!StartKeyFrameJobPEr() && !g.kfBusy) PushKeyFramesToAar();
        return;
    }
    int T = req->T > 0 ? req->T : KfCountFrames(req->frameCount, req->sampleRate);
    if (T <= 0) return;
    g.kfPErAudioDirty = false;
    int baseN = (req->prevHash && req->prevProb) ? (req->hashCount < req->probCount ? req->hashCount : req->probCount) : 0;
    if (baseN > T) baseN = T;
    // 只有 PEr 缓存与 AAr 传来的上次频谱基准一致时，才把缓存的 q / PCM 帧哈希交给后台线程做增量；
    // 允许末尾差 1 帧（44.1k 与 44k 重采样边界），公共前缀仍可复用。
    bool qMatch = false;
    const KeyFrameCache& c = g.kfCache;
    if (baseN > 0 && c.valid && c.T > 0 &&
        (int)c.hash.size() >= baseN && (int)c.prob.size() >= baseN &&
        (int)c.q.size() >= baseN * 256 && (int)c.pcmHash.size() >= baseN) {
        qMatch = (memcmp(&c.hash[0], req->prevHash, (size_t)baseN * sizeof(unsigned long long)) == 0 &&
                  memcmp(&c.prob[0], req->prevProb, (size_t)baseN * sizeof(float)) == 0);
    }
    bool ok = StartKeyFrameJobEx(true, req->pcm, req->frameCount, req->sampleRate, req->channels, T,
                                 req->prevHash, baseN, req->prevProb, baseN,
                                 qMatch ? &c.q[0] : nullptr, qMatch ? baseN : 0,
                                 qMatch ? &c.pcmHash[0] : nullptr, qMatch ? baseN : 0,
                                 req->fpA, req->fpB);
    if (!ok && !g.kfBusy) {
        // 启动失败：把当前缓存状态回给 AAr，清掉它的等待提示
        PushKeyFramesToAar();
    }
}

void OnKeyFrameJobDone() {
    KeyFrameJob& j = g.kfJob;
    LONG d = InterlockedCompareExchange(&j.done, 0, 0);
    if (d == 0) return;
    if (j.thread) { CloseHandle(j.thread); j.thread = nullptr; }
    g.kfBusy = false;
    g.kfProgress = 1.0f;
    bool fpOk = j.fromAar || (j.audioFpA == g.audioFpA && j.audioFpB == g.audioFpB);
    if (d == 1 && fpOk) {
        int T = j.T;
        const int16_t* pcmPtr = j.pcm.empty() ? nullptr : &j.pcm[0];
        std::vector<KeyFrameInfo> events = KfBuildEventsFromProb(j.probs, T, pcmPtr,
                                                                 j.frameCount, j.sampleRate, j.channels);
        KeyFrameCache& c = g.kfCache;
        c.valid = true;
        c.T = T;
        c.hash = j.newHash;
        c.prob = j.probs;
        c.q.swap(j.newQ);
        c.pcmHash.swap(j.newPcmHash);
        c.events = events;
        c.fpA = g.audioFpA; c.fpB = g.audioFpB;
        g.keyFrames = events;
        g.kfSharedDirty = false;
        g.kfPErAudioDirty = false;
        g.kfDirtyF0 = g.kfDirtyF1 = -1;
        PushKeyFrameResultToAar(events, c.hash, c.prob, T, true, false);
        if (g.keyList) {
            extern void KfRefillListWindow();
            KfRefillListWindow();
        }
        if (g.kfWantedList) {
            g.kfWantedList = false;
            CmdOpenKeyFrames();
        }
    } else if (d == 1 && !fpOk) {
        // PEr 音频在后台分析期间又改过：保留旧显示并标脏，等用户点“分析关键帧*”
        g.kfSharedDirty = true;
        NotifyAarKeyFramesDirty();
        g.kfWantedList = false;
        Notice(L"分析期间音频发生了变化，已标记为待重新分析（点“分析关键帧*”）", 5000);
    } else if (d == -1) {
        g.kfWantedList = false;
        if (j.fromAar) PushKeyFramesToAar();   // 让 AAr 退出等待状态
        Notice(L"关键帧分析失败：缺少 keyframe_core.dll 或内存不足", 6000);
    } else {
        g.kfWantedList = false;
        if (j.fromAar) PushKeyFramesToAar();
    }
    j.pcm.clear();
    j.prevHash.clear();
    j.prevProb.clear();
    j.newHash.clear();
    j.newQ.clear();
    j.newPcmHash.clear();
    j.probs.clear();
    j.events.clear();
    j.fromAar = false;
    j.noChange = false;
    Refresh();
    if (g.keyWnd) InvalidateRect(g.keyWnd, nullptr, TRUE);
}

bool KeyFramesNeedAnalysis() {
    if (!g.doc.hasAudio || !g.doc.audio.pcm || g.doc.audio.frameCount <= 0) return false;
    int T = KfCountFrames(g.doc.audio.frameCount, g.doc.audio.sampleRate);
    if (T <= 0) return false;
    if (!g.kfCache.valid || g.kfCache.T != T) return true;
    if (g.kfSharedDirty) return true;
    return false;
}

// 关键帧列表与“显示关键帧”共用：有显示缓存直接复用（即使已标脏也显示旧结果）；
// 从未分析过才自动启动一次后台分析
void EnsureKeyFrames() {
    if (!g.doc.hasAudio || !g.doc.audio.pcm || g.doc.audio.frameCount <= 0) {
        StopKeyFrameJob();
        g.kfBusy = false;
        g.kfCache.Clear();
        g.keyFrames.clear();
        g.kfSharedDirty = false;
        PushKeyFramesToAar();
        g.kfDirtyF0 = g.kfDirtyF1 = -1;
        return;
    }
    if (g.kfBusy) return;
    int T = 0;
    KfFrameDims(&T);
    if (g.kfCache.valid && g.kfCache.T == T) {
        g.keyFrames = g.kfCache.events;
        if (g.keyList) { extern void KfRefillListWindow(); KfRefillListWindow(); }
        return;
    }
    StartKeyFrameJobPEr();
}

// 顶栏“分析关键帧”：只分析与上次频谱基准不同的帧
void CmdAnalyzeKeyFrames() {
    if (g.activeBox) CommitBox();
    if (g.loading) { Notice(L"音频还在后台加载，等加载完成后再分析关键帧", 4000); return; }
    if (!g.doc.hasAudio || !g.doc.audio.pcm || g.doc.audio.frameCount <= 0) {
        Notice(L"当前没有导入音频，无法分析关键帧", 4000);
        return;
    }
    if (g.kfBusy) { Notice(L"正在后台分析关键帧…", 2500); return; }
    if (!KeyFramesNeedAnalysis()) {
        Notice(L"频谱没有变化，无需重新分析", 2500);
        return;
    }
    StartKeyFrameJobPEr();
}

void OnAudioPcmRangeChanged(int f0, int f1) {
    if (!g.doc.hasAudio || !g.doc.audio.pcm) return;
    if (f0 > f1) { int t = f0; f0 = f1; f1 = t; }
    if (f0 < 0) f0 = 0;
    // 音频已修改：取消正在跑的分析，保留已显示的关键帧，只把共享结果标脏。
    // 用户点“分析关键帧*”时再按频谱差异做增量分析（不再自动重复分析）。
    StopKeyFrameJob();
    g.kfBusy = false;
    g.kfProgress = 0.0f;
    g.kfSharedDirty = true;
    g.kfPErAudioDirty = true;
    g.kfDirtyF0 = f0;
    g.kfDirtyF1 = f1;
    NotifyAarKeyFramesDirty();
    Refresh();
    if (g.keyWnd) InvalidateRect(g.keyWnd, nullptr, TRUE);
}

void ToggleShowKeyFrames() {
    if (g.showKeyFrames) {
        g.showKeyFrames = false;
        Refresh();
        return;
    }
    if (g.loading) {
        Notice(L"音频还在后台加载，等加载完成后再显示关键帧", 4000);
        return;
    }
    if (!g.doc.hasAudio || !g.doc.audio.pcm || g.doc.audio.frameCount <= 0) {
        Notice(L"当前没有导入音频，无法显示关键帧", 4000);
        return;
    }
    g.showKeyFrames = true;
    EnsureKeyFrames();   // 缓存命中立即显示；从未分析则后台分析并显示加载提示
    Refresh();
}

void KfRefillListWindow() {
    if (!g.keyList) return;
    // 虚拟列表：O(1) 更新条数，不为每个关键帧创建/销毁 Win32 字符串项；
    // 绘制由 WM_DRAWITEM 按可见行即时取文本，播放时滚动不再卡。
    SendMessageW(g.keyList, WM_SETREDRAW, FALSE, 0);
    SendMessageW(g.keyList, LB_RESETCONTENT, 0, 0);
    SendMessageW(g.keyList, LB_SETCOUNT, (WPARAM)g.keyFrames.size(), 0);
    int cur = g.frame;
    int top = 0;
    for (size_t i = 0; i < g.keyFrames.size(); i++) {
        if (g.keyFrames[i].frame >= cur) { top = (i > 0) ? (int)i - 1 : 0; break; }
        top = (int)i;
    }
    if (top > (int)g.keyFrames.size() - 1) top = (int)g.keyFrames.size() - 1;
    if (top < 0) top = 0;
    if (!g.keyFrames.empty()) SendMessageW(g.keyList, LB_SETTOPINDEX, top, 0);
    SendMessageW(g.keyList, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g.keyList, nullptr, FALSE);
}

void CmdOpenKeyFrames() {
    if (g.activeBox) CommitBox();
    if (g.keyWnd) { SetForegroundWindow(g.keyWnd); return; }
    if (g.loading) {
        MessageBoxW(g.hwnd, L"音频还在后台加载，等加载完成后再打开关键帧列表。", L"关键帧（采音帧）", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (!g.doc.hasAudio || !g.doc.audio.pcm || g.doc.audio.frameCount <= 0) {
        MessageBoxW(g.hwnd, L"当前没有导入音频：请先点顶栏“导入音频”，再查看关键帧（采音帧）。", L"关键帧（采音帧）", MB_OK | MB_ICONINFORMATION);
        return;
    }
    // 有显示缓存立即打开（即使已标脏也显示旧结果，按钮 * 提示可重新分析）；
    // 从未分析过才启动后台分析，完成后自动弹出列表
    {
        int T = 0;
        KfFrameDims(&T);
        if (g.kfBusy) { g.kfWantedList = true; Refresh(); return; }
        bool haveDisplay = g.kfCache.valid && g.kfCache.T == T;
        if (!haveDisplay) {
            g.kfWantedList = true;
            EnsureKeyFrames();
            Refresh();
            return;
        }
        g.keyFrames = g.kfCache.events;
    }

    static bool registered = false;
    if (!g_keyBg) g_keyBg = CreateSolidBrush(RGB(20, 26, 36));
    if (!g_keyListBg) g_keyListBg = CreateSolidBrush(RGB(18, 24, 34));
    if (!registered) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = KeyFrameWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, (LPCWSTR)(ULONG_PTR)IDC_ARROW);
        wc.hbrBackground = g_keyBg;
        wc.lpszClassName = L"PhiraEditorKeyFrameWnd";
        RegisterClassExW(&wc);
        registered = true;
    }
    int clientW = 410, clientH = 520;
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME;
    RECT wr; wr.left = 0; wr.top = 0; wr.right = clientW; wr.bottom = clientH;
    AdjustWindowRectEx(&wr, style, FALSE, WS_EX_TOOLWINDOW | WS_EX_DLGMODALFRAME);
    int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    int wx = 0, wy = 0;
    if (g.hwnd) {
        RECT mr; GetWindowRect(g.hwnd, &mr);
        wx = mr.right - ww - 40;
        wy = mr.top + 80;
    }
    if (wx < 0) wx = 0;
    if (wy < 0) wy = 0;
    g.keyWnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_DLGMODALFRAME, L"PhiraEditorKeyFrameWnd",
                               L"关键帧（采音帧）", style, wx, wy, ww, wh, g.hwnd, nullptr,
                               GetModuleHandleW(nullptr), nullptr);
    if (!g.keyWnd) return;
    if (!g_keyFont) {
        g_keyFont = CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    }
    g.keyList = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                                WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT |
                                    LBS_OWNERDRAWFIXED | LBS_NODATA,
                                8, 8, clientW - 16, clientH - 16, g.keyWnd, (HMENU)101,
                                GetModuleHandleW(nullptr), nullptr);
    g_keyListOldProc = (WNDPROC)SetWindowLongPtrW(g.keyList, GWLP_WNDPROC, (LONG_PTR)KeyListSubProc);
    SendMessageW(g.keyList, WM_SETFONT, (WPARAM)g_keyFont, TRUE);
    SendMessageW(g.keyList, LB_SETITEMHEIGHT, 0, (LPARAM)24);

    KfRefillListWindow();

    ShowWindow(g.keyWnd, SW_SHOW);
    UpdateWindow(g.keyWnd);
    SetForegroundWindow(g.keyWnd);
    SetFocus(g.keyList);
}

// ---------------------------------------------------------------- 模态框按钮
static void BpmCommitFields() {
    for (size_t i = 0; i < g.bpmEdit.size(); i++) {
        int bi = (int)i * 2;
        if (bi + 1 < (int)g.fields.size()) {
            double bpm = FieldD(bi, g.bpmEdit[i].bpm);
            int fr = FieldI(bi + 1, FrameOfBeat(g.bpmEdit[i].beat));
            if (bpm > 0.01) g.bpmEdit[i].bpm = bpm;
            g.bpmEdit[i].beat = BeatOfFrame(fr);
        }
    }
}

static void ReopenFirstField() {
    g.activeBox = 0;
    for (int i = 0; i < (int)g.fields.size() && i < 40; i++) BoxEnd(g.boxEd[BX_FIELD0 + i]);
    if (!g.fields.empty()) BeginBoxEdit(BX_FIELD0, -1, false);
    Refresh();
}

void ModalTabField(int delta) {
    std::vector<int> vis;
    for (int i = 0; i < (int)g.fields.size(); i++) if (g.fields[(size_t)i].visible) vis.push_back(i);
    int nf = (int)vis.size();
    if (nf <= 0) return;
    int cur = -1;
    for (int k = 0; k < nf; k++) if (vis[(size_t)k] == g.focusField) { cur = k; break; }
    int nx;
    if (cur < 0) nx = (delta >= 0) ? 0 : nf - 1;
    else nx = ((cur + delta) % nf + nf) % nf;
    g.focusField = vis[(size_t)nx];
    BeginBoxEdit(BX_FIELD0 + g.focusField, -1, false);
    Refresh();
}

void ModalClickBtn(int id) {
    if (id == B_MODAL_CANCEL) { ModalCancel(); return; }
    if (g.modal == M_EVPOINTS) {
        if (id == B_PT_POLY || id == B_PT_LINE) {
            if (g.activeBox >= BX_FIELD0) { CommitBox(); }
            SyncPtFieldsToDraft();
            int ni = (id == B_PT_POLY) ? 0 : 1;
            if (ni != g.ptInterp) {
                PushPtUndo();
                g.ptInterp = ni;
            }
            RebuildPtModal();
            return;
        }
        if (id == B_PT_ADD) {
            if (g.activeBox >= BX_FIELD0) { CommitBox(); }
            SyncPtFieldsToDraft();
            g.ptAddMode = !g.ptAddMode;
            g.ptCtrlHold = false;
            RebuildPtModal();
            return;
        }
        if (id == B_PT_DEL_SEL) {
            if (g.activeBox >= BX_FIELD0) { CommitBox(); }
            SyncPtFieldsToDraft();
            if (g.ptSel >= 0 && g.ptSel < (int)g.ptEdit.size()) {
                PushPtUndo();
                g.ptEdit.erase(g.ptEdit.begin() + g.ptSel);
                g.ptSel = -1;
            }
            RebuildPtModal();
            return;
        }
    }
    if (g.modal == M_EVENT_ADD || g.modal == M_EVENT_EDIT) {
        if (id >= B_CURVE_EASE && id <= B_CURVE_POINTS) {
            if (g.activeBox >= BX_FIELD0) CommitBox();
            g.editingEvTmp.curve = id - B_CURVE_EASE;
            UpdateEvFieldVisibility();
            LayoutModal();
            Refresh();
            return;
        }
        if (id == B_EV_PT_EDIT) {
            if (g.activeBox >= BX_FIELD0) CommitBox();
            g.evReturnEdit = (g.modal == M_EVENT_EDIT) ? 1 : 0;
            g.ptEdit = g.editingEvTmp.cpts;
            g.ptInterp = g.editingEvTmp.pointInterp;
            g.ptSel = -1; g.ptAddMode = false; g.ptCtrlHold = false; g.ptDrag = false; g.ptDragIdx = -1;
            g.ptDragChanged = false;
            ResetPtHistory();
            g.ptPrevYMin = 0.0;
            OpenModal(M_EVPOINTS, L"点描述变化曲线（固定端点 (0%, 0%) → (100%, 100%)）");
            return;
        }
    }
    if (id >= B_TYPE0 && id < B_TYPE0 + 4) {
        g.noteTypeSel = id - B_TYPE0;
        for (size_t i = 0; i < g.mbtns.size(); i++) {
            if (g.mbtns[i].id >= B_TYPE0 && g.mbtns[i].id < B_TYPE0 + 4)
                g.mbtns[i].active = (g.mbtns[i].id == B_TYPE0 + g.noteTypeSel);
        }
        Refresh();
        return;
    }
    if (g.modal == M_BPM) {
        if (id == B_BPM_ADD) {
            BpmCommitFields();
            double lastBeat = g.bpmEdit.empty() ? 0.0 : g.bpmEdit.back().beat;
            double bpm = g.bpmEdit.empty() ? 120.0 : g.bpmEdit.back().bpm;
            g.bpmEdit.push_back(BpmEntry(bpm, lastBeat + 4.0));
            g.activeBox = 0;
            for (size_t k = 0; k < g.boxEd.size() && k < 64; k++) BoxEnd(g.boxEd[BX_FIELD0 + k]);
            BuildModalFields();
            LayoutModal();
            ReopenFirstField();
            return;
        }
        if (id >= B_BPM_DEL0 && id < B_BPM_DEL0 + 64) {
            int row = id - B_BPM_DEL0;
            BpmCommitFields();
            if (row >= 0 && row < (int)g.bpmEdit.size() && g.bpmEdit.size() > 1) {
                g.bpmEdit.erase(g.bpmEdit.begin() + row);
                g.activeBox = 0;
                for (size_t k = 0; k < g.boxEd.size() && k < 64; k++) BoxEnd(g.boxEd[BX_FIELD0 + k]);
                BuildModalFields();
                LayoutModal();
                ReopenFirstField();
            } else if (g.bpmEdit.size() <= 1) {
                Notice(L"至少保留一条 BPM");
            }
            Refresh();
            return;
        }
        }
    if (g.modal == M_META) {   // v18：封面 / 游玩背景选择按钮
        if (id == B_META_COVER || id == B_META_BG) { MetaChooseImage(id == B_META_COVER); return; }
        if (id == B_META_COVER_DEF || id == B_META_BG_DEF) { MetaResetImage(id == B_META_COVER_DEF); return; }
    }
    if (g.modal == M_LOUD) {   // v19：快捷填入 当前帧 / 全曲
        if (id == B_LOUD_CUR || id == B_LOUD_ALL) {
            if (g.activeBox >= BX_FIELD0) CommitBox();
            int f0 = g.frame, f1 = g.frame;
            if (id == B_LOUD_ALL) { f0 = 0; f1 = MaxFrame(); }
            if (f0 < 0) f0 = 0;
            if (f1 < f0) f1 = f0;
            if (g.fields.size() >= 2) {
                g.fields[0].text = WFormat(L"%d", f0);
                g.fields[1].text = WFormat(L"%d", f1);
            }
            g.activeBox = 0; g.focusField = 0;
            Refresh();
            return;
        }
    }
    if (id == B_MODAL_OK) { ModalSubmit(); return; }
    if (id == B_MODAL_DEL) { ModalDelete(); return; }
}

void ModalDelete() {
    if (g.modal == M_NOTE_EDIT) {
        ModalCancel();
        DeleteSelection();
    } else if (g.modal == M_EVENT_EDIT) {
        ModalCancel();
        DeleteSelection();
    } else if (g.modal == M_BLOCK) {
        int idx = FieldI(0, 0);
        if (idx >= 1 && idx <= (int)g.chart.blocks.size()) {
            PushUndo(L"删除噪域");
            g.chart.blocks.erase(g.chart.blocks.begin() + (idx - 1));
            if (g.chart.curBlock >= (int)g.chart.blocks.size()) g.chart.curBlock = (int)g.chart.blocks.size() - 1;
            if (g.chart.curBlock < 0) g.chart.curBlock = 0;
            FpRecomputeAll();
            MarkChartChanged();
            Notice(WFormat(L"已删除噪域 #%d", idx));
        }
        g.modal = M_NONE; g.activeBox = 0;
        Refresh();
    }
}

static std::wstring TrimExpr(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

// v14：校验事件对话框里的自定义变化曲线表达式（留空 = 不用）。失败时提示并保持对话框不关
static bool CheckEventExpr(const std::wstring& raw, std::wstring* cleaned) {
    std::wstring e = TrimExpr(raw);
    if (cleaned) *cleaned = e;
    if (e.empty()) return true;
    ExprProgram pr;
    if (!CompileExpr(e, pr)) {
        Notice(L"曲线表达式错误：" + (pr.err.empty() ? std::wstring(L"表达式不合法") : pr.err), 7000);
        return false;
    }
    return true;
}

static bool ReadEventCurveFields(Ev& ev) {
    int mode = g.editingEvTmp.curve;
    ev.curve = mode;
    if (mode == CM_EASE) {
        int ez = FieldI(5, 1);
        if (ez <= 0) {
            float bz[4];
            if (!ParseBezierPacked(FieldStr(6), bz)) {
                Notice(L"贝塞尔控制点格式错误：请填 4 个数 x1, y1, x2, y2（例如 0.5, 0, 0.5, 1）", 6000);
                return false;
            }
            ev.bez = true; ev.easing = 1;
            for (int k = 0; k < 4; k++) ev.bz[k] = bz[k];
        } else {
            ev.bez = false;
            ev.easing = ClampI(ez, 1, 29);
        }
    } else if (mode == CM_EXPR) {
        std::wstring ex = TrimExpr(FieldStr(7));
        if (ex.empty()) { Notice(L"请填写表达式（y = f(x)，x 为 0~100% 的时间）", 5000); return false; }
        if (!CheckEventExpr(ex, &ev.expr)) return false;
        ev.bez = false; ev.easing = 1;
    } else {
        ev.bez = false; ev.easing = 1;
        ev.pointInterp = (g.editingEvTmp.pointInterp != 0) ? 1 : 0;
        ev.cpts = g.editingEvTmp.cpts;
    }
    return true;
}

void ModalSubmit() {
    if (g.activeBox >= BX_FIELD0) CommitBox();
    int li, ni;
    switch (g.modal) {
        case M_NOTE_ADD: {
            int f0 = FieldI(0, g.frame);
            int f1 = FieldI(1, f0);
            if (f0 < 0) f0 = 0;
            int maxF = MaxFrame();
            if (g.doc.hasAudio && maxF > 0 && f0 > maxF) f0 = maxF;
            int type = g.noteTypeSel + 1;
            double b0 = BeatOfFrame(f0);
            Note n;
            n.type = type;
            n.start = b0;
            n.end = b0;
            if (type == 2) {
                if (f1 <= f0) f1 = f0 + 1;
                n.end = BeatOfFrame(f1);
                if (n.end <= n.start) n.end = n.start + 0.001;
            }
            n.x = FieldD(2, 0);
            n.yOff = FieldD(3, 0);
            n.size = FieldD(4, 1);
            n.alpha = ClampD(FieldD(5, 255), 0, 255);
            n.speed = FieldD(6, 1);
            n.visibleTime = FieldD(7, 999999);
            n.isFake = FieldI(8, 0) ? 1 : 0;
            n.above = FieldI(9, 1) ? 1 : 0;
            n.uid = g.chart.nextUid++;
            g.lastAddType = type;
            PushUndo(WFormat(L"添加%s（帧 %d）", NoteTypeName(type).c_str(), f0));
            Line& nL = g.chart.CurLine();
            nL.notes.push_back(n);
            FpAdd(FpOfNote(nL, n));
            int idx = (int)nL.notes.size() - 1;
            g.selKind = 1; g.selLine = g.chart.curLine; g.selNotes.clear(); g.selNotes.push_back(idx); g.selNoteIdx = idx; g.selEvIdx = -1;
            g.modal = M_NONE; g.activeBox = 0;
            g.frame = f0; SyncFrameText();
            MarkChartChanged();
            Notice(WFormat(L"已添加 %s：帧 %d（%.3fs）X=%s", NoteTypeName(type).c_str(), f0, AudioSecOfFrame(f0), FmtNum(n.x).c_str()));
            break;
        }
        case M_NOTE_EDIT: {
            if (!PrimaryNote(&li, &ni)) { ModalCancel(); return; }
            Line& L = g.chart.lines[(size_t)li];
            Note n = L.notes[(size_t)ni];
            int f0 = FieldI(0, FrameOfBeat(n.start));
            int f1 = FieldI(1, FrameOfBeat(n.end));
            if (f0 < 0) f0 = 0;
            int type = g.noteTypeSel + 1;
            n.type = type;
            n.start = BeatOfFrame(f0);
            if (type == 2) {
                if (f1 <= f0) f1 = f0 + 1;
                n.end = BeatOfFrame(f1);
                if (n.end <= n.start) n.end = n.start + 0.001;
            } else n.end = n.start;
            n.x = FieldD(2, n.x);
            n.yOff = FieldD(3, n.yOff);
            n.size = FieldD(4, n.size);
            n.alpha = ClampD(FieldD(5, n.alpha), 0, 255);
            n.speed = FieldD(6, n.speed);
            n.visibleTime = FieldD(7, n.visibleTime);
            n.isFake = FieldI(8, n.isFake) ? 1 : 0;
            n.above = FieldI(9, n.above) ? 1 : 0;
            PushUndo(L"修改音符属性");
            Note oldN = L.notes[(size_t)ni];
            L.notes[(size_t)ni] = n;
            FpSub(FpOfNote(L, oldN)); FpAdd(FpOfNote(L, n));
            g.modal = M_NONE; g.activeBox = 0;
            g.frame = f0; SyncFrameText();
            MarkChartChanged();
            Notice(WFormat(L"已修改音符：%s 帧 %d", NoteTypeName(type).c_str(), f0));
            break;
        }
        case M_EVPOINTS: {
            SyncPtFieldsToDraft();
            std::vector<CurvePoint> pts = g.ptEdit;
            if (pts.size() > 32) {
                Notice(L"点描述最多 32 个中间点（共 34 个点，多项式次数 33）", 6000);
                Refresh();
                return;
            }
            NormalizePtXs(pts);
            g.editingEvTmp.cpts = pts;
            g.editingEvTmp.pointInterp = g.ptInterp ? 1 : 0;   // 关键：把折线/多项式选择写回事件草稿
            g.editingEvTmp.curve = CM_POINTS;
            g.ptAddMode = false;
            g.ptCtrlHold = false;
            g.ptDragChanged = false;
            ResetPtHistory();
            if (g.ptDrag) { g.ptDrag = false; g.ptDragIdx = -1; ReleaseCapture(); }
            OpenEventDialogFromDraft();
            return;
        }
        case M_EVENT_ADD: {
            int track = ClampI(FieldI(0, 1) - 1, 0, TR_COUNT - 1);
            int f0 = FieldI(1, g.frame);
            int f1 = FieldI(2, g.frame);
            if (f0 < 0) f0 = 0;
            if (f1 < f0) f1 = f0;
            Ev ev;
            ev.start = BeatOfFrame(f0);
            ev.end = BeatOfFrame(f1);
            if (ev.end < ev.start) ev.end = ev.start;
            ev.s = FieldD(3, 0);
            ev.e = FieldD(4, ev.s);
            if (!ReadEventCurveFields(ev)) { Refresh(); return; }
            PushUndo(WFormat(L"添加%s事件（帧 %d）", TrackName(track), f0));
            std::vector<Ev>& v = g.chart.CurLayer().tr[track];
            v.push_back(ev);
            SortEvents(v);
            FpAdd(FpOfEv(g.chart.CurLine(), g.chart.curLayer, track, ev));
            int idx = FindEvIndex(v, ev);
            g.selKind = 2; g.selLine = g.chart.curLine; g.selLayer = g.chart.curLayer; g.selTrack = track; g.selEvIdx = idx;
            g.selNotes.clear(); g.selNoteIdx = -1;
            g.modal = M_NONE; g.activeBox = 0;
            g.frame = f0; SyncFrameText();
            MarkChartChanged();
            Notice(WFormat(L"已添加 %s 事件：帧 %d → %d", TrackName(track), f0, f1));
            break;
        }
        case M_EVENT_EDIT: {
            int l2, y2, t2, e2;
            if (!PrimaryEvent(&l2, &y2, &t2, &e2)) { ModalCancel(); return; }
            Line& L = g.chart.lines[(size_t)l2];
            std::vector<Ev>& v = L.layers[(size_t)y2].tr[t2];
            int newTrack = ClampI(FieldI(0, t2 + 1) - 1, 0, TR_COUNT - 1);
            Ev ev = v[(size_t)e2];
            int f0 = FieldI(1, FrameOfBeat(ev.start));
            int f1 = FieldI(2, FrameOfBeat(ev.end));
            if (f0 < 0) f0 = 0;
            if (f1 < f0) f1 = f0;
            ev.start = BeatOfFrame(f0);
            ev.end = BeatOfFrame(f1);
            if (ev.end < ev.start) ev.end = ev.start;
            ev.s = FieldD(3, ev.s);
            ev.e = FieldD(4, ev.e);
            if (!ReadEventCurveFields(ev)) { Refresh(); return; }
            PushUndo(L"修改事件属性");
            Ev oldEv = v[(size_t)e2];
            v.erase(v.begin() + e2);
            std::vector<Ev>& dst = L.layers[(size_t)y2].tr[newTrack];
            dst.push_back(ev);
            SortEvents(dst);
            FpSub(FpOfEv(L, y2, t2, oldEv));
            FpAdd(FpOfEv(L, y2, newTrack, ev));
            int idx = FindEvIndex(dst, ev);
            g.selTrack = newTrack; g.selEvIdx = idx;
            g.modal = M_NONE; g.activeBox = 0;
            g.frame = f0; SyncFrameText();
            MarkChartChanged();
            Notice(WFormat(L"已修改 %s 事件：帧 %d → %d", TrackName(newTrack), f0, f1));
            break;
        }
        case M_BLOCK: {
            int nb = (int)g.chart.blocks.size();
            int idx = FieldI(0, 0);
            if (idx < 0) idx = 0;
            bool isNew = !(idx >= 1 && idx <= nb);
            BlockArea a;
            if (!isNew) a = g.chart.blocks[(size_t)(idx - 1)];
            a.x1 = FieldD(1, a.x1);
            a.y1 = FieldD(2, a.y1);
            a.x2 = FieldD(3, a.x2);
            a.y2 = FieldD(4, a.y2);
            if (a.x1 > a.x2) { double t = a.x1; a.x1 = a.x2; a.x2 = t; }
            if (a.y1 > a.y2) { double t = a.y1; a.y1 = a.y2; a.y2 = t; }
            if (a.x1 < 0) a.x1 = 0; if (a.x2 > 1) a.x2 = 1;
            if (a.y1 < 0) a.y1 = 0; if (a.y2 > 1) a.y2 = 1;
            if (a.x2 - a.x1 < 1e-4 || a.y2 - a.y1 < 1e-4) {
                Notice(L"噪域矩形宽高必须大于 0（左下/右上坐标不能重合）", 4000);
                Refresh();
                return;
            }
            a.appearTime = FieldD(5, a.appearTime);
            a.enableTime = FieldD(6, a.enableTime);
            a.disableTime = FieldD(7, a.disableTime);
            a.disappearTime = FieldD(8, a.disappearTime);
            if (a.appearTime < 0) a.appearTime = 0;
            if (a.enableTime < a.appearTime) a.enableTime = a.appearTime;
            if (a.disableTime < a.enableTime) a.disableTime = a.enableTime;
            if (a.disappearTime < a.disableTime) a.disappearTime = a.disableTime;
            a.isSubtract = FieldI(9, 0) ? true : false;
            PushUndo(isNew ? L"新建噪域" : L"修改噪域");
            if (isNew) {
                g.chart.blocks.push_back(a);
                g.chart.curBlock = (int)g.chart.blocks.size() - 1;
            } else {
                g.chart.blocks[(size_t)(idx - 1)] = a;
                g.chart.curBlock = idx - 1;
            }
            FpRecomputeAll();
            g.modal = M_NONE; g.activeBox = 0;
            MarkChartChanged();
            Notice(isNew ? L"已新建噪域（blockAreaList）" : L"已修改噪域");
            break;
        }
        case M_LINE: {
            PushUndo(L"修改判定线属性");
            Line& L = g.chart.CurLine();
            Fp128 oldHead = FpOfLineHead(L);
            L.name = FieldStr(0);
            L.texture = FieldStr(1);
            if (L.texture.empty()) L.texture = L"line.png";
            L.anchorX = FieldD(2, 0.5);
            L.anchorY = FieldD(3, 0.5);
            int father = FieldI(4, -1);
            if (father < -1 || father >= (int)g.chart.lines.size()) father = -1;
            if (father == g.chart.curLine) father = -1;
            L.father = father;
            L.isCover = FieldI(5, 1) ? 1 : 0;
            L.zOrder = FieldD(6, 0);
            double bf = FieldD(7, 1.0);
            L.bpmFactor = bf > 0.01 ? bf : 1.0;
            FpSub(oldHead); FpAdd(FpOfLineHead(L));
            g.modal = M_NONE; g.activeBox = 0;
            MarkChartChanged();
            Notice(L"已修改判定线属性");
            break;
        }
        case M_META: {
            PushUndo(L"修改谱面信息");
            Fp128 oldMeta = FpOfMeta(g.chart);
            g.chart.name = FieldStr(0);
            g.chart.composer = FieldStr(1);
            g.chart.charter = FieldStr(2);
            g.chart.illustrator = FieldStr(3);
            g.chart.level = FieldStr(4);
            g.chart.offset = FieldD(5, g.chart.offset);
            g.chart.rpeVersion = 150;   // v19：固定兼容版本
            // v18：应用暂存的封面 illustration / 游玩背景 background
            g.chart.illustPath = g.metaCoverPath;
            g.chart.illustName = g.metaCoverName.empty() ? std::wstring(kDefaultPictureName) : g.metaCoverName;
            g.chart.bgPath = g.metaBgPath;
            g.chart.bgName = g.metaBgName.empty() ? std::wstring(kDefaultPictureName) : g.metaBgName;
            FpMetaChanged(oldMeta);
            PreviewBgFromPath(g.chart.bgPath);
            g.modal = M_NONE; g.activeBox = 0;
            MarkChartChanged();
            Notice(L"已更新谱面信息");
            break;
        }
        case M_LOUD: {
            int f0 = FieldI(0, g.frame);
            int f1 = FieldI(1, f0);
            int maxF = MaxFrame();
            if (f0 < 0) f0 = 0;
            if (f1 < f0) f1 = f0;
            if (maxF > 0 && f0 > maxF) f0 = maxF;
            if (maxF > 0 && f1 > maxF) f1 = maxF;
            if (f1 < f0) f1 = f0;
            double db = FieldD(2, 3.0);
            if (!std::isfinite(db) || fabs(db) < 1e-9) {
                Notice(L"响度变化为 0 dB 或不是有效数字，没有修改；请输入非 0 的 dB 值");
                Refresh();
                return;
            }
            std::wstring dbs;
            {
                wchar_t dbBuf[64];
                if (fabs(db) < 1e5) _snwprintf(dbBuf, 63, L"%+.1f", db);
                else _snwprintf(dbBuf, 63, L"%+.4g", db);
                dbBuf[63] = 0;
                dbs = dbBuf;
            }
            std::wstring label;
            if (f0 == 0 && maxF > 0 && f1 == maxF) label = WFormat(L"改变响度 %s dB（全曲）", dbs.c_str());
            else if (f0 == f1) label = WFormat(L"改变响度 %s dB（帧 %d）", dbs.c_str(), f0);
            else label = WFormat(L"改变响度 %s dB（帧 %d–%d）", dbs.c_str(), f0, f1);
            g.modal = M_NONE; g.activeBox = 0; g.fields.clear(); g.mbtns.clear();
            if (!ApplyLoudnessDelta(f0, f1, db, label)) { Refresh(); return; }
            g.frame = f0; SyncFrameText();
            Notice(WFormat(L"已改变响度 %s dB：帧 %d–%d", dbs.c_str(), f0, f1), 3000);
            break;
        }
        case M_HITVOL: {
            int pct = FieldI(0, (int)floor(g.hitVolume * 100.0 + 0.5));
            if (pct < 0) pct = 0;
            if (pct > 200) pct = 200;
            g.hitVolume = (double)pct / 100.0;
            g.modal = M_NONE;
            g.fields.clear();
            g.mbtns.clear();
            LayoutModal();
            g.hitSnd.Play(HS_CLICK, (float)g.hitVolume);   // 立刻试听当前音量
            Notice(WFormat(L"打击音效音量：%d%%", pct), 1800);
            Refresh();
            break;
        }
        case M_FIT: {
            double v = FieldD(0, g.fitTolPct);
            if (!(v == v)) v = 0.5;
            if (v < 0.01) v = 0.01;
            if (v > 10.0) v = 10.0;
            g.fitTolPct = v;
            g.modal = M_NONE; g.activeBox = 0;
            Notice(WFormat(L"曲线导出拟合误差上限：%.2f%%（越小越精确，分段越多）", v), 3500);
            break;
        }
        case M_BPM: {
            BpmCommitFields();
            if (g.bpmEdit.empty()) g.bpmEdit.push_back(BpmEntry(120.0, 0.0));
            std::vector<BpmEntry> out;
            for (size_t i = 0; i < g.bpmEdit.size(); i++) {
                if (g.bpmEdit[i].bpm > 0.01) out.push_back(g.bpmEdit[i]);
            }
            if (out.empty()) out.push_back(BpmEntry(120.0, 0.0));
            std::stable_sort(out.begin(), out.end(), [](const BpmEntry& a, const BpmEntry& b) { return a.beat < b.beat; });
            if (out[0].beat > 1e-6) out.insert(out.begin(), BpmEntry(out[0].bpm, 0.0));
            PushUndo(L"修改 BPM 列表");
            for (size_t i = 0; i < g.chart.bpms.size(); i++) FpSub(FpOfBpm(g.chart.bpms[i]));
            g.chart.bpms = out;
            for (size_t i = 0; i < g.chart.bpms.size(); i++) FpAdd(FpOfBpm(g.chart.bpms[i]));
            g.modal = M_NONE; g.activeBox = 0;
            MarkChartChanged();
            Notice(L"已更新 BPM 列表");
            break;
        }
        default: ModalCancel(); break;
    }
    if (g.modal == M_NONE) {
        for (size_t k = 0; k < g.boxEd.size() && k < 64; k++) BoxEnd(g.boxEd[BX_FIELD0 + k]);
    }
    SyncFrameText();
    Refresh();
}

// ---------------------------------------------------------------- 编辑微调
static void NudgeSelectionTime(int deltaFrames) {
    if (deltaFrames == 0) return;
    int maxF = MaxFrame();
    if (g.selKind == 1 && !g.selNotes.empty()) {
        if (g.selLine < 0 || g.selLine >= (int)g.chart.lines.size()) return;
        Line& L = g.chart.lines[(size_t)g.selLine];
        double factor = L.bpmFactor > 0.01 ? L.bpmFactor : 1.0;
        EnsureCompiled();
        PushUndo(WFormat(L"平移 %d 个音符 %+d 帧", (int)g.selNotes.size(), deltaFrames));
        for (size_t k = 0; k < g.selNotes.size(); k++) {
            int ix = g.selNotes[k];
            if (ix < 0 || ix >= (int)L.notes.size()) continue;
            Note& n = L.notes[(size_t)ix];
            Fp128 oldH = FpOfNote(L, n);
            int f0 = FrameOfAudioSec(AudioOfChartSec(g.cc.tempo.Sec(n.start, factor)));
            int f1 = n.type == 2 ? FrameOfAudioSec(AudioOfChartSec(g.cc.tempo.Sec(n.end, factor))) : f0;
            int nf0 = f0 + deltaFrames;
            if (nf0 < 0) nf0 = 0;
            if (maxF > 0 && nf0 > maxF) nf0 = maxF;
            n.start = BeatOfFrame(nf0);
            if (n.type == 2) {
                int len = f1 > f0 ? f1 - f0 : 1;
                n.end = BeatOfFrame(nf0 + len);
                if (n.end <= n.start) n.end = n.start + 0.001;
            } else n.end = n.start;
            FpSub(oldH); FpAdd(FpOfNote(L, n));
        }
        MarkChartChanged();
        Notice(WFormat(L"所选音符平移 %+d 帧", deltaFrames), 1000);
        return;
    }
    if (g.selKind == 2) {
        int li, ly, tr, ei;
        if (!PrimaryEvent(&li, &ly, &tr, &ei)) return;
        Line& L = g.chart.lines[(size_t)li];
        std::vector<Ev>& v = L.layers[(size_t)ly].tr[tr];
        double factor = L.bpmFactor > 0.01 ? L.bpmFactor : 1.0;
        EnsureCompiled();
        Ev& ev = v[(size_t)ei];
        int f0 = FrameOfAudioSec(AudioOfChartSec(g.cc.tempo.Sec(ev.start, factor)));
        int f1 = FrameOfAudioSec(AudioOfChartSec(g.cc.tempo.Sec(ev.end, factor)));
        int nf0 = f0 + deltaFrames;
        if (nf0 < 0) nf0 = 0;
        int len = f1 - f0; if (len < 0) len = 0;
        PushUndo(WFormat(L"平移事件 %+d 帧", deltaFrames));
        Ev oldEv = ev;
        Ev cp = ev;
        cp.start = BeatOfFrame(nf0);
        cp.end = BeatOfFrame(nf0 + len);
        ev = cp;
        FpSub(FpOfEv(L, ly, tr, oldEv)); FpAdd(FpOfEv(L, ly, tr, cp));
        SortEvents(v);
        int idx = FindEvIndex(v, cp);
        if (idx >= 0) g.selEvIdx = idx;
        MarkChartChanged();
        Notice(WFormat(L"所选事件平移 %+d 帧", deltaFrames), 1000);
    }
}

static void NudgeSelectionX(double dx) {
    if (g.selKind != 1 || g.selNotes.empty()) return;
    if (g.selLine < 0 || g.selLine >= (int)g.chart.lines.size()) return;
    Line& L = g.chart.lines[(size_t)g.selLine];
    PushUndo(WFormat(L"平移 %d 个音符 X %+d", (int)g.selNotes.size(), (int)dx));
    for (size_t k = 0; k < g.selNotes.size(); k++) {
        int ix = g.selNotes[k];
        if (ix >= 0 && ix < (int)L.notes.size()) {
            Note& n = L.notes[(size_t)ix];
            Fp128 oldH = FpOfNote(L, n);
            n.x += dx;
            FpSub(oldH); FpAdd(FpOfNote(L, n));
        }
    }
    MarkChartChanged();
    Notice(WFormat(L"所选音符 X %+d", (int)dx), 1000);
}

static void NudgeEventValue(double dv) {
    int li, ly, tr, ei;
    if (!PrimaryEvent(&li, &ly, &tr, &ei)) return;
    Line& L = g.chart.lines[(size_t)li];
    Ev& ev = L.layers[(size_t)ly].tr[tr][(size_t)ei];
    PushUndo(L"微调事件数值");
    Fp128 oldH = FpOfEv(L, ly, tr, ev);
    ev.s += dv; ev.e += dv;
    FpSub(oldH); FpAdd(FpOfEv(L, ly, tr, ev));
    MarkChartChanged();
    Notice(WFormat(L"事件数值 %s", FmtNum(dv).c_str()), 1000);
}

static void SelectAllNotes() {
    if (g.chart.lines.empty()) return;
    Line& L = g.chart.CurLine();
    if (L.notes.empty()) { Notice(L"当前线没有音符"); return; }
    g.selKind = 1; g.selLine = g.chart.curLine; g.selNotes.clear();
    for (int i = 0; i < (int)L.notes.size(); i++) g.selNotes.push_back(i);
    g.selNoteIdx = (int)L.notes.size() - 1;
    g.selEvIdx = -1;
    Refresh();
    Notice(WFormat(L"已全选当前线 %d 个音符", (int)g.selNotes.size()), 1200);
}

// ---------------------------------------------------------------- 键盘
static bool CtrlDown() { return (GetKeyState(VK_CONTROL) & 0x8000) != 0; }
static bool ShiftDown() { return (GetKeyState(VK_SHIFT) & 0x8000) != 0; }

void OnKeyDown(WPARAM vk, bool shift, bool ctrl) {
    bool ctrlDown = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool shiftDown = ShiftDown();
    (void)shift; (void)ctrl;

    // ---- 模态框 ----
    if (g.modal != M_NONE) {
        if (g.modal == M_HELP) {
            // v14：帮助窗口支持上下滚动。Esc / Enter / F1 关闭；↑↓ / PgUp / PgDn / Home / End 滚动
            if (vk == VK_ESCAPE || vk == VK_RETURN || vk == VK_F1) { ModalCancel(); return; }
            int page = (g.rcHelpView.bottom - g.rcHelpView.top) * 8 / 10;
            if (page < 40) page = 40;
            int dy = 0;
            if (vk == VK_UP) dy = -g.helpLineH * 2;
            else if (vk == VK_DOWN) dy = g.helpLineH * 2;
            else if (vk == VK_PRIOR) dy = -page;
            else if (vk == VK_NEXT) dy = page;
            else if (vk == VK_HOME) dy = -1000000;
            else if (vk == VK_END) dy = 1000000;
            if (dy != 0) {
                g.helpScroll += dy;
                if (g.helpScroll < 0) g.helpScroll = 0;
                if (g.helpScroll > g.helpMaxScroll) g.helpScroll = g.helpMaxScroll;
                Refresh();
            }
            return;
        }
        if (g.modal == M_EVPOINTS && ctrlDown && (vk == 'Z' || vk == 'Y')) {
            if (g.activeBox) { if (g.activeBox >= BX_FIELD0) CommitBox(); else CancelBox(); }
            if (vk == 'Y' || shiftDown) PtRedo(); else PtUndo();
            return;
        }
        if (g.activeBox) {
            int id = g.activeBox;
            if (vk == VK_ESCAPE) { CancelBox(); return; }
            if (vk == VK_RETURN) { CommitBox(); return; }
            if (vk == VK_TAB) { CommitBox(); ModalTabField(shiftDown ? -1 : 1); return; }
            if (vk == VK_UP) { CommitBox(); ModalTabField(-1); return; }
            if (vk == VK_DOWN) { CommitBox(); ModalTabField(1); return; }
            if (vk == VK_BACK) return;   // 由 WM_CHAR(8) 走 BoxChar
            if (BoxKey(g.boxEd[id], vk, ctrlDown, shiftDown)) { Refresh(); return; }
            return;
        }
        if (vk == VK_ESCAPE) { ModalCancel(); return; }
        if (vk == VK_RETURN) { ModalSubmit(); return; }
        if (vk == VK_TAB) { ModalTabField(shiftDown ? -1 : 1); return; }
        if (vk == VK_UP) { ModalTabField(-1); return; }
        if (vk == VK_DOWN) { ModalTabField(1); return; }
        if (vk == VK_DELETE) { ModalDelete(); return; }
        return;
    }

    // ---- 输入框优先 ----
    if (g.activeBox) {
        int id = g.activeBox;
        if (vk == VK_ESCAPE) { CancelBox(); return; }
        if (vk == VK_RETURN) { CommitBox(); return; }
        if (vk == VK_TAB) { int id2 = g.activeBox; CommitBox(); FocusNextBox(id2, shiftDown ? -1 : 1); return; }
        if (vk == VK_BACK) return;   // WM_CHAR(8)
        if (BoxKey(g.boxEd[id], vk, ctrlDown, shiftDown)) { Refresh(); return; }
        bool am = false;
        int mode = BoxModeOf(id, &am);
        if (vk == VK_SPACE && mode != BM_TEXT) { CommitBox(); TogglePlay(); return; }   // 空格：先应用再播放
        return;   // 输入框编辑中屏蔽所有页面级快捷键（避免 Ctrl+C/V/S 等影响输入）
    }

    // ---- 普通模式 ----
    if (ctrlDown) {
        if (vk == 'Z') { if (shiftDown) Redo(); else Undo(); return; }
        if (vk == 'Y') { Redo(); return; }
        if (vk == 'S') { CmdSave(); return; }                 // Ctrl+S：保存当前（未创建则创建并保存）
        if (vk == 'O') { CmdOpenFile(); return; }
        if (vk == 'N') { CmdNewChart(); return; }
        if (vk == 'C') { CopySelection(); return; }
        if (vk == 'X') { CutSelection(); return; }
        if (vk == 'V') { PasteClipboard(); return; }
        if (vk == 'D') { DuplicateSelection(); return; }
        if (vk == 'A') { SelectAllNotes(); return; }
        if (vk == 'H') { CmdOpenHelp(); return; }
        if (vk == 'L') { CmdOpenLoudDialog(); return; }
    }
    bool altDown = (GetKeyState(VK_MENU) & 0x8000) != 0;
    (void)altDown;
    switch (vk) {
        case VK_SPACE: TogglePlay(); return;
        case VK_F1: CmdOpenHelp(); return;
        case VK_ESCAPE: if (g.selKind != 0) { g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1; Refresh(); } return;
        // 主页面只负责定位与选择；修改音符/事件属性一律通过弹窗（按钮或 Enter / 双击）
        case VK_LEFT: case VK_RIGHT: {
            int dir = (vk == VK_RIGHT) ? 1 : -1;
            int step = shiftDown ? 10 : 1;
            SetFrame(g.frame + dir * step, true);
            return;
        }
        case VK_UP: case VK_DOWN: {
            int dir = (vk == VK_UP) ? 1 : -1;
            double sec = AudioSecOfFrame(g.frame) + (double)dir * (shiftDown ? 1.0 : 5.0);
            if (sec < 0) sec = 0;
            SetFrame(FrameOfAudioSec(sec), true);
            return;
        }
        case VK_PRIOR: case VK_NEXT: {
            double vis = (g.rcTlPlot.right - g.rcTlPlot.left) / g.pxPerSec;
            g.viewStart += (vk == VK_PRIOR ? -1.0 : 1.0) * vis * 0.85;
            ClampView();
            Refresh();
            return;
        }
        case VK_HOME: SetFrame(0, true); return;
        case VK_END: SetFrame(MaxFrame(), true); return;
        case VK_DELETE: DeleteSelection(); return;
        case VK_TAB: CmdSwitchLine(shiftDown ? -1 : 1); return;
        case VK_RETURN: {
            if (g.selKind == 1) CmdOpenNoteDialog(true);
            else if (g.selKind == 2) CmdOpenEventDialog(true, g.selTrack);
            else CmdOpenNoteDialog(false);
            return;
        }
        case 'Q': CmdQuickAddNote(1); return;   // Tap
        case 'W': CmdQuickAddNote(4); return;   // Drag
        case 'E': CmdQuickAddNote(3); return;   // Flick
        case 'R': CmdQuickAddNote(2); return;   // Hold
        case 'A': g.follow = !g.follow; Notice(g.follow ? L"跟随：开（播放时光标自动跟随）" : L"跟随：关", 1200); Refresh(); return;   // 参考 mp3_analyzer：A = 自动跟随
        case 'S': g.snapOn = !g.snapOn; Notice(g.snapOn ? L"吸附：开（拖拽对齐 1/4 拍）" : L"吸附：关", 1500); Refresh(); return;
        case 'N': CmdOpenEventDialog(false, g.evTrackSel); return;
        case 'M': CmdOpenMetaDialog(); return;
        case 'B': CmdOpenBpmDialog(); return;
        case 'T': CmdOpenLineDialog(); return;
        case 'F': FitView(); return;
        case VK_OEM_PLUS: case VK_ADD: {
            ZoomAt(g.pxPerSec * 1.25, (g.rcTlPlot.left + g.rcTlPlot.right) / 2);
            return;
        }
        case VK_OEM_MINUS: case VK_SUBTRACT: {
            ZoomAt(g.pxPerSec / 1.25, (g.rcTlPlot.left + g.rcTlPlot.right) / 2);
            return;
        }
        case '[': {
            int v = ParseI(g.quickLenText, 250) - 25;
            if (v < 1) v = 1;
            g.quickLenText = WFormat(L"%d", v);
            Refresh();
            return;
        }
        case ']': {
            int v = ParseI(g.quickLenText, 250) + 25;
            g.quickLenText = WFormat(L"%d", v);
            Refresh();
            return;
        }
        default: break;
    }
}

void OnKeyUp(WPARAM vk) {
    if (g.modal == M_EVPOINTS && (vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL)) {
        if (g.ptCtrlHold && !CtrlDown()) {
            g.ptCtrlHold = false;
            g.ptAddMode = false;
            Refresh();
        }
    }
}

void OnChar(wchar_t ch) {
    if (g.modal == M_HELP) return;
    if (!g.activeBox) return;
    int id = g.activeBox;
    if (id >= BX_FIELD0) {
        int fi = id - BX_FIELD0;
        if (fi < 0 || fi >= (int)g.fields.size()) return;
    }
    bool am = false;
    int mode = BoxModeOf(id, &am);
    int maxLen = (mode == BM_TEXT) ? 160 : 24;      // v14：文本类字段放宽到 160（事件自定义表达式用）
    if (BoxChar(g.boxEd[id], ch, maxLen, mode, am)) Refresh();
}

// ---------------------------------------------------------------- 鼠标
static const int LINE_ROW_H = 24;
static double LineListMaxScrollPx() {
    RECT ll = g.rcLineList;
    double viewH = (double)(ll.bottom - ll.top);
    if (viewH < 1.0) viewH = 1.0;
    double contentH = (double)g.chart.lines.size() * (double)LINE_ROW_H;
    double m = contentH - viewH;
    return m > 0.0 ? m : 0.0;
}
static void LineListScrollMetrics(int* trackTop, int* trackH, int* thumbH, int* travel,
                                  int* thumbY, double* maxScroll) {
    RECT ll = g.rcLineList;
    int viewH = ll.bottom - ll.top;
    if (viewH < 1) viewH = 1;
    double contentH = (double)g.chart.lines.size() * (double)LINE_ROW_H;
    *maxScroll = contentH > (double)viewH ? contentH - (double)viewH : 0.0;
    int top = ll.top + 2, bot = ll.bottom - 2;
    int th = bot - top; if (th < 1) th = 1;
    int thumb = 1;
    if (contentH > 0.0) thumb = (int)floor((double)th * (double)viewH / contentH + 0.5);
    if (thumb < 18) thumb = 18;
    if (thumb > th) thumb = th;
    int trav = th - thumb;
    double frac = (*maxScroll > 1e-9) ? (g.lineListScroll / *maxScroll) : 0.0;
    if (frac < 0.0) frac = 0.0;
    if (frac > 1.0) frac = 1.0;
    *trackTop = top; *trackH = th; *thumbH = thumb; *travel = trav;
    *thumbY = top + (int)floor((double)trav * frac + 0.5);
}

static void SelectTimelineFrame(int fx) {
    if (g.playing) StopPlayback();
    SeekFrame(fx, false);
}

void OnLButtonDown(POINT pt) {
    g.pressBtn = 0;
    if (g.modal == M_NONE) {
        if (PtIn(g.rcPagePEr, pt)) { SwitchWorkPage(0); return; }
        if (PtIn(g.rcPageAAr, pt)) { SwitchWorkPage(1); return; }
    }
    if (TextScrollMouseDown(pt)) return;   // 文字超宽时的横向拖动条优先
    if (g.modal != M_NONE) {
        int bid, dir;
        if (HitBoxArrow(pt, &bid, &dir)) {
            if (g.activeBox && g.activeBox != bid) CommitBox();
            StepBox(bid, dir);
            return;
        }
        if (g.modal == M_HELP) {
            // v14：帮助窗口的纵向滚动条（拖滑块 / 点轨道翻页）与关闭规则
            if (g.helpMaxScroll > 0 && pt.x >= g.rcHelpTrack.left - 4 && pt.x < g.rcHelpTrack.right + 4 &&
                pt.y >= g.rcHelpTrack.top && pt.y < g.rcHelpTrack.bottom) {
                if (pt.y >= g.rcHelpThumb.top && pt.y < g.rcHelpThumb.bottom) {
                    g.dragHelpScroll = true;
                    g.dragHelpGrab = pt.y - g.rcHelpThumb.top;
                    g.dragHelpTravel = (g.rcHelpTrack.bottom - g.rcHelpTrack.top) - (g.rcHelpThumb.bottom - g.rcHelpThumb.top);
                    g.dragHelpMax = g.helpMaxScroll;
                    SetCapture(g.hwnd);
                } else {
                    int page = (g.rcHelpView.bottom - g.rcHelpView.top) * 8 / 10;
                    if (page < 40) page = 40;
                    g.helpScroll += (pt.y < g.rcHelpThumb.top) ? -page : page;
                    if (g.helpScroll < 0) g.helpScroll = 0;
                    if (g.helpScroll > g.helpMaxScroll) g.helpScroll = g.helpMaxScroll;
                    Refresh();
                }
                return;
            }
            int hid = HitTestBtn(pt.x, pt.y);
            if (hid > 0) { ModalClickBtn(hid); return; }
            if (!PtIn(g.rcModal, pt)) { ModalCancel(); return; }   // 点弹窗外关闭
            return;                                                  // 点帮助正文/空白：不关闭（方便拖滚动条）
        }
        if (g.modal == M_EVPOINTS && PtIn(g.rcPtPrev, pt)) {
            RECT plot;
            CurvePlotRectFor(g.rcPtPrev, &plot);
            if (!PtIn(plot, pt)) return;
            if (g.activeBox) CommitBox();
            SyncPtFieldsToDraft();
            double nx = (double)(pt.x - plot.left) / (plot.right - plot.left);
            double ny = g.ptPrevYMin + (double)(plot.bottom - pt.y) / (plot.bottom - plot.top);
            if (nx < 0) nx = 0; if (nx > 1) nx = 1;
            if (ny < 0) ny = 0; if (ny > 1) ny = 1;
            int hit = HitPtInPreview(pt);
            bool ctrlDown = CtrlDown();
            if (hit >= 0) {
                // 点中已有中间点：选中并开始拖动（真正拖动后才写入撤销记录）
                g.ptDragSnap = MakePtSnap();
                g.ptDragChanged = false;
                g.ptSel = hit;
                RebuildPtModal();
                g.ptDrag = true;
                g.ptDragIdx = hit;
                g.ptDragOffX = g.ptEdit[(size_t)hit].x - nx;
                g.ptDragOffY = g.ptEdit[(size_t)hit].y - ny;
                SetCapture(g.hwnd);
                Refresh();
                return;
            }
            if (g.ptAddMode || ctrlDown) {
                if ((int)g.ptEdit.size() >= 32) {
                    Notice(L"点描述最多 32 个中间点（共 34 个点，多项式次数 33）", 4500);
                    Refresh();
                    return;
                }
                PtSnapshot before = MakePtSnap();
                double x = FreePtX(g.ptEdit, -1, nx), y = ClampD(ny, 0.0, 1.0);
                g.ptEdit.push_back(CurvePoint(x, y));
                SortPtDraft();
                int idx = (int)g.ptEdit.size() - 1;
                for (size_t i = 0; i < g.ptEdit.size(); i++)
                    if (fabs(g.ptEdit[i].x - x) < 1e-12 && fabs(g.ptEdit[i].y - y) < 1e-12) { idx = (int)i; break; }
                g.ptSel = idx;
                PushPtUndoSnap(before);
                if (ctrlDown) {
                    // Ctrl+左键：进入连续加点状态，只要 Ctrl 不松手就保持开启
                    g.ptAddMode = true;
                    g.ptCtrlHold = true;
                } else {
                    // 按钮“添加点”：加完一个点自动关闭
                    g.ptAddMode = false;
                    g.ptCtrlHold = false;
                }
                RebuildPtModal();
                return;
            }
            g.ptSel = -1;
            RebuildPtModal();
            return;
        }
        for (int i = (int)g.boxHits.size() - 1; i >= 0; i--) {
            const BoxHit& b = g.boxHits[(size_t)i];
            if (PtIn(b.r, pt)) {
                int id = b.id;
                if (!BoxEnabled(id)) { BoxDisabledHint(id); return; }
                if (g.activeBox != id) {
                    if (g.activeBox) CommitBox();
                    BeginBoxEdit(id, pt.x, false);
                }
                EditBox& e = g.boxEd[id];
                e.cursor = UiCursorPosInBox(id, pt.x);
                e.anchor = e.cursor;          // 按下 = 选区锚点：首击即可拖动选字（与 mp3_analyzer 一致）
                g.dragMode = 11;
                SetCapture(g.hwnd);
                Refresh();
                return;
            }
        }
        int id = HitTestBtn(pt.x, pt.y);
        if (g.activeBox) CommitBox();
        if (id > 0) { ModalClickBtn(id); return; }
        return;
    }
    SetCapture(g.hwnd);
    g.tipVisible = false;

    // 输入框 ▲▼ 箭头
    {
        int bid, dir;
        if (HitBoxArrow(pt, &bid, &dir)) {
            if (!BoxEnabled(bid)) { BoxDisabledHint(bid); ReleaseCapture(); return; }
            if (g.activeBox && g.activeBox != bid) CommitBox();
            StepBox(bid, dir);
            ReleaseCapture();
            return;
        }
    }
    // 输入框本体
    for (int i = (int)g.boxHits.size() - 1; i >= 0; i--) {
        const BoxHit& b = g.boxHits[(size_t)i];
        if (PtIn(b.r, pt)) {
            int id = b.id;
            if (!BoxEnabled(id)) { BoxDisabledHint(id); ReleaseCapture(); return; }
            SetFocus(g.hwnd);
            if (g.activeBox != id) {
                if (g.activeBox) CommitBox();
                BeginBoxEdit(id, pt.x, false);
            }
            EditBox& e = g.boxEd[id];
            e.cursor = UiCursorPosInBox(id, pt.x);
            e.anchor = e.cursor;          // 按下 = 选区锚点：首击即可拖动选字（与 mp3_analyzer 一致）
            g.dragMode = 11;
            Refresh();
            return;
        }
    }
    if (g.activeBox) CommitBox();

    // 按钮
    int id = HitTestBtn(pt.x, pt.y);
    if (id > 0) {
        g.pressBtn = id;
        g.hoverBtn = id;
        Refresh();
        if (g.hwnd) UpdateWindow(g.hwnd);   // 按下瞬间立即显示“按下”配色
        switch (id) {
            case B_NEW: CmdNewChart(); break;
            case B_OPEN: CmdOpenFile(); break;
            case B_AUDIO: CmdImportAudio(); break;
            case B_SAVEJ: CmdSave(); break;
            case B_SAVEASJ: CmdSaveAs(); break;
            case B_META: CmdOpenMetaDialog(); break;
            case B_BPM: CmdOpenBpmDialog(); break;
            case B_LOUD: CmdOpenLoudDialog(); break;
            case B_HITVOL: CmdOpenHitVolumeDialog(); break;
            case B_FIT: CmdOpenFitDialog(); break;
            case B_ANALYZEKEYS: CmdAnalyzeKeyFrames(); break;
            case B_KEYS: CmdOpenKeyFrames(); break;
            case B_SHOWKEYS: ToggleShowKeyFrames(); break;
            case B_HELP: CmdOpenHelp(); break;
            case B_PLAY: TogglePlay(); break;
            case B_SPDN: SetPlaySpeed(g.playSpeed - 0.05); break;
            case B_SPDP: SetPlaySpeed(g.playSpeed + 0.05); break;
            case B_FOLLOW: g.follow = !g.follow; Refresh(); break;
            case B_SNAP: g.snapOn = !g.snapOn; Notice(g.snapOn ? L"吸附：开（拖拽对齐 1/4 拍）" : L"吸附：关", 1200); Refresh(); break;
            case B_ZOOM_IN: ZoomAt(g.pxPerSec * 1.25, (g.rcTlPlot.left + g.rcTlPlot.right) / 2); break;
            case B_ZOOM_OUT: ZoomAt(g.pxPerSec / 1.25, (g.rcTlPlot.left + g.rcTlPlot.right) / 2); break;
            case B_ZOOM_FIT: FitView(); break;
            case B_FRAME_DEC: SetFrame(g.frame - 1, true); break;
            case B_FRAME_INC: SetFrame(g.frame + 1, true); break;
            case B_LINE_PREV: CmdSwitchLine(-1); break;
            case B_LINE_NEXT: CmdSwitchLine(1); break;
            case B_LINE_ADD: CmdAddLine(); break;
            case B_LINE_DUP: CmdDuplicateLine(); break;
            case B_LINE_DEL: CmdDeleteLine(); break;
            case B_LINE_PROP: CmdOpenLineDialog(); break;
            case B_NOISE: CmdOpenNoiseDialog(); break;
            case B_LINE_COPYNOTES: CmdCopyNotes(); break;
            case B_LAYER_PREV: {
                Line& L = g.chart.CurLine();
                int n = (int)L.layers.size();
                g.chart.curLayer = ((g.chart.curLayer - 1) % n + n) % n;
                g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1; Refresh(); break;
            }
            case B_LAYER_NEXT: {
                Line& L = g.chart.CurLine();
                int n = (int)L.layers.size();
                g.chart.curLayer = (g.chart.curLayer + 1) % n;
                g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1; Refresh(); break;
            }
            case B_LAYER_ADD: CmdAddLayer(); break;
            case B_LAYER_DEL: CmdRemoveLayer(); break;
            case B_ADD_TAP: CmdQuickAddNote(1); break;
            case B_ADD_DRAG: CmdQuickAddNote(4); break;
            case B_ADD_FLICK: CmdQuickAddNote(3); break;
            case B_ADD_HOLD: CmdQuickAddNote(2); break;
            case B_NT0: CmdSetNoteType(1); break;
            case B_NT1: CmdSetNoteType(2); break;
            case B_NT2: CmdSetNoteType(3); break;
            case B_NT3: CmdSetNoteType(4); break;
            case B_N_ABOVE: CmdToggleAbove(); break;
            case B_N_FAKE: CmdToggleFake(); break;
            case B_N_COPY: CopySelection(); break;
            case B_N_CUT: CutSelection(); break;
            case B_N_PASTE: PasteClipboard(); break;
            case B_N_DUP: DuplicateSelection(); break;
            case B_N_EDIT: CmdOpenNoteDialog(true); break;
            case B_N_DEL: DeleteSelection(); break;
            case B_E_ADD: CmdOpenEventDialog(false, g.selKind == 2 ? g.selTrack : g.evTrackSel); break;
            case B_E_EDIT: CmdOpenEventDialog(true, g.selTrack); break;
            case B_E_DEL: DeleteSelection(); break;
            case B_E_DUP: DuplicateSelection(); break;
            default:
                if (id >= B_EV_ADD0 && id < B_EV_ADD0 + TR_COUNT) CmdOpenEventDialog(false, id - B_EV_ADD0);
                break;
        }
        ReleaseCapture();
        return;
    }

    // 左侧：判定线列表（像素滚动；滚轮平滑，滚动条可拖）
    if (PtIn(g.rcLineList, pt)) {
        RECT ll = g.rcLineList;
        int nLines = (int)g.chart.lines.size();
        double maxScroll = LineListMaxScrollPx();
        if (maxScroll > 0.0 && pt.x >= ll.right - 11) {
            int trackTop = 0, trackH = 0, thumbH = 0, travel = 0, thumbY = 0;
            LineListScrollMetrics(&trackTop, &trackH, &thumbH, &travel, &thumbY, &maxScroll);
            if (pt.y >= thumbY && pt.y < thumbY + thumbH) {
                // 按住滑块：记录指针相对滑块顶端的偏移，拖动时严格跟手
                g.dragMode = 12;
                g.dragStart = pt;
                g.dragOrigVal = (double)(pt.y - thumbY);
                SetCapture(g.hwnd);
                Refresh();
                return;
            }
            // 点轨道空白：滑块中心跳到指针处，并可直接接着拖
            if (travel > 0 && maxScroll > 0.0) {
                double off = (double)(pt.y - trackTop) - thumbH * 0.5;
                if (off < 0.0) off = 0.0;
                if (off > (double)travel) off = (double)travel;
                g.lineListScroll = g.lineListScrollTarget = off / (double)travel * maxScroll;
            }
            g.dragMode = 12;
            g.dragStart = pt;
            g.dragOrigVal = (double)(thumbH / 2);
            SetCapture(g.hwnd);
            Refresh();
            return;
        }
        double yContent = g.lineListScroll + (double)(pt.y - ll.top);
        int row = (int)floor(yContent / (double)LINE_ROW_H);
        if (row >= 0 && row < nLines) {
            g.chart.curLine = row;
            g.chart.curLayer = 0;
            g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1;
            Refresh();
        }
        ReleaseCapture();
        return;
    }

    // 时间轴区域
    RECT tlArea = { g.rcTimeline.left, g.rcTimeline.top, g.rcTimeline.right, g.rcTimeline.bottom };
    if (PtIn(tlArea, pt)) {
        // 横向滚动条（底条：约 14px 高，上下各放宽 3px 便于点中）
        if (pt.y >= g.rcTlHScroll.top - 3 && pt.x >= g.rcTlHScroll.left - 4 && pt.x <= g.rcTlHScroll.right + 4) {
            RECT th = ScrollThumbRect();
            int tw = g.rcTlHScroll.right - g.rcTlHScroll.left;
            int thumbW = th.right - th.left;
            int maxPix = tw - thumbW;
            if (pt.x >= th.left && pt.x <= th.right) {
                // 按住滑块：记录指针相对滑块左端的偏移，拖动时滑块严格跟手、指哪打哪
                g.dragMode = 10; g.dragStart = pt; g.dragViewStart0 = g.viewStart; g.dragOrigVal = (double)(pt.x - th.left);
                return;
            }
            // 点滑块外的轨道：滑块中心跳到指针处（不瞬移过头），并接着可拖
            if (maxPix > 0) {
                int off = ClampI(pt.x - g.rcTlHScroll.left - thumbW / 2, 0, maxPix);
                double maxStart = MaxScrollStart();
                if (maxStart > 1e-9) g.viewStart = maxStart * ((double)off / (double)maxPix);
                ClampView();
                g.dragMode = 10; g.dragStart = pt; g.dragViewStart0 = g.viewStart;
                g.dragOrigVal = (double)(pt.x - (g.rcTlHScroll.left + off));   // 指针相对新滑块左端的偏移（可为负）
                Refresh();
            }
            return;
        }
        // 时间轴头部（按钮已处理）
        if (pt.y < g.rcTlHead.bottom) { ReleaseCapture(); return; }
        // 行头
        if (pt.x < g.rcTlPlot.left) { ReleaseCapture(); return; }

        int fx = FrameOfPlotX(pt.x);
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        // 音符行
        if (pt.y >= g.rcTlNotes.top && pt.y <= g.rcTlNotes.bottom) {
            int hit = -1; bool onTail = false;
            if (HitTimelineNote(pt, &hit, &onTail)) {
                // 主页面不直接拖动修改时间/尾帧：只选中；修改位置请双击或按 Enter 打开属性弹窗
                if (shift) SelectNote(hit, true);
                else if (!IsNoteSel(hit)) SelectNote(hit, false);
                else { g.selKind = 1; g.selNoteIdx = hit; }
                Refresh();
                ReleaseCapture();
                return;
            }
            if (CtrlDown()) {                // v17：时间轴空白处 Ctrl+左键新建音符（不再用双击新建）
                g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1;
                SetFrame(fx, true);
                CmdOpenNoteDialog(false);
                ReleaseCapture();
                return;
            }
            if (shift) {
                g.dragMode = 5; g.dragBoxSel = true; g.dragStart = pt;
                g.boxSelRect.left = pt.x; g.boxSelRect.right = pt.x; g.boxSelRect.top = pt.y; g.boxSelRect.bottom = pt.y;
                return;
            }
            g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1;
            g.dragMode = 1; g.dragStart = pt;
            SelectTimelineFrame(fx);
            return;
        }
        // 事件行
        for (int t = 0; t < TR_COUNT; t++) {
            if (pt.y >= g.rcTlRows[t].top && pt.y <= g.rcTlRows[t].bottom) {
                int ht = -1, hi = -1, part = 0;
                if (HitTimelineEvent(pt, &ht, &hi, &part)) {
                    // 主页面不直接拖动事件：只选中；改起止帧/数值/缓动请双击或按 Enter 打开属性弹窗
                    SelectEvent(ht, hi);
                    Refresh();
                    ReleaseCapture();
                    return;
                }
                if (CtrlDown()) {            // v17：时间轴事件行空白处 Ctrl+左键新建事件（不再用双击新建）
                    g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1;
                    SetFrame(fx, true);
                    g.evTrackSel = t;
                    CmdOpenEventDialog(false, t);
                    ReleaseCapture();
                    return;
                }
                g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1;
                g.dragMode = 1; g.dragStart = pt;
                SelectTimelineFrame(fx);
                return;
            }
        }
        // 拍尺：拖动定位光标
        if (pt.y >= g.rcTlRuler.top && pt.y <= g.rcTlRuler.bottom) {
            if (!shift) { g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1; }
            g.dragMode = 1; g.dragStart = pt;
            SelectTimelineFrame(fx);
            return;
        }
        ReleaseCapture();
        return;
    }

    // 预览区：点选 / 拖动音符 X
    if (PtIn(g.rcPreview, pt)) {
        if (CtrlDown()) {                    // v16：Ctrl+左键在指定帧（当前帧）添加音符，X 取鼠标投影
            CmdQuickAddNoteAtMouse(pt);
            ReleaseCapture();
            return;
        }
        int li, ni;
        if (HitPreviewNote(pt, &li, &ni)) {
            // 主页面不直接拖动修改 X：只选中并把光标移到音符起始帧；修改请双击或按 Enter 打开属性弹窗
            bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            if (li != g.chart.curLine) { g.chart.curLine = li; g.chart.curLayer = 0; g.selKind = 0; g.selNotes.clear(); g.selNoteIdx = -1; g.selEvIdx = -1; }
            SelectNote(ni, shift);
            Line& L = g.chart.lines[(size_t)g.chart.curLine];
            int f0 = FrameOfBeat(L.notes[(size_t)ni].start);
            SetFrame(f0, true);
            ReleaseCapture();
            return;
        }
        ReleaseCapture();
        return;
    }
    ReleaseCapture();
}

void OnLButtonDblClk(POINT pt) {
    if (g.modal == M_NONE) {
        // 双击输入框：进入编辑并全选（直接键入即替换整段）
        for (int i = (int)g.boxHits.size() - 1; i >= 0; i--) {
            const BoxHit& b = g.boxHits[(size_t)i];
            if (PtIn(b.r, pt)) {
                int id = b.id;
                if (!BoxEnabled(id)) { BoxDisabledHint(id); return; }
                if (g.activeBox && g.activeBox != id) CommitBox();
                BeginBoxEdit(id, -1, true);
                g.dragMode = 11;
                SetCapture(g.hwnd);
                Refresh();
                return;
            }
        }
    }
    if (g.modal != M_NONE) return;
    if (g.activeBox) CommitBox();
    // 时间轴（v17：新建改由 Ctrl+左键触发，双击不再新建；双击已有音符/事件仍打开属性）
    if (pt.x >= g.rcTlPlot.left && pt.x <= g.rcTlPlot.right) {
        if (CtrlDown()) return;
        int fx = FrameOfPlotX(pt.x);
        if (pt.y >= g.rcTlNotes.top && pt.y <= g.rcTlNotes.bottom) {
            int hit = -1; bool onTail = false;
            if (HitTimelineNote(pt, &hit, &onTail)) { SelectNote(hit, false); CmdOpenNoteDialog(true); }
            return;
        }
        for (int t = 0; t < TR_COUNT; t++) {
            if (pt.y >= g.rcTlRows[t].top && pt.y <= g.rcTlRows[t].bottom) {
                int ht = -1, hi = -1, part = 0;
                if (HitTimelineEvent(pt, &ht, &hi, &part)) { SelectEvent(ht, hi); CmdOpenEventDialog(true, ht); }
                return;
            }
        }
        if (pt.y >= g.rcTlRuler.top && pt.y <= g.rcTlRuler.bottom) {
            SetFrame(fx, true);
            return;
        }
    }
    // 预览：双击音符打开属性（Ctrl+双击 = Ctrl+左键添加的备用触发：首次按下已添加，这里不再重复添加）
    if (PtIn(g.rcPreview, pt)) {
        if (CtrlDown()) return;
        int li, ni;
        if (HitPreviewNote(pt, &li, &ni)) {
            if (li != g.chart.curLine) { g.chart.curLine = li; g.chart.curLayer = 0; }
            SelectNote(ni, false);
            CmdOpenNoteDialog(true);
        }
    }
}

static void FinishDrag(bool moved) {
    if (g.dragMode == 3 || g.dragMode == 4 || g.dragMode == 6 || g.dragMode == 7 || g.dragMode == 8 || g.dragMode == 9) {
        if (!moved && g.dragPushedUndo && !g.undoStack.empty()) g.undoStack.pop_back();
        g.dragPushedUndo = false;
        if (moved) {
            EnsureCompiled();
            // 事件拖完后保证按 start 排序并找回选中下标
            if (g.dragMode >= 6 && g.dragMode <= 8) {
                int li, ly, tr, ei;
                if (PrimaryEvent(&li, &ly, &tr, &ei)) {
                    Line& L = g.chart.lines[(size_t)li];
                    Ev edited = L.layers[(size_t)ly].tr[tr][(size_t)ei];
                    std::vector<Ev>& v = L.layers[(size_t)ly].tr[tr];
                    SortEvents(v);
                    int idx = FindEvIndex(v, edited);
                    if (idx >= 0) g.selEvIdx = idx;
                }
            }
            SyncDirtyFromFp();
            UpdateTitle();
            Refresh();
        }
    }
}

void OnLButtonUp(POINT pt) {
    if (g.pressBtn) {
        g.pressBtn = 0;
        Refresh();
    }
    if (TextScrollDragging()) {
        TextScrollMouseUp();
        ReleaseCapture();
        Refresh();
        return;
    }
    if (g.dragHelpScroll) {                // 松开帮助窗口的纵向滚动条滑块
        g.dragHelpScroll = false;
        ReleaseCapture();
        Refresh();
        return;
    }
    if (g.modal == M_EVPOINTS && g.ptDrag) {
        // 结束拖动：按 x 重新排序并保持选中被拖的点
        g.ptDrag = false;
        double tx = g.ptEdit[(size_t)g.ptDragIdx].x, ty = g.ptEdit[(size_t)g.ptDragIdx].y;
        SortPtDraft();
        int ni = 0;
        for (size_t i = 0; i < g.ptEdit.size(); i++) {
            if (fabs(g.ptEdit[i].x - tx) < 1e-12 && fabs(g.ptEdit[i].y - ty) < 1e-12) { ni = (int)i; break; }
        }
        g.ptSel = ni;
        g.ptDragIdx = -1;
        g.ptDragChanged = false;
        RebuildPtModal();
        ReleaseCapture();
        return;
    }
    if (g.dragMode == 11) {
        if (g.activeBox) { EditBox& eb = g.boxEd[g.activeBox]; if (eb.anchor == eb.cursor) eb.anchor = -1; }   // 只是单击：不算选区
        g.dragMode = 0; ReleaseCapture(); Refresh(); return;
    }
    if (g.dragMode == 1) { g.dragMode = 0; ReleaseCapture(); Refresh(); return; }
    if (g.dragMode == 5) {
        // 框选音符
        int x0 = g.boxSelRect.left < g.boxSelRect.right ? g.boxSelRect.left : g.boxSelRect.right;
        int x1 = g.boxSelRect.left < g.boxSelRect.right ? g.boxSelRect.right : g.boxSelRect.left;
        if (x1 - x0 >= 4) {
            int fA = FrameOfPlotX(x0), fB = FrameOfPlotX(x1);
            if (fA > fB) std::swap(fA, fB);
            Line& L = g.chart.CurLine();
            for (int i = 0; i < (int)L.notes.size(); i++) {
                int f0, f1;
                NoteFrameRange(L, L.notes[(size_t)i], &f0, &f1);
                if (f1 >= fA && f0 <= fB) {
                    if (!IsNoteSel(i)) SelectNote(i, true);
                }
            }
            if (!g.selNotes.empty()) Notice(WFormat(L"框选了 %d 个音符", (int)g.selNotes.size()), 1500);
        }
        g.dragMode = 0; g.dragBoxSel = false;
        ReleaseCapture();
        Refresh();
        return;
    }
    if (g.dragMode == 12) { g.dragMode = 0; ReleaseCapture(); Refresh(); return; }
    if (g.dragMode == 10) { g.dragMode = 0; ReleaseCapture(); Refresh(); return; }
    if (g.dragMode == 3 || g.dragMode == 4 || g.dragMode == 6 || g.dragMode == 7 || g.dragMode == 8 || g.dragMode == 9) {
        FinishDrag(g.dragMoved != 0);
        g.dragMode = 0;
        ReleaseCapture();
        Refresh();
        return;
    }
    (void)pt;
    ReleaseCapture();
}

static void ShowContextMenu(POINT pt) {
    if (g.modal != M_NONE) return;   // 对话框内右键不再关闭窗口
    if (g.activeBox) CommitBox();
    HMENU menu = CreatePopupMenu();
    int ctxNote = -1, ctxTrack = -1, ctxEv = -1;
    bool inPreview = PtIn(g.rcPreview, pt);
    if (inPreview) {
        if (!HitPreviewNote(pt, &ctxNote, NULL)) ctxNote = -1;
    } else if (pt.x >= g.rcTlPlot.left && pt.y >= g.rcTlNotes.top && pt.y <= g.rcTlNotes.bottom) {
        bool tail = false;
        if (HitTimelineNote(pt, &ctxNote, &tail)) ctxNote = ctxNote; else ctxNote = -1;
    } else {
        for (int t = 0; t < TR_COUNT; t++) {
            if (pt.y >= g.rcTlRows[t].top && pt.y <= g.rcTlRows[t].bottom) {
                int part = 0;
                if (HitTimelineEvent(pt, &ctxTrack, &ctxEv, &part)) { /* hit */ }
                else { ctxTrack = t; ctxEv = -1; }
                break;
            }
        }
    }
    const int CM_NOTE_EDIT = 1, CM_COPY = 2, CM_CUT = 3, CM_PASTE = 4, CM_DUP = 5, CM_DEL = 6;
    const int CM_TYPE0 = 7, CM_TYPE1 = 8, CM_TYPE2 = 9, CM_TYPE3 = 10;
    const int CM_ABOVE = 11, CM_FAKE = 12, CM_ADD_NOTE = 13, CM_EV_EDIT = 14, CM_EV_DUP = 15, CM_EV_DEL = 16;
    const int CM_EV_ADD0 = 40;
    if (ctxNote >= 0) {
        AppendMenuW(menu, MF_STRING, CM_NOTE_EDIT, L"编辑音符属性 (Enter)");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, CM_TYPE0, L"类型 → Tap");
        AppendMenuW(menu, MF_STRING, CM_TYPE1, L"类型 → Hold");
        AppendMenuW(menu, MF_STRING, CM_TYPE2, L"类型 → Flick");
        AppendMenuW(menu, MF_STRING, CM_TYPE3, L"类型 → Drag");
        AppendMenuW(menu, MF_STRING, CM_ABOVE, L"切换 上/下方");
        AppendMenuW(menu, MF_STRING, CM_FAKE, L"切换 假音符(Fake)");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, CM_COPY, L"复制 (Ctrl+C)");
        AppendMenuW(menu, MF_STRING, CM_CUT, L"剪切 (Ctrl+X)");
        AppendMenuW(menu, MF_STRING, CM_DUP, L"克隆到当前帧 (Ctrl+D)");
        AppendMenuW(menu, MF_STRING, CM_DEL, L"删除 (Del)");
    } else if (ctxEv >= 0) {
        AppendMenuW(menu, MF_STRING, CM_EV_EDIT, L"编辑事件属性 (Enter)");
        AppendMenuW(menu, MF_STRING, CM_EV_DUP, L"克隆到当前帧 (Ctrl+D)");
        AppendMenuW(menu, MF_STRING, CM_EV_DEL, L"删除 (Del)");
    } else if (ctxTrack >= 0) {
        wchar_t buf[128];
        _snwprintf(buf, 127, L"在此帧（%d）添加 %s 事件…", FrameOfPlotX(pt.x), TrackName(ctxTrack));
        buf[127] = 0;
        AppendMenuW(menu, MF_STRING, CM_EV_ADD0 + ctxTrack, buf);
        AppendMenuW(menu, MF_STRING, CM_ADD_NOTE, L"在此帧添加音符（详细对话框）…");
        AppendMenuW(menu, MF_STRING, CM_PASTE, L"粘贴音符到当前帧 (Ctrl+V)");
    } else if (pt.y >= g.rcTlNotes.top - 20 && pt.y <= g.rcTlRows[4].bottom + 40) {
        AppendMenuW(menu, MF_STRING, CM_ADD_NOTE, L"在此帧添加音符（详细对话框）…");
        wchar_t buf[64];
        _snwprintf(buf, 63, L"在此帧（%d）快速添加 Tap (Q)", FrameOfPlotX(pt.x));
        buf[63] = 0;
        AppendMenuW(menu, MF_STRING, CM_EV_ADD0 + 9, buf);
        AppendMenuW(menu, MF_STRING, CM_PASTE, L"粘贴音符 (Ctrl+V)");
    } else {
        DestroyMenu(menu);
        return;
    }
    POINT sp = pt;
    ClientToScreen(g.hwnd, &sp);
    int cmd = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_LEFTALIGN, sp.x, sp.y, 0, g.hwnd, nullptr);
    DestroyMenu(menu);
    if (cmd == 0) return;
    if (ctxNote >= 0) {
        int li = inPreview ? (g.chart.curLine) : g.chart.curLine;
        // 预览点中的音符可能在别的线
        if (inPreview) {
            int pLi = -1, pNi = -1;
            if (HitPreviewNote(pt, &pLi, &pNi)) li = pLi;
        }
        if (li != g.chart.curLine) { g.chart.curLine = li; g.chart.curLayer = 0; g.selKind = 0; g.selNotes.clear(); }
        if (!IsNoteSel(ctxNote)) SelectNote(ctxNote, false);
    }
    switch (cmd) {
        case CM_NOTE_EDIT: CmdOpenNoteDialog(true); break;
        case CM_TYPE0: CmdSetNoteType(1); break;
        case CM_TYPE1: CmdSetNoteType(2); break;
        case CM_TYPE2: CmdSetNoteType(3); break;
        case CM_TYPE3: CmdSetNoteType(4); break;
        case CM_ABOVE: CmdToggleAbove(); break;
        case CM_FAKE: CmdToggleFake(); break;
        case CM_COPY: CopySelection(); break;
        case CM_CUT: CutSelection(); break;
        case CM_PASTE: PasteClipboard(); break;
        case CM_DUP: DuplicateSelection(); break;
        case CM_DEL: DeleteSelection(); break;
        case CM_ADD_NOTE: {
            int fx = FrameOfPlotX(pt.x);
            int dummy = 0;
            if (HitTimelineNote(pt, &dummy, nullptr)) fx = FrameOfBeat(g.chart.CurLine().notes[(size_t)dummy].start);
            SetFrame(fx, true);
            CmdOpenNoteDialog(false);
            break;
        }
        case CM_EV_EDIT: CmdOpenEventDialog(true, g.selTrack); break;
        case CM_EV_DUP: DuplicateSelection(); break;
        case CM_EV_DEL: DeleteSelection(); break;
        default:
            if (cmd == CM_EV_ADD0 + 9) {
                SetFrame(FrameOfPlotX(pt.x), true);
                CmdQuickAddNote(1);
            } else if (cmd >= CM_EV_ADD0 && cmd < CM_EV_ADD0 + 9) {
                int tr = cmd - CM_EV_ADD0;
                SetFrame(FrameOfPlotX(pt.x), true);
                CmdOpenEventDialog(false, tr);
            }
            break;
    }
}

void OnRButtonDown(POINT pt) {
    ShowContextMenu(pt);
}

void OnMouseMove(POINT pt, bool capture) {
    (void)capture;
    g.lastMouse = pt;

    if (TextScrollDragging()) { TextScrollMouseMove(pt); return; }
    // 模态框
    if (g.modal != M_NONE) {
        if (g.dragHelpScroll) {            // v14：拖帮助窗口的纵向滚动条滑块
            int off = pt.y - g.dragHelpGrab - g.rcHelpTrack.top;
            int maxS = g.dragHelpMax, travel = g.dragHelpTravel;
            int sc = 0;
            if (travel > 0 && maxS > 0) sc = (int)floor((double)off * maxS / travel + 0.5);
            if (sc < 0) sc = 0;
            if (sc > maxS) sc = maxS;
            if (sc != g.helpScroll) { g.helpScroll = sc; Refresh(); }
            return;
        }
        if (g.modal == M_EVPOINTS) {
            if (g.ptDrag && g.ptDragIdx >= 0 && g.ptDragIdx < (int)g.ptEdit.size()) {
                RECT plot;
                CurvePlotRectFor(g.rcPtPrev, &plot);
                double nx = (double)(pt.x - plot.left) / (plot.right - plot.left);
                double ny = g.ptPrevYMin + (double)(plot.bottom - pt.y) / (plot.bottom - plot.top);
                double nxv = FreePtX(g.ptEdit, g.ptDragIdx, nx + g.ptDragOffX);
                double nyv = ClampD(ny + g.ptDragOffY, 0.0, 1.0);
                if (fabs(nxv - g.ptEdit[(size_t)g.ptDragIdx].x) > 1e-12 || fabs(nyv - g.ptEdit[(size_t)g.ptDragIdx].y) > 1e-12) {
                    if (!g.ptDragChanged) {
                        PushPtUndoSnap(g.ptDragSnap);
                        g.ptDragChanged = true;
                    }
                    g.ptEdit[(size_t)g.ptDragIdx].x = nxv;
                    g.ptEdit[(size_t)g.ptDragIdx].y = nyv;
                }
                if (g.ptSel == g.ptDragIdx && g.fields.size() >= 2) {
                    g.fields[0].text = FmtNum(g.ptEdit[(size_t)g.ptDragIdx].x * 100.0);
                    g.fields[1].text = FmtNum(g.ptEdit[(size_t)g.ptDragIdx].y * 100.0);
                }
                Refresh();
                return;
            }
            if (PtIn(g.rcPtPrev, pt)) { Refresh(); return; }   // 刷新灰色幽灵点/悬停高亮
        }
        if (g.dragMode == 11 && g.activeBox) {
            EditBox& e = g.boxEd[g.activeBox];
            e.cursor = UiCursorPosInBox(g.activeBox, pt.x);
            Refresh();
            return;
        }
        int id = g.modal == M_HELP ? 0 : HitTestBtn(pt.x, pt.y);
        bool overBox = false;
        for (size_t i = 0; i < g.boxHits.size(); i++) {
            if (PtIn(g.boxHits[i].r, pt) || (g.boxHits[i].arrows && (PtIn(g.boxHits[i].up, pt) || PtIn(g.boxHits[i].down, pt)))) { overBox = true; break; }
        }
        if (overBox) id = 0;
        if (id != g.hoverBtn) { g.hoverBtn = id; g.hoverSince = GetTickCount64(); g.tipVisible = false; Refresh(); }
        return;
    }

    if (g.dragMode == 11 && g.activeBox) {
        EditBox& e = g.boxEd[g.activeBox];
        e.cursor = UiCursorPosInBox(g.activeBox, pt.x);
        Refresh();
        return;
    }
    if (g.dragMode == 2) {
        g.viewStart = g.dragViewStart0 - (double)(pt.x - g.dragStart.x) / g.pxPerSec;
        ClampView();
        Refresh();
        return;
    }
    if (g.dragMode == 1) {
        int fx = FrameOfPlotX(pt.x);
        if (g.playing) StopPlayback();
        SeekFrame(fx, false);
        return;
    }
    if (g.dragMode == 5) {
        int cx = pt.x, cy = pt.y;
        if (cx < g.rcTlPlot.left) cx = g.rcTlPlot.left;
        if (cx > g.rcTlPlot.right) cx = g.rcTlPlot.right;
        if (cy < g.rcTlNotes.top) cy = g.rcTlNotes.top;
        if (cy > g.rcTlNotes.bottom) cy = g.rcTlNotes.bottom;
        g.boxSelRect.right = cx; g.boxSelRect.bottom = cy;
        Refresh();
        return;
    }
    if (g.dragMode == 12) {
        // 拖动左侧判定线列表滚动条滑块：滑块顶端严格跟手
        int trackTop = 0, trackH = 0, thumbH = 0, travel = 0, thumbY = 0;
        double maxScroll = 0.0;
        LineListScrollMetrics(&trackTop, &trackH, &thumbH, &travel, &thumbY, &maxScroll);
        if (travel > 0 && maxScroll > 0.0) {
            double off = (double)pt.y - g.dragOrigVal - (double)trackTop;
            if (off < 0.0) off = 0.0;
            if (off > (double)travel) off = (double)travel;
            g.lineListScroll = g.lineListScrollTarget = off / (double)travel * maxScroll;
            Refresh();
        }
        return;
    }
    if (g.dragMode == 10) {
        int tw = g.rcTlHScroll.right - g.rcTlHScroll.left;
        double vis = (double)(g.rcTlPlot.right - g.rcTlPlot.left) / g.pxPerSec;
        double dur = TotalDuration();
        int thumbW = 24;
        if (dur > 0.0 && vis < dur) {
            thumbW = (int)((double)tw * vis / dur + 0.5);
            if (thumbW < 24) thumbW = 24;
        } else thumbW = tw;
        if (thumbW > tw) thumbW = tw;
        int maxPix = tw - thumbW;
        double maxStart = MaxScrollStart();
        if (maxPix > 0 && maxStart > 1e-9) {
            // dragOrigVal = 按下时指针相对滑块左端的偏移 → 指针当前位置对应的滑块左端 = pt.x − dragOrigVal
            double off = (double)(pt.x - g.rcTlHScroll.left) - g.dragOrigVal;
            if (off < 0) off = 0;
            if (off > maxPix) off = maxPix;
            g.viewStart = off / maxPix * maxStart;
            ClampView();
            Refresh();
        }
        return;
    }
    if (g.dragMode == 3 || g.dragMode == 4) {
        if (g.selLine < 0 || g.selLine >= (int)g.chart.lines.size()) return;
        Line& L = g.chart.lines[(size_t)g.selLine];
        int delta = FrameOfPlotX(pt.x) - g.dragStartFrame;
        if (delta == 0 && !g.dragMoved) return;
        int maxF = MaxFrame();
        if (maxF < 1) maxF = 1 << 29;
        if (g.dragMode == 4) {
            if (g.dragNoteIdx.empty()) return;
            int ix = g.dragNoteIdx[0];
            if (ix < 0 || ix >= (int)L.notes.size()) return;
            Note& n = L.notes[(size_t)ix];
            if (n.type != 2) return;
            int origS = (int)g.dragOrigStart[0], origE = (int)g.dragOrigEnd[0];
            int newE = origE + delta;
            if (g.snapOn) newE = SnapFrame(newE, true);
            if (newE <= origS) newE = origS + 1;
            if (newE > maxF) newE = maxF;
            if (newE <= origS) return;
            Fp128 oldH = FpOfNote(L, n);
            n.end = BeatOfFrame(newE);
            if (n.end <= n.start) n.end = n.start + 0.001;
            FpSub(oldH); FpAdd(FpOfNote(L, n));
        } else {
            // 平移整组音符（保持相对间距；吸附以主音符为准）
            int primary = -1;
            for (size_t k = 0; k < g.dragNoteIdx.size(); k++) if (g.dragNoteIdx[k] == g.selNoteIdx) primary = (int)k;
            if (primary < 0 && !g.dragNoteIdx.empty()) primary = 0;
            if (primary < 0) return;
            int snappedDelta = delta;
            if (g.snapOn) {
                int target = SnapFrame((int)g.dragOrigStart[(size_t)primary] + delta, true);
                snappedDelta = target - (int)g.dragOrigStart[(size_t)primary];
            }
            // 计算整体可移动范围（不能 <0 或超过音频结尾）
            int minStart = 1 << 30, maxEnd = -(1 << 30);
            for (size_t k = 0; k < g.dragNoteIdx.size(); k++) {
                if ((int)g.dragOrigStart[k] < minStart) minStart = (int)g.dragOrigStart[k];
                if ((int)g.dragOrigEnd[k] > maxEnd) maxEnd = (int)g.dragOrigEnd[k];
            }
            if (minStart + snappedDelta < 0) snappedDelta = -minStart;
            if (maxF < (1 << 29) && maxEnd + snappedDelta > maxF) snappedDelta = maxF - maxEnd;
            for (size_t k = 0; k < g.dragNoteIdx.size(); k++) {
                int ix = g.dragNoteIdx[k];
                if (ix < 0 || ix >= (int)L.notes.size()) continue;
                Note& n = L.notes[(size_t)ix];
                Fp128 oldH = FpOfNote(L, n);
                int nf0 = (int)g.dragOrigStart[k] + snappedDelta;
                int nf1 = (int)g.dragOrigEnd[k] + snappedDelta;
                if (nf0 < 0) nf0 = 0;
                n.start = BeatOfFrame(nf0);
                if (n.type == 2) {
                    n.end = BeatOfFrame(nf1);
                    if (n.end <= n.start) n.end = n.start + 0.001;
                } else n.end = n.start;
                FpSub(oldH); FpAdd(FpOfNote(L, n));
            }
        }
        g.dragMoved = 1;
        g.chartRev++;
        SyncDirtyFromFp();
        EnsureCompiled();
        Refresh();
        return;
    }
    if (g.dragMode == 6 || g.dragMode == 7 || g.dragMode == 8) {
        if (g.selLine < 0 || g.selLine >= (int)g.chart.lines.size()) return;
        Line& L = g.chart.lines[(size_t)g.selLine];
        if (g.chart.curLayer < 0 || g.chart.curLayer >= (int)L.layers.size()) return;
        std::vector<Ev>& v = L.layers[(size_t)g.chart.curLayer].tr[g.selTrack];
        if (g.dragEvIdx < 0 || g.dragEvIdx >= (int)v.size() || g.dragEvS.empty()) return;
        int delta = FrameOfPlotX(pt.x) - g.dragStartFrame;
        if (delta == 0 && !g.dragMoved) return;
        int origS = (int)g.dragEvS[0], origE = (int)g.dragEvE[0];
        int maxF = MaxFrame();
        int ns = origS, ne = origE;
        if (g.dragMode == 6) {
            if (g.snapOn) {
                int target = SnapFrame(origS + delta, true);
                delta = target - origS;
            }
            ns = origS + delta; ne = origE + delta;
            if (ns < 0) { ne -= ns; ns = 0; }
            if (maxF > 0 && ne > maxF) { int sh = ne - maxF; ne = maxF; ns -= sh; if (ns < 0) ns = 0; }
        } else if (g.dragMode == 7) {
            ns = origS + delta;
            if (g.snapOn) ns = SnapFrame(ns, true);
            if (ns < 0) ns = 0;
            if (ns > origE) ns = origE;
        } else {
            ne = origE + delta;
            if (g.snapOn) ne = SnapFrame(ne, true);
            if (ne < origS) ne = origS;
            if (maxF > 0 && ne > maxF) ne = maxF;
            if (ne < origS) ne = origS;
        }
        Ev& ev = v[(size_t)g.dragEvIdx];
        Fp128 oldH = FpOfEv(L, g.chart.curLayer, g.selTrack, ev);
        ev.start = BeatOfFrame(ns);
        ev.end = BeatOfFrame(ne);
        if (ev.end < ev.start) ev.end = ev.start;
        FpSub(oldH); FpAdd(FpOfEv(L, g.chart.curLayer, g.selTrack, ev));
        g.dragMoved = 1;
        g.chartRev++;
        SyncDirtyFromFp();
        EnsureCompiled();
        Refresh();
        return;
    }
    if (g.dragMode == 9) {
        if (g.selLine < 0 || g.selLine >= (int)g.chart.lines.size()) return;
        Line& L = g.chart.lines[(size_t)g.selLine];
        double scale = g.previewScale > 0.01 ? g.previewScale : 1.0;
        double dx = (double)(pt.x - g.dragStart.x) / scale;
        if (dx == 0 && !g.dragMoved) return;
        for (size_t k = 0; k < g.dragNoteIdx.size(); k++) {
            int ix = g.dragNoteIdx[k];
            if (ix < 0 || ix >= (int)L.notes.size()) continue;
            double nx = g.dragOrigStart[k] + dx;
            if (g.snapOn) nx = floor(nx / 5.0 + 0.5) * 5.0;
            else nx = floor(nx + 0.5);
            if (nx < -675) nx = -675;
            if (nx > 675) nx = 675;
            Note& dn = L.notes[(size_t)ix];
            Fp128 oldH = FpOfNote(L, dn);
            dn.x = nx;
            FpSub(oldH); FpAdd(FpOfNote(L, dn));
        }
        g.dragMoved = 1;
        g.chartRev++;
        SyncDirtyFromFp();
        EnsureCompiled();
        Refresh();
        return;
    }

    // 悬停
    int id = HitTestBtn(pt.x, pt.y);
    int kfFrame = -1;
    if (id == 0 && g.modal == M_NONE && g.showKeyFrames && g.doc.hasAudio && !g.keyFrames.empty() &&
        pt.x >= g.rcTlPlot.left && pt.x <= g.rcTlPlot.right &&
        pt.y >= g.rcTlKeys.top - 4 && pt.y <= g.rcTlKeys.bottom + 4) {
        double tm = g.viewStart + (double)(pt.x - g.rcTlPlot.left) / (g.pxPerSec > 0.0001 ? g.pxPerSec : 1.0);
        int tf = (int)floor(tm * 1000.0 + 0.5);
        int tolMs = (int)ceil(5.0 * 1000.0 / (g.pxPerSec > 0.0001 ? g.pxPerSec : 1.0)) + 1;
        int best = -1, bestD = 0x7fffffff;
        size_t lo = 0, hi = g.keyFrames.size();
        while (lo < hi) {
            size_t mid = (lo + hi) >> 1;
            if (g.keyFrames[mid].frame < tf) lo = mid + 1; else hi = mid;
        }
        for (int di = -1; di <= 1; di++) {
            long long ix = (long long)lo + di;
            if (ix < 0 || ix >= (long long)g.keyFrames.size()) continue;
            int df = abs(g.keyFrames[(size_t)ix].frame - tf);
            if (df < bestD) { bestD = df; best = g.keyFrames[(size_t)ix].frame; }
        }
        if (best >= 0 && bestD <= tolMs) { kfFrame = best; id = 900000; }
    }
    int prevKfTip = g.kfTipFrame;
    if (kfFrame >= 0) g.kfTipFrame = kfFrame;
    if (id != g.hoverBtn || (id == 900000 && kfFrame != prevKfTip)) {
        g.hoverBtn = id;
        g.hoverSince = GetTickCount64();
        g.tipVisible = false;
        Refresh();
    } else if (id == 0 && g.kfTipFrame != -1) {
        g.kfTipFrame = -1;
    }
}

void OnMouseWheel(int delta, POINT pt, bool ctrl) {
    if (g.modal == M_HELP) {               // v14：帮助窗口滚轮上下滚动
        int step = (delta > 0 ? -1 : 1) * g.helpLineH * 3;
        g.helpScroll += step;
        if (g.helpScroll < 0) g.helpScroll = 0;
        if (g.helpScroll > g.helpMaxScroll) g.helpScroll = g.helpMaxScroll;
        Refresh();
        return;
    }
    if ((g.modal == M_EVENT_ADD || g.modal == M_EVENT_EDIT) && PtIn(g.rcEvPrev, pt)) {
        // 变化曲线预览：滚轮按实际滚动量连续平滑平移纵轴（普通滚轮一格约 4%，触控板小步长也按比例），不限制范围
        g.evPrevYMin += (double)delta / 120.0 * 0.04;
        Refresh();
        return;
    }
    if (g.modal == M_EVPOINTS) {
        if (PtIn(g.rcPtPrev, pt)) {
            g.ptPrevYMin += (double)delta / 120.0 * 0.04;
            Refresh();
        }
        return;
    }
    if (g.modal != M_NONE) return;
    if (g.activeBox) CommitBox();          // 与 mp3_analyzer 一致：滚轮前先提交输入框
    if (PtIn(g.rcLineList, pt)) {
        double maxScroll = LineListMaxScrollPx();
        if (maxScroll > 0.0 && delta != 0) {
            // 连续滚动：按实际滚动量累计目标像素；OnTimer 里向目标平滑逼近，不再一格一行地跳
            g.lineListScrollTarget -= (double)delta / 120.0 * 72.0;
            if (g.lineListScrollTarget < 0.0) g.lineListScrollTarget = 0.0;
            if (g.lineListScrollTarget > maxScroll) g.lineListScrollTarget = maxScroll;
            Refresh();
        }
        return;
    }
    RECT tlArea = { g.rcTimeline.left, g.rcTlHead.top, g.rcTimeline.right, g.rcTimeline.bottom };
    // 与 AAr 一致：Ctrl+滚轮在窗口任意位置都以鼠标光标的横坐标为时间锚点（含底部拖动条上）
    if (ctrl) {
        g.lastMouse = pt;
        ZoomAt(g.pxPerSec * (delta > 0 ? 1.25 : 0.8), pt.x);
        return;
    }
    if (PtIn(tlArea, pt)) {
        g.viewStart -= (double)delta / 120.0 * 90.0 / g.pxPerSec;
        ClampView();
        Refresh();
    }
}

void OnMiddleDown(POINT pt) {
    if (g.modal != M_NONE) return;
    if (g.activeBox) CommitBox();
    g.dragMode = 2;
    g.dragStart = pt;
    g.dragViewStart0 = g.viewStart;
    SetCapture(g.hwnd);
}

void OnMiddleUp(POINT pt) {
    (void)pt;
    if (g.dragMode == 2) { g.dragMode = 0; ReleaseCapture(); Refresh(); }
}

void OnMouseMoveWrap(POINT pt) {
    OnMouseMove(pt, false);
}

// ---------------------------------------------------------------- 定时器 / 拖放
void OnTimer() {
    // 左侧判定线列表的连续平滑滚动：每 20ms 向目标像素逼近，滚轮/自动跟随时不再整行跳
    bool llAnim = false;
    if (g.modal == M_NONE) {
        double maxS = LineListMaxScrollPx();
        if (g.lineListScrollTarget < 0.0) g.lineListScrollTarget = 0.0;
        if (g.lineListScrollTarget > maxS) g.lineListScrollTarget = maxS;
        double d = g.lineListScrollTarget - g.lineListScroll;
        if (fabs(d) > 0.05) {
            if (fabs(d) <= 0.35) g.lineListScroll = g.lineListScrollTarget;
            else g.lineListScroll += d * 0.36;
            llAnim = true;
        }
    }
    if (g.kfBusy) {
        static ULONGLONG lastKfRepaint = 0;
        ULONGLONG nowk = GetTickCount64();
        g.kfProgress = g.kfJob.progress / 1000.0f;
        if (nowk - lastKfRepaint >= 40) {
            lastKfRepaint = nowk;
            if (g.hwnd) { g_litePaint = false; InvalidateRect(g.hwnd, nullptr, TRUE); }
        }
    }
    if (g.playing) {
        double pos = 0.0;
        double dur = PreviewEndAudio();
        if (g.doc.hasAudio) {
            g.player.Pump();
            pos = g.player.Position();
        } else {
            ULONGLONG now = GetTickCount64();
            pos = g.silentStartPos + (double)(now - g.silentStartTick) / 1000.0 * g.playSpeed;
            if (pos > dur) pos = dur;
        }
        g.playTime = pos;
        // 打击音效：有音频时已由播放器在输出 PCM 中按样本精确混音（无逐音符 waveOut 调用延迟）；
        // 无音频的静音预览才走这里按时间窗口触发。
        if (!g.doc.hasAudio) {
            if (pos < g.lastHitAudio - 0.05) g.lastHitAudio = pos;
            double a0 = g.lastHitAudio, a1 = pos;
            if (a1 > a0 && a1 - a0 < 0.5) {
                EnsureCompiled();
                for (size_t li = 0; li < g.chart.lines.size(); li++) {
                    const Line& L = g.chart.lines[li];
                    double factor = L.bpmFactor > 0.01 ? L.bpmFactor : 1.0;
                    for (size_t k = 0; k < L.notes.size(); k++) {
                        const Note& n = L.notes[k];
                        if (n.isFake) continue;
                        double hitAudio = AudioOfChartSec(g.cc.tempo.Sec(n.start, factor));
                        if (hitAudio > a0 + 0.0005 && hitAudio <= a1 + 0.006) {
                            int kind = (n.type == 3) ? HS_FLICK : ((n.type == 4) ? HS_DRAG : HS_CLICK);
                            g.hitSnd.Play(kind, (float)g.hitVolume);
                        }
                    }
                }
            }
        }
        g.lastHitAudio = pos;
        int f = FrameOfAudioSec(pos);
        int mf = MaxFrame();
        if (f > mf) f = mf;
        if (f != g.frame) {
            g.frame = f;
            SyncFrameText();
            if (g.follow) FollowFrameAnchor();
        }
        bool ended = g.doc.hasAudio ? (g.player.Finished() || pos >= dur - 0.004) : (pos >= dur - 0.004);
        if (ended) {
            if (g.doc.hasAudio) g.player.StopBuffer();
            g.playing = false;
            g.hitSnd.StopAll();
            g.effectsSince = 1e18;
            g.playTime = dur;
            int endF = FrameOfAudioSec(dur);
            if (endF > MaxFrame()) endF = MaxFrame();
            g.frame = endF;
            SyncFrameText();
            Refresh();
            return;
        }
        g_litePaint = !llAnim;
        if (g.hwnd) InvalidateRect(g.hwnd, nullptr, FALSE);
        return;
    }
    if (g.loading) {
        g.loadProgress = g.loader.progress / 1000.0f;
        Refresh();
        return;
    }
    ULONGLONG now = GetTickCount64();
    if (g.hoverBtn > 0 && !g.tipVisible && now - g.hoverSince >= 650) {
        g.tipVisible = true;
        Refresh();
    }
    if (!g.notice.empty() && now >= g.noticeUntil) {
        g.notice.clear();
        Refresh();
    }
    if (llAnim) {
        g_litePaint = false;
        if (g.hwnd) InvalidateRect(g.hwnd, nullptr, FALSE);
    }
}

void OnDropFiles(HDROP h) {
    UINT n = DragQueryFileW(h, 0xFFFFFFFF, nullptr, 0);
    if (n > 0) {
        wchar_t buf[MAX_PATH * 2];
        if (DragQueryFileW(h, 0, buf, MAX_PATH * 2 - 1) > 0) OpenAnyPath(buf);
    }
    DragFinish(h);
}

void OnMouseMoveDispatch(POINT pt) { OnMouseMoveWrap(pt); }




