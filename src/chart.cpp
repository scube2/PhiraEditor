// ============================================================================
//  chart.cpp — Phira 谱面模型读写（chart.json / info.yml；字段沿用 RPE 约定，兼容旧版 Phigros 导入）
// ============================================================================
#include "chart.h"
#include "eval.h"
#include <functional>

// ---------------------------------------------------------------- 工具
const wchar_t* TrackName(int track) {
    switch (track) {
        case TR_ALPHA: return L"透明度";
        case TR_MOVEX: return L"移动X";
        case TR_MOVEY: return L"移动Y";
        case TR_ROTATE: return L"旋转";
        case TR_SPEED: return L"流速";
        default: return L"?";
    }
}

std::wstring NoteTypeName(int type) {
    switch (type) {
        case 1: return L"Tap";
        case 2: return L"Hold";
        case 3: return L"Flick";
        case 4: return L"Drag";
        default: return L"?";
    }
}

std::wstring EvDesc(const Ev& ev) {
    if (ev.curve == CM_POINTS)
        return WFormat(L"%.10g→%.10g 点描述(%d点/%s) @拍%.6g–%.6g", ev.s, ev.e, (int)ev.cpts.size() + 2,
                       ev.pointInterp ? L"折线" : L"多项式", ev.start, ev.end);
    if (ev.curve == CM_EXPR)
        return WFormat(L"%.10g→%.10g 表达式 @拍%.6g–%.6g", ev.s, ev.e, ev.start, ev.end);
    return WFormat(L"%.10g→%.10g 缓动%d @拍%.6g–%.6g", ev.s, ev.e, ev.easing, ev.start, ev.end);
}

static void SortEv(std::vector<Ev>& v) {
    std::stable_sort(v.begin(), v.end(), [](const Ev& a, const Ev& b) { return a.start < b.start; });
}
void SortEvents(std::vector<Ev>& v) { SortEv(v); }

static double GcdD(double a, double b) {
    int x = (int)floor(a + 0.5), y = (int)floor(b + 0.5);
    if (x < 0) x = -x;
    if (y < 0) y = -y;
    while (y) { int t = x % y; x = y; y = t; }
    return x > 0 ? (double)x : 1.0;
}

double BeatFromTriple(double i, double n, double d) {
    if (d == 0) d = 1;
    return i + n / d;
}

// 拍 → [i, n, d]，分母 9600，约分
Json JsonOfBeat(double beat) {
    const int den = 9600;
    long long total = (long long)floor(beat * den + 0.5);
    long long whole = total / den;
    long long num = total - whole * den;
    if (num < 0) { whole -= 1; num += den; }
    if (num == 0) whole = total / den;   // 整除时
    long long d = den;
    long long a = num, b = d;
    while (b) { long long t = a % b; a = b; b = t; }
    long long g = a > 0 ? a : 1;
    Json arr = Json::Arr();
    arr.Push(Json::Int(whole));
    arr.Push(Json::Int(num / g));
    arr.Push(Json::Int(d / g));
    return arr;
}

double BeatFromJson(const Json* j, double def) {
    if (!j) return def;
    if (j->type == Json::NUM) return j->num;
    if (j->type == Json::ARR && j->arr.size() >= 3) {
        double i = j->arr[0].NumOr(0), n = j->arr[1].NumOr(0), d = j->arr[2].NumOr(1);
        return BeatFromTriple(i, n, d);
    }
    if (j->type == Json::ARR && j->arr.size() == 1) return j->arr[0].NumOr(def);
    return def;
}

double BeatFromJson(const Json& j) { return BeatFromJson(&j, 0.0); }

// ---------------------------------------------------------------- 新建谱面
Line Chart::MakeLine(const std::wstring& nm) const {
    Line l;
    l.name = nm;
    l.texture = L"line.png";
    l.anchorX = 0.5; l.anchorY = 0.5;
    l.father = -1; l.isCover = 1; l.zOrder = 0; l.bpmFactor = 1.0;
    Layer base;                 // 空事件层：新判定线没有任何事件（默认值由预览求值时的默认规则提供）
    l.layers.push_back(base);
    return l;
}

void Chart::NewDefault(const std::wstring& title) {
    *this = Chart();
    if (!title.empty()) name = title;
    lines.clear();
    lines.push_back(MakeLine(L"主判定线"));
    curLine = 0; curLayer = 0; nextUid = 1;
    lines[0].uid = nextUid++;
}

// 导出前整理事件轨：Phira 的 RPE 解析按“连续不重叠的事件序列”读取，重叠事件会让它选错。
// 空轨保持为空（不写该事件字段）；有事件的轨按起始拍排序，把空档和尾部补成等值常量事件，
// 只写到导出终点拍（谱面实际内容结束），保证每轨从 0 到终点连续、不重叠、按 startTime 递增，同时保留每条事件的缓动/贝塞尔/表达式。
static Ev MakeConstEv(double a, double b, double v) {
    Ev e; e.start = a; e.end = b; e.s = v; e.e = v; e.easing = 1;
    return e;
}
static double EvalEvCurveAtBeat(const Ev& e, double t) {
    if (e.end <= e.start) return e.e;
    double p = (t - e.start) / (e.end - e.start);
    if (p < 0) p = 0; if (p > 1) p = 1;
    ExprProgram pr;
    const ExprProgram* ppr = nullptr;
    if (e.curve == CM_EXPR && !e.expr.empty() && CompileExpr(e.expr, pr) && pr.ok) ppr = &pr;
    double amt = CurveProgress(p, e.easing, e.bez, e.bz, ppr, e.curve, e.pointInterp, &e.cpts);
    return e.s + (e.e - e.s) * amt;
}
static double EvalEvLinearForCut(const Ev& e, double t) {
    if (e.end <= e.start || fabs(e.e - e.s) < 1e-12) return (e.end <= e.start) ? e.e : e.s;
    return EvalEvCurveAtBeat(e, t);
}
static void NormalizeTrackForExport(const std::vector<Ev>& in, std::vector<Ev>& out, double exportEndBeat) {
    out.clear();
    if (in.empty() || exportEndBeat <= 0.0) return;   // 没有事件就不写任何事件（不造垫底）
    double kEnd = exportEndBeat;
    // 与编辑器内部的取值规则一致：同一时刻按加入顺序后加入的优先；任意时刻取“起始拍 <= 该时刻”的最后一个事件。
    std::vector<Ev> ev;
    for (size_t i = 0; i < in.size(); i++) {
        Ev e = in[i];
        if (e.start < 0) e.start = 0;
        if (e.end < e.start) e.end = e.start;
        ev.push_back(e);
    }
    std::stable_sort(ev.begin(), ev.end(), [](const Ev& a, const Ev& b) { return a.start < b.start; });
    // 起始拍相同的事件：后面的完全盖住前面的，只保留最后一个
    std::vector<Ev> uniq;
    for (size_t i = 0; i < ev.size(); i++) {
        if (!uniq.empty() && fabs(ev[i].start - uniq.back().start) < 1e-9) uniq.back() = ev[i];
        else uniq.push_back(ev[i]);
    }
    if (uniq.empty()) { out.push_back(MakeConstEv(0.0, kEnd, 0.0)); return; }
    if (uniq[0].start > 0.0) {
        // 第一个事件之前：按编辑器语义取第一个事件的起始值
        out.push_back(MakeConstEv(0.0, uniq[0].start, uniq[0].s));
    }
    for (size_t i = 0; i < uniq.size(); i++) {
        Ev e = uniq[i];
        double st = e.start, en = e.end;
        if (st > kEnd) break;
        double nextStart = (i + 1 < uniq.size()) ? uniq[i + 1].start : kEnd;
        if (nextStart > kEnd) nextStart = kEnd;
        if (nextStart <= st) continue;                      // 下一事件紧接着 / 超出末尾：本段没有时长
        if (en <= st) {
            // 零时长事件：整段按结束值常量处理
            out.push_back(MakeConstEv(st, nextStart, e.e));
            continue;
        }
        if (en >= nextStart) {
            // 被下一个事件截断：只保留 [st, nextStart] 这一段
            Ev seg = e;
            seg.start = st; seg.end = nextStart;
            seg.e = EvalEvLinearForCut(e, nextStart);
            out.push_back(seg);
        } else {
            out.push_back(e);
            if (nextStart > en) out.push_back(MakeConstEv(en, nextStart, e.e));   // 事件结束后保持结束值，直到下一个事件
        }
    }
    if (!out.empty() && out.back().end < kEnd) out.push_back(MakeConstEv(out.back().end, kEnd, out.back().e));
    if (out.empty()) out.push_back(MakeConstEv(0.0, kEnd, uniq[0].e));
}

// ---------------------------------------------------------------- Phira 谱面 chart.json 写出
static Json EvToJson(const Ev& ev, int track) {
    Json o = Json::Obj();
    o.Set(L"startTime", JsonOfBeat(ev.start));
    o.Set(L"endTime", JsonOfBeat(ev.end));
    o.Set(L"start", Json::Num(ev.s));
    o.Set(L"end", Json::Num(ev.e));
    int easing = ev.easing;
    if (easing < 1) easing = 1;
    if (easing > 29) easing = 29;
    o.Set(L"easingType", Json::Int(easing));
    o.Set(L"easingLeft", Json::Num(ev.easeL));
    o.Set(L"easingRight", Json::Num(ev.easeR));
    o.Set(L"linkgroup", Json::Int(0));
    // 标准事件：非流速事件写 bezier / bezierPoints；流速事件按 Phira 标准不写贝塞尔字段
    if (track != TR_SPEED) {
        if (ev.bez) {
            o.Set(L"bezier", Json::Int(1));
            Json bp = Json::Arr();
            for (int i = 0; i < 4; i++) bp.Push(Json::Num(ev.bz[i]));
            o.Set(L"bezierPoints", bp);
        } else {
            o.Set(L"bezier", Json::Int(0));
            Json bp = Json::Arr();
            for (int i = 0; i < 4; i++) bp.Push(Json::Num(0.0));
            o.Set(L"bezierPoints", bp);
        }
    }
    // 注意：这里不写 curveMode / expr / curvePoints / curveInterp 等任何私有扩展字段。
    // 表达式 / 点描述在 ChartToJson 中已烘焙成多段标准线性事件（easingType=1）。
    return o;
}

// ---- 导出拟合：把 PEr 自定义曲线烘焙成 Phira 能识别的标准线性事件 ----
static double SafeCurveProgress(const Ev& e, double p, const ExprProgram* ppr) {
    if (p < 0) p = 0; if (p > 1) p = 1;
    double amt = CurveProgress(p, e.easing, e.bez, e.bz, ppr, e.curve, e.pointInterp, &e.cpts);
    if (!(amt == amt) || amt > 1e6 || amt < -1e6) amt = p;   // 数值爆炸时退化为线性，保证导出合法
    return amt;
}

static Ev MakeStdLinEv(long long ta, long long tb, double va, double vb) {
    Ev r;
    r.start = (double)ta / 9600.0;
    r.end = (double)tb / 9600.0;
    r.s = va; r.e = vb;
    r.curve = CM_EASE;
    r.easing = 1;
    r.bez = false;
    r.easeL = 0.0; r.easeR = 1.0;
    r.pointInterp = 1;
    return r;
}

static long long TickOfBeat(double b) {
    if (b < 0) b = 0;
    return (long long)floor(b * 9600.0 + 0.5);
}

static void BakeEventToStandard(const Ev& e, int track, double fitTolPct, std::vector<Ev>& out) {
    bool needBake = (e.curve != CM_EASE) || (track == TR_SPEED && e.bez);
    if (!needBake) {
        Ev s = e;
        s.curve = CM_EASE;
        if (track == TR_SPEED) s.bez = false;   // 流速事件标准不支持贝塞尔
        out.push_back(s);
        return;
    }
    long long t0 = TickOfBeat(e.start), t1 = TickOfBeat(e.end);
    if (t1 <= t0) {
        Ev s = e;
        s.curve = CM_EASE; s.easing = 1; s.bez = false; s.easeL = 0.0; s.easeR = 1.0;
        out.push_back(s);
        return;
    }
    ExprProgram pr;
    const ExprProgram* ppr = nullptr;
    if (e.curve == CM_EXPR && !e.expr.empty() && CompileExpr(e.expr, pr) && pr.ok) ppr = &pr;
    auto F = [&](double p) -> double { return SafeCurveProgress(e, p, ppr); };
    auto pOfTick = [&](long long t) -> double {
        return (double)(t - t0) / (double)(t1 - t0);
    };
    auto ValueAt = [&](long long t) -> double {
        return e.s + (e.e - e.s) * F(pOfTick(t));
    };
    std::vector<long long> cuts;
    cuts.push_back(t0);
    if (e.curve == CM_POINTS && e.pointInterp == 1) {
        // 折线点描述：按原始折点精确拆段（只受 1/9600 拍量化影响）
        std::vector<CurvePoint> sp = e.cpts;
        std::stable_sort(sp.begin(), sp.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.x < b.x; });
        for (size_t i = 0; i < sp.size(); i++) {
            double x = sp[i].x;
            if (x <= 0.0 || x >= 1.0) continue;
            long long tt = t0 + (long long)floor((double)(t1 - t0) * x + 0.5);
            if (tt > cuts.back() && tt < t1) cuts.push_back(tt);
        }
        cuts.push_back(t1);
    } else {
        double tol = ClampD(fitTolPct, 0.01, 10.0) / 100.0;   // 进度误差上限（0~1 比例）
        const int kMaxSeg = 512;
        int segCount = 0;
        std::function<void(long long, long long, double, double, int)> rec;
        rec = [&](long long a, long long b, double fa, double fb, int depth) {
            if (segCount >= kMaxSeg || depth >= 24 || b - a <= 1) {
                cuts.push_back(b); segCount++; return;
            }
            long long m = a + (b - a) / 2;
            if (m <= a) { cuts.push_back(b); segCount++; return; }
            long long q1 = a + (b - a) / 4, q3 = b - (b - a) / 4;
            double fm = F(pOfTick(m)), f1 = F(pOfTick(q1)), f3 = F(pOfTick(q3));
            double em = fabs(fm - 0.5 * (fa + fb));
            double e1 = fabs(f1 - (0.75 * fa + 0.25 * fb));
            double e3 = fabs(f3 - (0.25 * fa + 0.75 * fb));
            double err = em > e1 ? em : e1;
            if (e3 > err) err = e3;
            if (err <= tol) { cuts.push_back(b); segCount++; return; }
            rec(a, m, fa, fm, depth + 1);
            rec(m, b, fm, fb, depth + 1);
        };
        double fA = F(0.0), fB = F(1.0);
        rec(t0, t1, fA, fB, 0);
        if (cuts.empty() || cuts.back() < t1) cuts.push_back(t1);
    }
    size_t baseSize = out.size();
    for (size_t i = 0; i + 1 < cuts.size(); i++) {
        long long a = cuts[i], b = cuts[i + 1];
        if (b <= a) continue;
        out.push_back(MakeStdLinEv(a, b, ValueAt(a), ValueAt(b)));
    }
    if (out.size() == baseSize) {
        Ev s = e;
        s.curve = CM_EASE; s.easing = 1; s.bez = false; s.easeL = 0.0; s.easeR = 1.0;
        out.push_back(s);
    }
}

static Json NoteToJson(const Note& n) {
    Json o = Json::Obj();
    o.Set(L"type", Json::Int(n.type));
    o.Set(L"above", Json::Int(n.above ? 1 : 0));
    o.Set(L"startTime", JsonOfBeat(n.start));
    o.Set(L"endTime", JsonOfBeat(n.type == 2 ? n.end : n.start));
    o.Set(L"positionX", Json::Num(n.x));
    o.Set(L"yOffset", Json::Num(n.yOff));
    o.Set(L"alpha", Json::Int((long long)floor(n.alpha + 0.5)));
    o.Set(L"size", Json::Num(n.size));
    o.Set(L"speed", Json::Num(n.speed));
    o.Set(L"isFake", Json::Int(n.isFake ? 1 : 0));
    o.Set(L"visibleTime", Json::Num(n.visibleTime));
    return o;
}

// 导出终点拍：取谱面真正内容（所有事件 + 音符）的最后结束拍；空谱面为 0（不写事件）。
// Phira 标准并不要求固定终点；每条事件轨只写到实际内容结束即可。
static double ExportEndBeat(const Chart& c) {
    double end = 0.0;
    for (size_t li = 0; li < c.lines.size(); li++) {
        const Line& L = c.lines[li];
        for (size_t k = 0; k < L.layers.size(); k++) {
            for (int t = 0; t < TR_COUNT; t++) {
                for (size_t j = 0; j < L.layers[k].tr[t].size(); j++) {
                    const Ev& ev = L.layers[k].tr[t][j];
                    if (ev.end > end) end = ev.end;
                }
            }
        }
        for (size_t j = 0; j < L.notes.size(); j++) {
            double e = (L.notes[j].type == 2) ? L.notes[j].end : L.notes[j].start;
            if (e > end) end = e;
        }
    }
    return end;
}

static Json BlockPoint(double x, double y) {
    Json p = Json::Obj();
    p.Set(L"x", Json::Num(x));
    p.Set(L"y", Json::Num(y));
    return p;
}

static Json BlockAreaToJson(const BlockArea& a) {
    Json o = Json::Obj();
    o.Set(L"topRightPercentage", BlockPoint(a.x2, a.y2));
    o.Set(L"bottomLeftPercentage", BlockPoint(a.x1, a.y1));
    o.Set(L"appearTime", Json::Num(a.appearTime));
    o.Set(L"enableTime", Json::Num(a.enableTime));
    o.Set(L"disableTime", Json::Num(a.disableTime));
    o.Set(L"disappearTime", Json::Num(a.disappearTime));
    o.Set(L"isSubtract", a.isSubtract ? Json::Bool(true) : Json::Bool(false));
    Json rots = Json::Arr();
    for (size_t i = 0; i < a.rotateEvents.size(); i++) {
        const BlockRotEv& e = a.rotateEvents[i];
        Json j = Json::Obj();
        j.Set(L"anchor", BlockPoint(e.ax, e.ay));
        j.Set(L"time", Json::Num(e.time));
        j.Set(L"easeType", Json::Int(e.ease));
        j.Set(L"rotation", Json::Num(e.rot));
        rots.Push(j);
    }
    o.Set(L"rotateEvents", rots);
    Json moves = Json::Arr();
    for (size_t i = 0; i < a.moveEvents.size(); i++) {
        const BlockMoveEv& e = a.moveEvents[i];
        Json j = Json::Obj();
        j.Set(L"endPosition", BlockPoint(e.x, e.y));
        j.Set(L"time", Json::Num(e.time));
        j.Set(L"easeTypeX", Json::Int(e.easeX));
        j.Set(L"easeTypeY", Json::Int(e.easeY));
        moves.Push(j);
    }
    o.Set(L"moveEvents", moves);
    Json scales = Json::Arr();
    for (size_t i = 0; i < a.scaleEvents.size(); i++) {
        const BlockScaleEv& e = a.scaleEvents[i];
        Json j = Json::Obj();
        j.Set(L"anchor", BlockPoint(e.ax, e.ay));
        j.Set(L"time", Json::Num(e.time));
        j.Set(L"easeTypeX", Json::Int(e.easeX));
        j.Set(L"easeTypeY", Json::Int(e.easeY));
        j.Set(L"scale", BlockPoint(e.sx, e.sy));
        scales.Push(j);
    }
    o.Set(L"scaleEvents", scales);
    return o;
}

Json ChartToJson(const Chart& c, double fitTolPct) {
    const double exportEnd = ExportEndBeat(c);
    Json root = Json::Obj();
    Json meta = Json::Obj();
    meta.Set(L"RPEVersion", Json::Int(c.rpeVersion));
    meta.Set(L"offset", Json::Int((long long)floor(c.offset + 0.5)));
    meta.Set(L"name", Json::Str(c.name));
    meta.Set(L"charter", Json::Str(c.charter));
    meta.Set(L"composer", Json::Str(c.composer));
    meta.Set(L"illustrator", Json::Str(c.illustrator));
    meta.Set(L"background", Json::Str(c.bgName.empty() ? L"default_picture.png" : c.bgName));   // v18：RPE META.background（游玩背景文件名）
    meta.Set(L"level", Json::Str(c.level));
    meta.Set(L"id", Json::Str(L"PhiEditer"));
    root.Set(L"META", meta);

    Json bpmArr = Json::Arr();
    for (size_t i = 0; i < c.bpms.size(); i++) {
        Json e = Json::Obj();
        e.Set(L"bpm", Json::Num(c.bpms[i].bpm));
        e.Set(L"startTime", JsonOfBeat(c.bpms[i].beat));
        bpmArr.Push(e);
    }
    root.Set(L"BPMList", bpmArr);

    Json jl = Json::Arr();
    for (size_t li = 0; li < c.lines.size(); li++) {
        const Line& L = c.lines[li];
        Json lo = Json::Obj();
        lo.Set(L"Group", Json::Int(0));
        lo.Set(L"Name", Json::Str(L.name));
        lo.Set(L"Texture", Json::Str(L.texture.empty() ? L"line.png" : L.texture));
        Json anc = Json::Arr();
        anc.Push(Json::Num(L.anchorX));
        anc.Push(Json::Num(L.anchorY));
        lo.Set(L"anchor", anc);

        Json layers = Json::Arr();
        for (size_t k = 0; k < L.layers.size(); k++) {
            const Layer& ly = L.layers[k];
            Json lj = Json::Obj();
            static const wchar_t* kN[5] = {L"alphaEvents", L"moveXEvents", L"moveYEvents", L"rotateEvents", L"speedEvents"};
            for (int t = 0; t < TR_COUNT; t++) {
                Json arr = Json::Arr();
                std::vector<Ev> tmp;
                NormalizeTrackForExport(ly.tr[t], tmp, exportEnd);
                if (tmp.empty()) continue;   // 该轨没有事件：按 Phira 标准省略这个字段
                std::vector<Ev> baked;
                for (size_t i = 0; i < tmp.size(); i++) BakeEventToStandard(tmp[i], t, fitTolPct, baked);
                for (size_t i = 0; i < baked.size(); i++) arr.Push(EvToJson(baked[i], t));
                lj.Set(kN[t], arr);
            }
            layers.Push(lj);
        }
        // 末尾的空事件层去掉；若所有层都空（空谱面），按标准连 eventLayers 字段也不写
        while (!layers.arr.empty() && layers.arr.back().obj.empty()) layers.arr.pop_back();
        if (!layers.arr.empty()) lo.Set(L"eventLayers", layers);
        lo.Set(L"extended", Json::Obj());
        lo.Set(L"father", Json::Int(L.father));
        lo.Set(L"isCover", Json::Int(L.isCover ? 1 : 0));
        if (L.bpmFactor != 1.0) lo.Set(L"bpmfactor", Json::Num(L.bpmFactor));
        else lo.Set(L"bpmfactor", Json::Num(1.0));
        lo.Set(L"rotateWithFather", L.rotateWithFather ? Json::Bool(true) : Json::Bool(false));
        if (L.zOrder != 0.0) lo.Set(L"zOrder", Json::Num(L.zOrder));

        Json notes = Json::Arr();
        std::vector<Note> ns = L.notes;
        std::stable_sort(ns.begin(), ns.end(), [](const Note& a, const Note& b) { return a.start < b.start; });
        for (size_t i = 0; i < ns.size(); i++) notes.Push(NoteToJson(ns[i]));
        lo.Set(L"notes", notes);
        lo.Set(L"numOfNotes", Json::Int((long long)ns.size()));
        jl.Push(lo);
    }
    root.Set(L"judgeLineList", jl);
    if (!c.blocks.empty()) {
        Json ba = Json::Arr();
        for (size_t i = 0; i < c.blocks.size(); i++) ba.Push(BlockAreaToJson(c.blocks[i]));
        root.Set(L"blockAreaList", ba);
    }
    return root;
}

// ---------------------------------------------------------------- chart.json 读入
static int IntOf(const Json* j, int def) { return j ? j->IntOr(def) : def; }
static double NumOf(const Json* j, double def) { return j && j->type == Json::NUM ? j->num : def; }

static void ParseEvents(const Json* arr, std::vector<Ev>& out) {
    out.clear();
    if (!arr || arr->type != Json::ARR) return;
    for (size_t i = 0; i < arr->arr.size(); i++) {
        const Json& e = arr->arr[i];
        if (e.type != Json::OBJ) continue;
        Ev ev;
        ev.start = BeatFromJson(e.Get(L"startTime"), 0);
        ev.end = BeatFromJson(e.Get(L"endTime"), ev.start);
        if (ev.end < ev.start) ev.end = ev.start;
        ev.s = NumOf(e.Get(L"start"), 0);
        ev.e = NumOf(e.Get(L"end"), ev.s);
        ev.easing = IntOf(e.Get(L"easingType"), 1);
        if (ev.easing < 1) ev.easing = 1;
        if (ev.easing > 29) ev.easing = 29;
        int bez = IntOf(e.Get(L"bezier"), 0);
        const Json* bp = e.Get(L"bezierPoints");
        if (bez != 0 && bp && bp->type == Json::ARR && bp->arr.size() >= 4) {
            ev.bez = true;
            for (int k = 0; k < 4; k++) ev.bz[k] = (float)bp->arr[k].NumOr(0);
        }
        ev.easeL = NumOf(e.Get(L"easingLeft"), 0.0);
        ev.easeR = NumOf(e.Get(L"easingRight"), 1.0);
        if (ev.easeL < 0) ev.easeL = 0;
        if (ev.easeR > 1) ev.easeR = 1;
        if (ev.easeR <= ev.easeL) { ev.easeL = 0.0; ev.easeR = 1.0; }
        const Json* ex = e.Get(L"expr");
        if (ex && ex->type == Json::STR) ev.expr = ex->str;
        // curveMode 缺省按旧文件推断：有点 → 点描述；有表达式 → 表达式；否则内置缓动
        ev.curve = CM_EASE;
        if (!ev.expr.empty()) ev.curve = CM_EXPR;
        const Json* cm = e.Get(L"curveMode");
        if (cm && cm->type == Json::NUM) ev.curve = ClampI((int)llround(cm->num), 0, 2);
        const Json* cpts = e.Get(L"curvePoints");
        if (cpts && cpts->type == Json::ARR) {
            ev.curve = CM_POINTS;
            ev.pointInterp = (IntOf(e.Get(L"curveInterp"), 1) != 0) ? 1 : 0;
            ev.cpts.clear();
            for (size_t k = 0; k < cpts->arr.size(); k++) {
                const Json& pt = cpts->arr[k];
                if (pt.type != Json::ARR || pt.arr.size() < 2) continue;
                double x = pt.arr[0].NumOr(0) / 100.0, y = pt.arr[1].NumOr(0) / 100.0;
                if (x <= 0) x = 1e-4;
                if (x >= 1) x = 1.0 - 1e-4;
                if (y < 0) y = 0;
                if (y > 1) y = 1;
                ev.cpts.push_back(CurvePoint(x, y));
            }
            std::stable_sort(ev.cpts.begin(), ev.cpts.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.x < b.x; });
        }
        out.push_back(ev);
    }
    SortEv(out);
}

// ---- 兼容旧版 Phigros 谱面（formatVersion 3 / 1，info.txt 里常见 Chart_IN.json），导入为 Phira 谱面 ----
// 旧版 Phigros 格式与 Phira 谱面的差异（Phira 字段约定沿用 RPE）：
//   1) 时间单位是 1/32 拍（T = 1.875/bpm 秒），Phira 用拍；
//   2) 音符 type：1 Tap / 2 Drag / 3 Hold / 4 Flick，Phira 是 1 Tap / 2 Hold / 3 Flick / 4 Drag；
//   3) positionX 乘 1350/18 = 75 得到 Phira 的 ±675 坐标；
//   4) 判定线移动事件 v3 用 [0,1] 归一化坐标（x=start/end，y=start2/end2），v1 用 x*1000+y；
//      Phira / RPE 坐标是屏幕居中：X = (x-0.5)*1350，Y = (y-0.5)*900；
//   5) 透明度事件取值 0..1，Phira 用 0..255；旋转与流速单位相同；
//   6) 旧格式没有事件层，事件是线性连续块；装换后每个事件都是线性(缓动 1)事件。
static double LegacyXCoord(const Json* x) { return ((x ? x->NumOr(0.5) : 0.5) - 0.5) * 1350.0; }
static double LegacyYCoord(const Json* y) { return ((y ? y->NumOr(0.5) : 0.5) - 0.5) * 900.0; }
static double LegacyBeatFromTicks(double ticks) {   // 与 RPE Next official-chart.mjs 一致
    double v = floor(ticks + 0.1) / 32.0;
    return v < -100.0 ? -100.0 : v;
}
static double LegacyTickToBeat(const Json* t) { return LegacyBeatFromTicks(t ? t->NumOr(0) : 0.0); }

static void LegacyMoveEvent(const Json& e, int fv, std::vector<Ev>& outX, std::vector<Ev>& outY) {
    double a = LegacyTickToBeat(e.Get(L"startTime")), b = LegacyTickToBeat(e.Get(L"endTime"));
    if (b < a) b = a;
    double x1, x2, y1, y2;
    if (fv == 1) {
        double sv = NumOf(e.Get(L"start"), 0), ev = NumOf(e.Get(L"end"), 0);
        sv = floor(sv + 0.5); ev = floor(ev + 0.5);
        x1 = (floor(sv / 1000.0)) / 880.0;
        y1 = fmod(sv, 1000.0) / 520.0;
        x2 = (floor(ev / 1000.0)) / 880.0;
        y2 = fmod(ev, 1000.0) / 520.0;
    } else {
        x1 = NumOf(e.Get(L"start"), 0.5); x2 = NumOf(e.Get(L"end"), x1);
        y1 = NumOf(e.Get(L"start2"), 0.2); y2 = NumOf(e.Get(L"end2"), y1);
    }
    Ev ex; ex.start = a; ex.end = b; ex.easing = 1; ex.s = (x1 - 0.5) * 1350.0; ex.e = (x2 - 0.5) * 1350.0;
    Ev ey = ex; ey.s = (y1 - 0.5) * 900.0; ey.e = (y2 - 0.5) * 900.0;
    outX.push_back(ex); outY.push_back(ey);
}

static void LegacyLinearEvents(const Json* arr, int track, int fv,
                               std::vector<Ev>& outX, std::vector<Ev>& outY, std::vector<Ev>& outRot,
                               std::vector<Ev>& outAlpha, std::vector<Ev>& outSpeed) {
    if (!arr || arr->type != Json::ARR) return;
    for (size_t i = 0; i < arr->arr.size(); i++) {
        const Json& e = arr->arr[i];
        if (e.type != Json::OBJ) continue;
        if (track == TR_MOVEX) { LegacyMoveEvent(e, fv, outX, outY); continue; }
        Ev ev;
        ev.start = LegacyTickToBeat(e.Get(L"startTime"));
        ev.end = LegacyTickToBeat(e.Get(L"endTime"));
        if (ev.end < ev.start) ev.end = ev.start;
        ev.easing = 1;
        if (track == TR_ALPHA) {
            double a = NumOf(e.Get(L"start"), 0), b = NumOf(e.Get(L"end"), a);
            ev.s = a * 255.0; ev.e = b * 255.0;
            outAlpha.push_back(ev);
        } else if (track == TR_ROTATE) {
            // 旧谱的旋转方向与 RPE 相反：RPE Next 转换时取负
            ev.s = -NumOf(e.Get(L"start"), 0); ev.e = -NumOf(e.Get(L"end"), ev.s);
            outRot.push_back(ev);
        } else if (track == TR_SPEED) {
            // 旧谱 speed 值域与 RPE 差 4.5 倍：RPE Next 转换时乘 4.5
            double v = NumOf(e.Get(L"value"), 1.0) * 4.5;
            ev.s = ev.e = v;
            outSpeed.push_back(ev);
        }
    }
}

static void ParseBlockAreas(const Json* arr, Chart& c);

static bool ChartFromLegacyJson(const Json& root, Chart& c) {
    const Json* jl = root.Get(L"judgeLineList");
    int fv = IntOf(root.Get(L"formatVersion"), 3);
    Chart nc;
    nc.lines.clear();
    nc.bpms.clear();
    nc.name.clear(); nc.charter.clear(); nc.composer.clear(); nc.illustrator.clear(); nc.level.clear();
    nc.offset = NumOf(root.Get(L"offset"), 0.0) * 1000.0;   // 与 RPE Next official-chart.mjs 一致：秒 → 毫秒，符号不变
    nc.rpeVersion = 150;
    double firstBpm = 0;
    if (jl && jl->type == Json::ARR && jl->arr.size() > 0) {
        const Json& l0 = jl->arr[0];
        if (l0.type == Json::OBJ) firstBpm = NumOf(l0.Get(L"bpm"), 0);
    }
    if (firstBpm <= 0) firstBpm = 120.0;
    nc.bpms.push_back(BpmEntry(firstBpm, 0.0));

    static const int kTypeMap[5] = { 1, 1, 4, 2, 3 };   // 旧 Phigros 1 Tap / 2 Drag / 3 Hold / 4 Flick → Phira 1 Tap / 4 Drag / 2 Hold / 3 Flick
    for (size_t li = 0; jl && jl->type == Json::ARR && li < jl->arr.size(); li++) {
        const Json& lo = jl->arr[li];
        if (lo.type != Json::OBJ) continue;
        Line L;
        L.layers.clear();
        L.name = WFormat(L"判定线 %d", (int)(li + 1));
        L.texture = L"line.png";
        L.anchorX = 0.5; L.anchorY = 0.5;
        L.father = -1; L.isCover = 1; L.zOrder = 0;
        double lineBpm = NumOf(lo.Get(L"bpm"), firstBpm);
        if (lineBpm <= 0.01) lineBpm = firstBpm;
        L.bpmFactor = firstBpm / lineBpm;
        L.rotateWithFather = true;
        Layer ly;
        LegacyLinearEvents(lo.Get(L"judgeLineMoveEvents"), TR_MOVEX, fv,
                           ly.tr[TR_MOVEX], ly.tr[TR_MOVEY], ly.tr[TR_ROTATE], ly.tr[TR_ALPHA], ly.tr[TR_SPEED]);
        LegacyLinearEvents(lo.Get(L"judgeLineRotateEvents"), TR_ROTATE, fv,
                           ly.tr[TR_MOVEX], ly.tr[TR_MOVEY], ly.tr[TR_ROTATE], ly.tr[TR_ALPHA], ly.tr[TR_SPEED]);
        if (lo.Get(L"judgeLineDisappearEvents")) {
            LegacyLinearEvents(lo.Get(L"judgeLineDisappearEvents"), TR_ALPHA, fv,
                               ly.tr[TR_MOVEX], ly.tr[TR_MOVEY], ly.tr[TR_ROTATE], ly.tr[TR_ALPHA], ly.tr[TR_SPEED]);
        } else {
            // 部分旧谱把透明事件写在 judgeLineAlphaEvents；两者同时存在时只取 disappear，避免重复
            LegacyLinearEvents(lo.Get(L"judgeLineAlphaEvents"), TR_ALPHA, fv,
                               ly.tr[TR_MOVEX], ly.tr[TR_MOVEY], ly.tr[TR_ROTATE], ly.tr[TR_ALPHA], ly.tr[TR_SPEED]);
        }
        LegacyLinearEvents(lo.Get(L"speedEvents"), TR_SPEED, fv,
                           ly.tr[TR_MOVEX], ly.tr[TR_MOVEY], ly.tr[TR_ROTATE], ly.tr[TR_ALPHA], ly.tr[TR_SPEED]);
        // 与 RPE Next 一致：不补默认事件（空轨道按 0 求值；新谱的默认事件由 MakeLine 写入）
        for (int t = 0; t < TR_COUNT; t++) SortEv(ly.tr[t]);
        L.layers.push_back(ly);

        const Json* na = lo.Get(L"notesAbove");
        const Json* nb = lo.Get(L"notesBelow");
        for (int pass = 0; pass < 2; pass++) {
            const Json* arr = pass == 0 ? na : nb;
            if (!arr || arr->type != Json::ARR) continue;
            for (size_t i = 0; i < arr->arr.size(); i++) {
                const Json& no = arr->arr[i];
                if (no.type != Json::OBJ) continue;
                Note n;
                int ot = IntOf(no.Get(L"type"), 1);
                if (ot < 1 || ot > 4) ot = 1;
                n.type = kTypeMap[ot];
                n.above = (pass == 0) ? 1 : 0;
                n.start = LegacyTickToBeat(no.Get(L"time"));
                double hold = NumOf(no.Get(L"holdTime"), 0.0);
                if (n.type == 2) n.end = LegacyBeatFromTicks(NumOf(no.Get(L"time"), 0.0) + hold);
                else n.end = n.start;
                n.x = NumOf(no.Get(L"positionX"), 0.0) * 75.0;   // 1350/18
                n.yOff = 0;
                n.alpha = 255;
                n.size = 1;
                // RPE Next：旧谱 Hold 的音符速度固定为 1，其它音符用原 speed
                if (n.type == 2) n.speed = 1.0;
                else {
                    double sp = NumOf(no.Get(L"speed"), 1.0);
                    n.speed = sp;
                }
                n.isFake = 0;
                n.visibleTime = 999999;
                n.uid = nc.nextUid++;
                L.notes.push_back(n);
            }
        }
        std::stable_sort(L.notes.begin(), L.notes.end(), [](const Note& a, const Note& b) { return a.start < b.start; });
        L.uid = nc.nextUid++;
        nc.lines.push_back(L);
    }
    if (nc.lines.empty()) {
        nc.lines.push_back(nc.MakeLine(L"主判定线"));
        nc.lines[0].uid = nc.nextUid++;
    }
    ParseBlockAreas(root.Get(L"blockAreaList"), nc);
    nc.curLine = 0; nc.curLayer = 0; nc.curBlock = 0;
    c = nc;
    return true;
}

// 导入旧谱时清理“垫底事件”：一些 RPE/PEr 旧谱把事件轨收尾写成 [x, 9999 拍]（或默认值 [0,9999]）。
// 9999 拍不是谱面内容：整段默认常量直接删，非恒定的全曲事件裁到实际内容结束，恒定的尾部保持段删掉
// （求值规则本来就是“越过事件结束后保持终值”，不需要额外的保持段）。
static void StripPadEvents(Chart& nc) {
    const double kPadEnd = 9999.0;
    double contentEnd = 0.0;
    for (size_t li = 0; li < nc.lines.size(); li++) {
        const Line& L = nc.lines[li];
        for (size_t k = 0; k < L.layers.size(); k++) {
            for (int t = 0; t < TR_COUNT; t++) {
                for (size_t j = 0; j < L.layers[k].tr[t].size(); j++) {
                    const Ev& ev = L.layers[k].tr[t][j];
                    if (fabs(ev.end - kPadEnd) < 0.01) continue;
                    if (ev.end > contentEnd) contentEnd = ev.end;
                }
            }
        }
        for (size_t j = 0; j < L.notes.size(); j++) {
            double e = (L.notes[j].type == 2) ? L.notes[j].end : L.notes[j].start;
            if (e > contentEnd) contentEnd = e;
        }
    }
    for (size_t li = 0; li < nc.lines.size(); li++) {
        Line& L = nc.lines[li];
        for (size_t k = 0; k < L.layers.size(); k++) {
            for (int t = 0; t < TR_COUNT; t++) {
                std::vector<Ev>& v = L.layers[k].tr[t];
                std::vector<Ev> keep;
                double defV = (t == TR_ALPHA) ? 255.0 : (t == TR_SPEED ? 10.0 : 0.0);
                for (size_t j = 0; j < v.size(); j++) {
                    Ev ev = v[j];
                    if (fabs(ev.end - kPadEnd) < 0.01) {
                        bool constant = fabs(ev.e - ev.s) < 1e-9;
                        if (ev.start <= 1e-6) {
                            if (constant && fabs(ev.s - defV) < 1e-9) continue;   // 默认整段垫底
                            ev.end = contentEnd;
                            if (ev.end > ev.start + 1e-9) keep.push_back(ev);
                        } else {
                            if (constant) continue;                                  // 尾部保持段
                            ev.end = contentEnd;
                            if (ev.end > ev.start + 1e-9) keep.push_back(ev);
                        }
                    } else {
                        keep.push_back(ev);
                    }
                }
                v.swap(keep);
            }
        }
    }
}

static void ParseBlockAreas(const Json* arr, Chart& c) {
    c.blocks.clear();
    if (!arr || arr->type != Json::ARR) return;
    for (size_t i = 0; i < arr->arr.size(); i++) {
        const Json& o = arr->arr[i];
        if (o.type != Json::OBJ) continue;
        BlockArea a;
        const Json* tr = o.Get(L"topRightPercentage");
        const Json* bl = o.Get(L"bottomLeftPercentage");
        if (tr && tr->type == Json::OBJ) {
            a.x2 = NumOf(tr->Get(L"x"), 0.65);
            a.y2 = NumOf(tr->Get(L"y"), 0.65);
        }
        if (bl && bl->type == Json::OBJ) {
            a.x1 = NumOf(bl->Get(L"x"), 0.35);
            a.y1 = NumOf(bl->Get(L"y"), 0.35);
        }
        a.appearTime = NumOf(o.Get(L"appearTime"), 0.0);
        a.enableTime = NumOf(o.Get(L"enableTime"), 0.0);
        a.disableTime = NumOf(o.Get(L"disableTime"), 1e9);
        a.disappearTime = NumOf(o.Get(L"disappearTime"), 1e9);
        const Json* sub = o.Get(L"isSubtract");
        a.isSubtract = sub && sub->type == Json::BOOL ? sub->b : (sub && sub->type == Json::NUM ? sub->num != 0 : false);
        if (const Json* ra = o.Get(L"rotateEvents")) {
            for (size_t k = 0; ra->type == Json::ARR && k < ra->arr.size(); k++) {
                const Json& e = ra->arr[k];
                if (e.type != Json::OBJ) continue;
                BlockRotEv ev;
                const Json* an = e.Get(L"anchor");
                if (an && an->type == Json::OBJ) {
                    ev.ax = NumOf(an->Get(L"x"), 0.5);
                    ev.ay = NumOf(an->Get(L"y"), 0.5);
                }
                ev.time = NumOf(e.Get(L"time"), 0.0);
                ev.ease = IntOf(e.Get(L"easeType"), 0);
                ev.rot = NumOf(e.Get(L"rotation"), 0.0);
                a.rotateEvents.push_back(ev);
            }
            std::stable_sort(a.rotateEvents.begin(), a.rotateEvents.end(),
                [](const BlockRotEv& x, const BlockRotEv& y) { return x.time < y.time; });
        }
        if (const Json* ma = o.Get(L"moveEvents")) {
            for (size_t k = 0; ma->type == Json::ARR && k < ma->arr.size(); k++) {
                const Json& e = ma->arr[k];
                if (e.type != Json::OBJ) continue;
                BlockMoveEv ev;
                ev.time = NumOf(e.Get(L"time"), 0.0);
                const Json* ep = e.Get(L"endPosition");
                if (ep && ep->type == Json::OBJ) {
                    ev.x = NumOf(ep->Get(L"x"), 0.5);
                    ev.y = NumOf(ep->Get(L"y"), 0.5);
                }
                ev.easeX = IntOf(e.Get(L"easeTypeX"), 0);
                ev.easeY = IntOf(e.Get(L"easeTypeY"), 0);
                a.moveEvents.push_back(ev);
            }
            std::stable_sort(a.moveEvents.begin(), a.moveEvents.end(),
                [](const BlockMoveEv& x, const BlockMoveEv& y) { return x.time < y.time; });
        }
        if (const Json* sa = o.Get(L"scaleEvents")) {
            for (size_t k = 0; sa->type == Json::ARR && k < sa->arr.size(); k++) {
                const Json& e = sa->arr[k];
                if (e.type != Json::OBJ) continue;
                BlockScaleEv ev;
                const Json* an = e.Get(L"anchor");
                if (an && an->type == Json::OBJ) {
                    ev.ax = NumOf(an->Get(L"x"), 0.5);
                    ev.ay = NumOf(an->Get(L"y"), 0.5);
                }
                ev.time = NumOf(e.Get(L"time"), 0.0);
                ev.easeX = IntOf(e.Get(L"easeTypeX"), 0);
                ev.easeY = IntOf(e.Get(L"easeTypeY"), 0);
                const Json* sc = e.Get(L"scale");
                if (sc && sc->type == Json::OBJ) {
                    ev.sx = NumOf(sc->Get(L"x"), 1.0);
                    ev.sy = NumOf(sc->Get(L"y"), 1.0);
                }
                a.scaleEvents.push_back(ev);
            }
            std::stable_sort(a.scaleEvents.begin(), a.scaleEvents.end(),
                [](const BlockScaleEv& x, const BlockScaleEv& y) { return x.time < y.time; });
        }
        c.blocks.push_back(a);
    }
}

bool ChartFromJson(const Json& root, Chart& c, std::wstring* err) {
    if (root.type != Json::OBJ) { if (err) *err = L"不是 JSON 对象"; return false; }
    const Json* meta = root.Get(L"META");
    const Json* jl = root.Get(L"judgeLineList");
    if (!jl || jl->type != Json::ARR) {
        if (err) *err = L"缺少 judgeLineList（不是 Phira 谱面 JSON，也不是可导入的旧版 Phigros 谱面）";
        return false;
    }
    // 旧版 Phigros 谱面：没有 eventLayers，带 notesAbove/notesBelow 或 judgeLineMoveEvents，或根上有 formatVersion
    {
        const Json* l0 = jl->arr.empty() ? nullptr : &jl->arr[0];
        bool legacy = root.Get(L"formatVersion") != nullptr ||
                      (l0 && l0->type == Json::OBJ && !l0->Get(L"eventLayers") &&
                       (l0->Get(L"notesAbove") || l0->Get(L"notesBelow") ||
                        l0->Get(L"judgeLineMoveEvents") || l0->Get(L"judgeLineDisappearEvents")));
        if (legacy) return ChartFromLegacyJson(root, c);
    }
    Chart nc;
    nc.lines.clear();
    nc.bpms.clear();
    int srcVer = 0;
    if (meta && meta->type == Json::OBJ) {
        srcVer = IntOf(meta->Get(L"RPEVersion"), 0);
        nc.name = meta->Get(L"name") ? meta->Get(L"name")->StrOr(L"") : L"";
        nc.charter = meta->Get(L"charter") ? meta->Get(L"charter")->StrOr(L"") : L"";
        nc.composer = meta->Get(L"composer") ? meta->Get(L"composer")->StrOr(L"") : L"";
        nc.illustrator = meta->Get(L"illustrator") ? meta->Get(L"illustrator")->StrOr(L"") : L"";
        nc.level = meta->Get(L"level") ? meta->Get(L"level")->StrOr(L"") : L"";
        nc.offset = NumOf(meta->Get(L"offset"), 0);
        nc.rpeVersion = 150;   // v19：固定为 Phira 稳定识别的 RPE 基线版本（150），不再暴露给用户
        if (meta->Get(L"background")) {
            std::wstring bgn = meta->Get(L"background")->StrOr(L"");
            if (!bgn.empty()) nc.bgName = bgn;   // v18：游玩背景文件名
        }
    }
    const Json* bl = root.Get(L"BPMList");
    if (bl && bl->type == Json::ARR) {
        for (size_t i = 0; i < bl->arr.size(); i++) {
            const Json& e = bl->arr[i];
            double bpm = NumOf(e.Get(L"bpm"), 120);
            double beat = BeatFromJson(e.Get(L"startTime"), 0);
            if (bpm > 0) nc.bpms.push_back(BpmEntry(bpm, beat));
        }
    }
    if (nc.bpms.empty()) nc.bpms.push_back(BpmEntry(120.0, 0.0));
    std::stable_sort(nc.bpms.begin(), nc.bpms.end(), [](const BpmEntry& a, const BpmEntry& b) { return a.beat < b.beat; });
    if (nc.bpms[0].beat > 0.0001) nc.bpms.insert(nc.bpms.begin(), BpmEntry(nc.bpms[0].bpm, 0.0));

    for (size_t li = 0; li < jl->arr.size(); li++) {
        const Json& lo = jl->arr[li];
        if (lo.type != Json::OBJ) continue;
        Line L;
        L.layers.clear();
        if (lo.Get(L"Name")) L.name = lo.Get(L"Name")->StrOr(L"");
        if (L.name.empty()) L.name = WFormat(L"判定线 %d", (int)(li + 1));
        if (lo.Get(L"Texture")) {
            L.texture = lo.Get(L"Texture")->StrOr(L"line.png");
            if (L.texture.empty()) L.texture = L"line.png";
        }
        const Json* anc = lo.Get(L"anchor");
        if (anc && anc->type == Json::ARR && anc->arr.size() >= 2) {
            L.anchorX = anc->arr[0].NumOr(0.5);
            L.anchorY = anc->arr[1].NumOr(0.5);
        }
        L.father = IntOf(lo.Get(L"father"), -1);
        L.isCover = IntOf(lo.Get(L"isCover"), 1);
        L.zOrder = NumOf(lo.Get(L"zOrder"), 0);
        L.bpmFactor = NumOf(lo.Get(L"bpmfactor"), 1.0);
        if (L.bpmFactor <= 0.01) L.bpmFactor = 1.0;
        {
            const Json* rwf = lo.Get(L"rotateWithFather");
            if (rwf) L.rotateWithFather = (rwf->type == Json::BOOL ? rwf->b : rwf->num != 0);
            else L.rotateWithFather = (srcVer >= 163);   // RPE Next：缺省按版本 >=163 决定
        }
        const Json* layers = lo.Get(L"eventLayers");
        if (layers && layers->type == Json::ARR) {
            for (size_t k = 0; k < layers->arr.size(); k++) {
                const Json& lj = layers->arr[k];
                Layer ly;
                ParseEvents(lj.Get(L"alphaEvents"), ly.tr[TR_ALPHA]);
                ParseEvents(lj.Get(L"moveXEvents"), ly.tr[TR_MOVEX]);
                ParseEvents(lj.Get(L"moveYEvents"), ly.tr[TR_MOVEY]);
                ParseEvents(lj.Get(L"rotateEvents"), ly.tr[TR_ROTATE]);
                ParseEvents(lj.Get(L"speedEvents"), ly.tr[TR_SPEED]);
                L.layers.push_back(ly);
            }
        }
        if (L.layers.empty()) L.layers.push_back(Layer());
        const Json* notes = lo.Get(L"notes");
        if (notes && notes->type == Json::ARR) {
            for (size_t i = 0; i < notes->arr.size(); i++) {
                const Json& no = notes->arr[i];
                if (no.type != Json::OBJ) continue;
                Note n;
                n.type = IntOf(no.Get(L"type"), 1);
                if (n.type < 1 || n.type > 4) n.type = 1;
                n.above = IntOf(no.Get(L"above"), 1) ? 1 : 0;
                n.start = BeatFromJson(no.Get(L"startTime"), 0);
                n.end = BeatFromJson(no.Get(L"endTime"), n.start);
                if (n.end < n.start) n.end = n.start;
                n.x = NumOf(no.Get(L"positionX"), 0);
                n.yOff = NumOf(no.Get(L"yOffset"), 0);
                n.alpha = NumOf(no.Get(L"alpha"), 255);
                n.size = NumOf(no.Get(L"size"), 1);
                n.speed = NumOf(no.Get(L"speed"), 1);
                n.isFake = IntOf(no.Get(L"isFake"), 0) ? 1 : 0;
                n.visibleTime = NumOf(no.Get(L"visibleTime"), 999999);
                n.uid = nc.nextUid++;
                L.notes.push_back(n);
            }
        }
        L.uid = nc.nextUid++;
        nc.lines.push_back(L);
    }
    if (nc.lines.empty()) {
        nc.lines.push_back(nc.MakeLine(L"主判定线"));
        nc.lines[0].uid = nc.nextUid++;
    }
    StripPadEvents(nc);
    ParseBlockAreas(root.Get(L"blockAreaList"), nc);
    nc.curLine = 0; nc.curLayer = 0; nc.curBlock = 0;
    c = nc;
    return true;
}

// ---------------------------------------------------------------- info.yml
static std::wstring YmlStr(const std::wstring& s) {
    std::wstring out = L"\"";
    for (size_t i = 0; i < s.size(); i++) {
        wchar_t ch = s[i];
        if (ch == L'"' || ch == L'\\') out.push_back(L'\\');
        out.push_back(ch);
    }
    out.push_back(L'"');
    return out;
}

std::wstring WriteInfoYml(const Chart& c) {
    std::wstring s;
    s += L"name: " + YmlStr(c.name) + L"\n";
    s += L"difficulty: 10.00\n";
    s += L"level: " + YmlStr(c.level) + L"\n";
    s += L"charter: " + YmlStr(c.charter) + L"\n";
    s += L"composer: " + YmlStr(c.composer) + L"\n";
    s += L"illustrator: " + YmlStr(c.illustrator) + L"\n";
    s += L"chart: \"chart.json\"\n";
    s += L"format: rpe\n";
    s += L"music: " + YmlStr(c.musicName.empty() ? L"music.wav" : c.musicName) + L"\n";
    s += L"illustration: " + YmlStr(c.illustName.empty() ? L"default_picture.png" : c.illustName) + L"\n";
    s += L"background: " + YmlStr(c.bgName.empty() ? L"default_picture.png" : c.bgName) + L"\n";   // v18：游玩背景
    s += L"previewStart: 0.000\n";
    s += L"aspectRatio: 1.7777778\n";
    s += L"backgroundDim: 0.6\n";
    s += L"lineLength: 6.0\n";
    s += L"offset: 0.0\n";
    s += L"tags: []\n";
    s += L"intro: \"\"\n";
    s += L"holdPartialCover: false\n";
    return s;
}

static std::wstring TrimW(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) a++;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) b--;
    return s.substr(a, b - a);
}

static std::wstring UnquoteW(const std::wstring& s) {
    std::wstring t = TrimW(s);
    if (t.size() >= 2 && ((t.front() == L'"' && t.back() == L'"') || (t.front() == L'\'' && t.back() == L'\'')))
        return t.substr(1, t.size() - 2);
    return t;
}

bool ParseInfoYml(const std::string& txt, std::wstring* name, std::wstring* chartFile, std::wstring* music,
                  std::wstring* illustration, std::wstring* background, std::wstring* level,
                  std::wstring* charter, std::wstring* composer, std::wstring* illustrator) {
    std::wstring t = WFromU8(txt);
    if (!t.empty() && t[0] == 0xFEFF) t.erase(0, 1);          // 去掉 UTF-8 BOM
    bool any = false;
    size_t pos = 0;
    while (pos < t.size()) {
        size_t eol = t.find(L'\n', pos);
        if (eol == std::wstring::npos) eol = t.size();
        std::wstring line = t.substr(pos, eol - pos);
        pos = eol + 1;
        std::wstring trimmed = TrimW(line);
        if (trimmed.empty() || trimmed[0] == L'#') continue;
        size_t colon = line.find(L':');
        if (colon == std::wstring::npos) continue;
        std::wstring key = TrimW(line.substr(0, colon));
        for (size_t k = 0; k < key.size(); k++) {
            if (key[k] >= L'A' && key[k] <= L'Z') key[k] = (wchar_t)(key[k] - L'A' + L'a');
        }
        std::wstring val = UnquoteW(line.substr(colon + 1));
        // 兼容 Phira 的 info.yml（小写）与旧版 Phigros 包的 info.txt（Name/Song/Picture 等大写键）
        if (key == L"name" && name) { *name = val; any = true; }
        else if (key == L"chart" && chartFile) { *chartFile = val; any = true; }
        else if ((key == L"music" || key == L"song") && music) { *music = val; any = true; }
        else if ((key == L"illustration" || key == L"picture") && illustration) { *illustration = val; any = true; }
        else if (key == L"background" && background) { *background = val; any = true; }
        else if (key == L"level" && level) { *level = val; any = true; }
        else if (key == L"charter" && charter) { *charter = val; any = true; }
        else if (key == L"composer" && composer) { *composer = val; any = true; }
        else if (key == L"illustrator" && illustrator) { *illustrator = val; any = true; }
    }
    return any;
}