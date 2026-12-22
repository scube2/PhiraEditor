// ============================================================================
//  app.cpp — 应用全局状态、命令、输入框、鼠标编辑、模态框、播放、文件读写
// ============================================================================
#include "app.h"
#include "ui.h"

App g;
bool g_litePaint = false;
static void FpRecomputeAll();
void SetFpBaseline();

App::App()
    : hwnd(nullptr), W(1366), H(740), chartRev(1), ccRev(0), dirty(false),
      fpA(0), fpB(0), baseFpA(0), baseFpB(0), audioFpA(0), audioFpB(0),
      baseAudioFpA(0), baseAudioFpB(0), srcAudioFpA(0), srcAudioFpB(0), lastAddType(1),
      loading(false), loadProgress(0), playing(false), playSpeed(1.0), hitVolume(1.0), fitTolPct(0.5), follow(true), playTime(0), lastHitAudio(0),
      frame(0), viewStart(0), pxPerSec(100.0), snapOn(false),
      selKind(0), selLine(0), selLayer(0), selTrack(0), selEvIdx(-1), selNoteIdx(-1),
      activeBox(0), dragFieldIdx(-1),
      modal(M_NONE), focusField(0), caret(0), noteTypeSel(0), aboveSel(1), evTrackSel(0), modalLineIdx(0),
      modalInt(0), editingNote(false), editingEv(false),
      helpLineH(21), helpScroll(0), helpMaxScroll(0), dragHelpScroll(false), dragHelpGrab(0), dragHelpTravel(0), dragHelpMax(0),
      tlRowH(22),
      hoverBtn(0), hoverSince(0), tipVisible(false), dragMode(0), dragMoved(0), dragPushedUndo(false), dragViewStart0(0),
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
static Fp128 FpCompute(const Chart& c) {
    Fp128 f = FpOfMeta(c);
    auto add = [&](const Fp128& x) { f.a += x.a; f.b += x.b; };
    for (size_t i = 0; i < c.bpms.size(); i++) add(FpOfBpm(c.bpms[i]));
    for (size_t li = 0; li < c.lines.size(); li++) add(FpOfLineFull(c.lines[li]));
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
    FpBuild h(0x41534D50ULL);   // ASMP
    h.U((unsigned long long)idx);
    h.I((long long)v);
    return h.out();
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

void AppDestroy() {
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
    if (was && ok && g.player.PlayFrom(t, g.playSpeed)) {
        g.playing = true; g.playTime = t; g.lastHitAudio = t;
        g.effectsSince = ChartSecOfAudio(t) - 0.001;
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
                    if (ev.start <= 1e-6 && fabs(ev.end - kBaseEndBeat) < 0.01) continue;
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

// 谱面时间轴 = 所选音频 [0, 时长]；没有音频时只按已有谱面内容回退（空谱面为 0）
double TotalDuration() {
    if (g.doc.hasAudio && !g.loading) return AudioDuration();
    double ce = ChartEndAudio();
    if (ce > 0.05) return ce + 0.05;
    return 0.0;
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
    if (!g.doc.hasAudio || g.loading) { Notice(L"请先导入音频"); return; }
    if (g.playing) { StopPlayback(); return; }
    double dur = AudioDuration();
    double t = AudioSecOfFrame(g.frame);
    if (t >= dur - 0.02) { t = 0; g.frame = 0; SyncFrameText(); }
    if (g.player.PlayFrom(t, g.playSpeed)) {
        g.playing = true;
        g.playTime = t;
        g.lastHitAudio = t;
        g.effectsSince = ChartSecOfAudio(t) - 0.001;
        Refresh();
    } else {
        Notice(L"播放失败：无法打开音频输出设备", 4000);
    }
}

void SeekFrame(int f, bool keepPlaying) {
    if (f < 0) f = 0;
    if (f > MaxFrame()) f = MaxFrame();
    g.frame = f;
    SyncFrameText();
    g.lastHitAudio = AudioSecOfFrame(f);
    if (keepPlaying && g.playing) {
        double t = AudioSecOfFrame(f), dur = AudioDuration();
        if (t >= dur - 0.02) StopPlayback();
        else {
            g.player.PlayFrom(t, g.playSpeed);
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
    if (g.playing && g.doc.hasAudio) { g.player.PlayFrom(g.playTime, g.playSpeed); g.lastHitAudio = g.playTime; g.effectsSince = ChartSecOfAudio(g.playTime) - 0.001; }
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
static bool StartAudioLoad(const std::wstring& path) {
    g.loader.Join();
    g.player.Close();
    g.hitSnd.StopAll();
    if (g.doc.hasAudio) { ac_free_audio(&g.doc.audio); g.doc.hasAudio = false; }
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
    double v = (double)s * gain;
    if (v > 32767.0) v = 32767.0;
    else if (v < -32768.0) v = -32768.0;
    int r = (int)floor(v + 0.5);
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
    if (fabs(db) < 1e-9) { Notice(L"响度变化为 0 dB，没有修改"); return false; }
    size_t s0 = 0, s1 = 0;
    if (!SampleRangeForFrames(f0, f1, &s0, &s1)) { Notice(L"帧范围不在音频内，没有修改"); return false; }
    double gain = pow(10.0, db / 20.0);
    int16_t* pcm = g.doc.audio.pcm;
    bool changed = false;
    for (size_t i = s0; i < s1; i++) {
        if (ScaleSampleByGain(pcm[i], gain) != pcm[i]) { changed = true; break; }
    }
    if (!changed) { Notice(L"该范围内的样本没有变化（0 dB 或已到 16 位削波上限）"); return false; }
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
    for (size_t i = s0; i < s1; i++) {
        int16_t old = pcm[i];
        int16_t nv = ScaleSampleByGain(old, gain);
        if (nv == old) continue;
        Fp128 h0 = FpOfAudioSample(i, old), h1 = FpOfAudioSample(i, nv);
        g.audioFpA += h1.a - h0.a; g.audioFpB += h1.b - h0.b;
        pcm[i] = nv;
    }
    RebuildPlayerForAudio();
    SyncDirtyFromFp();
    UpdateTitle();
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

static bool OpenPez(const std::wstring& path) {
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
    std::vector<u8> cb;
    if (!r.Extract((size_t)iChart, cb)) { Notice(L"chart.json 解压失败", 4000); return false; }
    std::string chartText(cb.begin(), cb.end());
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
    PushUndo(L"添加事件层");
    Line& L = g.chart.CurLine();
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
            if (maxF > 0 && f0 > maxF) f0 = maxF;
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
            if (db > 24.0) db = 24.0;
            if (db < -60.0) db = -60.0;
            if (fabs(db) < 1e-9) {
                Notice(L"响度变化为 0 dB，没有修改；请输入非 0 的 dB 值");
                Refresh();
                return;
            }
            std::wstring label;
            if (f0 == 0 && maxF > 0 && f1 == maxF) label = WFormat(L"改变响度 %+.1f dB（全曲）", db);
            else if (f0 == f1) label = WFormat(L"改变响度 %+.1f dB（帧 %d）", db, f0);
            else label = WFormat(L"改变响度 %+.1f dB（帧 %d–%d）", db, f0, f1);
            if (!ApplyLoudnessDelta(f0, f1, db, label)) { Refresh(); return; }
            g.modal = M_NONE; g.activeBox = 0;
            g.frame = f0; SyncFrameText();
            Notice(WFormat(L"已改变响度 %+.1f dB：帧 %d–%d", db, f0, f1), 3000);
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
static void SelectTimelineFrame(int fx) {
    if (g.playing) StopPlayback();
    SeekFrame(fx, false);
}

void OnLButtonDown(POINT pt) {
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

    // 左侧：判定线列表
    if (PtIn(g.rcLineList, pt)) {
        int row = (pt.y - g.rcLineList.top) / 24;
        if (row >= 0 && row < (int)g.chart.lines.size()) {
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
    if (g.modal != M_NONE) { ModalCancel(); return; }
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
    if (id != g.hoverBtn) {
        g.hoverBtn = id;
        g.hoverSince = GetTickCount64();
        g.tipVisible = false;
        Refresh();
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
    if (g.playing) {
        g.player.Pump();
        double pos = g.player.Position();
        double dur = AudioDuration();
        g.playTime = pos;
        // 打击音效：音符到判定线的时刻（当前音频时间窗口内）触发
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
        g.lastHitAudio = pos;
        int f = FrameOfAudioSec(pos);
        int mf = MaxFrame();
        if (f > mf) f = mf;
        if (f != g.frame) {
            g.frame = f;
            SyncFrameText();
            if (g.follow) EnsureFrameVisible();
        }
        if (g.player.Finished() || pos >= dur - 0.004) {
            g.player.StopBuffer();
            g.playing = false;
            g.hitSnd.StopAll();
            g.effectsSince = 1e18;
            g.frame = MaxFrame();
            SyncFrameText();
            Refresh();
            return;
        }
        g_litePaint = true;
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