// ============================================================================
//  eval.cpp — 缓动 / 节拍映射 / 事件求值 / 流速积分 / 音符几何 实现
// ============================================================================
#include "eval.h"
#include <unordered_map>

// ---------------------------------------------------------------- 缓动 1..29
static double BackOut(double p) { const double b = 1.70158; return 1.0 + (b + 1.0) * pow(p - 1.0, 3) + b * pow(p - 1.0, 2); }
static double BackIn(double p) { const double b = 1.70158; return (b + 1.0) * pow(p, 3) - b * pow(p, 2); }
static double BounceOut(double p) {
    if (p < 1.0 / 2.75) return 7.5625 * p * p;
    if (p < 2.0 / 2.75) { double q = p - 1.5 / 2.75; return 7.5625 * q * q + 0.75; }
    if (p < 2.5 / 2.75) { double q = p - 2.25 / 2.75; return 7.5625 * q * q + 0.9375; }
    double q = p - 2.625 / 2.75;
    return 7.5625 * q * q + 0.984375;
}

double EasingCurve(double p, int type) {
    if (p < 0) p = 0;
    if (p > 1) p = 1;
    const double halfPi = kPi / 2.0;
    const double back = 1.70158;
    const double backInOut = back * 1.525;
    const double elastic = 2.0 * kPi / 3.0;
    const double elasticInOut = 2.0 * kPi / 4.5;
    switch (type) {
        case 1: return p;
        case 2: return sin(p * halfPi);
        case 3: return 1.0 - cos(p * halfPi);
        case 4: return 1.0 - (1.0 - p) * (1.0 - p);
        case 5: return p * p;
        case 6: return (1.0 - cos(kPi * p)) / 2.0;
        case 7: return p < 0.5 ? 2.0 * p * p : 1.0 - pow(-2.0 * p + 2.0, 2) / 2.0;
        case 8: return 1.0 - pow(1.0 - p, 3);
        case 9: return p * p * p;
        case 10: return 1.0 - pow(1.0 - p, 4);
        case 11: return p * p * p * p;
        case 12: return p < 0.5 ? 4.0 * p * p * p : 1.0 - pow(-2.0 * p + 2.0, 3) / 2.0;
        case 13: return p < 0.5 ? 8.0 * p * p * p * p : 1.0 - pow(-2.0 * p + 2.0, 4) / 2.0;
        case 14: return 1.0 - pow(1.0 - p, 5);
        case 15: return pow(p, 5);
        case 16: return p == 1.0 ? 1.0 : 1.0 - pow(2.0, -10.0 * p);
        case 17: return p == 0.0 ? 0.0 : pow(2.0, 10.0 * p - 10.0);
        case 18: return sqrt(1.0 - (p - 1.0) * (p - 1.0));
        case 19: return 1.0 - sqrt(fabs(1.0 - p * p));
        case 20: return BackOut(p);
        case 21: return BackIn(p);
        case 22: return p < 0.5 ? (1.0 - sqrt(1.0 - pow(2.0 * p, 2))) / 2.0 : (sqrt(1.0 - pow(-2.0 * p + 2.0, 2)) + 1.0) / 2.0;
        case 23: return p < 0.5 ? (pow(2.0 * p, 2) * ((backInOut + 1.0) * 2.0 * p - backInOut)) / 2.0
                                : (pow(2.0 * p - 2.0, 2) * ((backInOut + 1.0) * (2.0 * p - 2.0) + backInOut) + 2.0) / 2.0;
        case 24: return (p == 0.0 || p == 1.0) ? p : pow(2.0, -10.0 * p) * sin((p * 10.0 - 0.75) * elastic) + 1.0;
        case 25: return (p == 0.0 || p == 1.0) ? p : -pow(2.0, 10.0 * p - 10.0) * sin((p * 10.0 - 10.75) * elastic);
        case 26: return BounceOut(p);
        case 27: return 1.0 - BounceOut(1.0 - p);
        case 28: return p < 0.5 ? (1.0 - BounceOut(1.0 - 2.0 * p)) / 2.0 : (1.0 + BounceOut(2.0 * p - 1.0)) / 2.0;
        case 29: return (p == 0.0 || p == 1.0) ? p
                     : (p < 0.5 ? -(pow(2.0, 20.0 * p - 10.0) * sin((20.0 * p - 11.125) * elasticInOut)) / 2.0
                                : 2.0 * pow(2.0, -20.0 * p + 10.0) * sin((20.0 * p - 11.125) * elasticInOut) / 2.0 + 1.0);
        default: return p;
    }
}

double BezierCurve(double p, const float pts[4]) {
    if (p <= 0) return 0;
    if (p >= 1) return 1;
    double x1 = pts[0], y1 = pts[1], x2 = pts[2], y2 = pts[3];
    // 三次贝塞尔单轴
    struct H { static double C(double t, double a, double b) { return 3.0 * t * (1.0 - t) * (1.0 - t) * a + 3.0 * t * t * (1.0 - t) * b + t * t * t; } };
    double t;
    if (x1 == 0 && x2 == 0) t = cbrt(p);
    else if (x1 == 1 && x2 == 1) t = 1.0 - cbrt(1.0 - p);
    else {
        bool rev = p > 0.5;
        double target = rev ? 1.0 - p : p;
        double a = rev ? 1.0 - x2 : x1, b = rev ? 1.0 - x1 : x2;
        double lo = 0, hi = 1;
        for (int it = 0; it < 40; it++) {
            double mid = (lo + hi) * 0.5;
            if (H::C(mid, a, b) < target) lo = mid; else hi = mid;
        }
        t = rev ? 1.0 - (lo + hi) * 0.5 : (lo + hi) * 0.5;
    }
    if (t > 0.5) return 1.0 - H::C(1.0 - t, 1.0 - y2, 1.0 - y1);
    return H::C(t, y1, y2);
}

// ---------------------------------------------------------------- 缓动名称（1..29）
const wchar_t* EasingName(int type) {
    switch (type) {
        case 1:  return L"线性 (Linear)";
        case 2:  return L"正弦缓出 (Sine Out)";
        case 3:  return L"正弦缓入 (Sine In)";
        case 4:  return L"二次缓出 (Quad Out)";
        case 5:  return L"二次缓入 (Quad In)";
        case 6:  return L"正弦缓入缓出 (Sine InOut)";
        case 7:  return L"二次缓入缓出 (Quad InOut)";
        case 8:  return L"三次缓出 (Cubic Out)";
        case 9:  return L"三次缓入 (Cubic In)";
        case 10: return L"四次缓出 (Quart Out)";
        case 11: return L"四次缓入 (Quart In)";
        case 12: return L"三次缓入缓出 (Cubic InOut)";
        case 13: return L"四次缓入缓出 (Quart InOut)";
        case 14: return L"五次缓出 (Quint Out)";
        case 15: return L"五次缓入 (Quint In)";
        case 16: return L"指数缓出 (Expo Out)";
        case 17: return L"指数缓入 (Expo In)";
        case 18: return L"圆形缓出 (Circ Out)";
        case 19: return L"圆形缓入 (Circ In)";
        case 20: return L"回弹缓出 (Back Out)";
        case 21: return L"回弹缓入 (Back In)";
        case 22: return L"圆形缓入缓出 (Circ InOut)";
        case 23: return L"回弹缓入缓出 (Back InOut)";
        case 24: return L"弹性缓出 (Elastic Out)";
        case 25: return L"弹性缓入 (Elastic In)";
        case 26: return L"弹跳缓出 (Bounce Out)";
        case 27: return L"弹跳缓入 (Bounce In)";
        case 28: return L"弹跳缓入缓出 (Bounce InOut)";
        case 29: return L"弹性缓入缓出 (Elastic InOut)";
        default: return L"线性 (Linear)";
    }
}

// ---------------------------------------------------------------- 自定义变化曲线表达式（v14）
// 递归下降解析成一棵小 AST（线性数组存节点，按索引引用），求值时只需 p。
// 一次编译（输入框每次改动 / 编译谱面时），之后每帧采样很快。
namespace {

enum ExprFn {
    EF_SIN = 1, EF_COS, EF_TAN, EF_ASIN, EF_ACOS, EF_ATAN, EF_ATAN2,
    EF_SINH, EF_COSH, EF_TANH, EF_EXP, EF_LN, EF_LOG10, EF_LOG2, EF_SQRT, EF_CBRT,
    EF_ABS, EF_SIGN, EF_FLOOR, EF_CEIL, EF_ROUND, EF_TRUNC, EF_FRACT,
    EF_MIN, EF_MAX, EF_POW, EF_MOD, EF_HYPOT,
    EF_STEP, EF_SMOOTHSTEP, EF_LERP, EF_CLAMP, EF_IF, EF_DEG, EF_RAD, EF_TRI
};

struct ExprFnDef { const wchar_t* name; int fn; int arity; };
static const ExprFnDef kExprFns[] = {
    { L"sin", EF_SIN, 1 }, { L"cos", EF_COS, 1 }, { L"tan", EF_TAN, 1 },
    { L"asin", EF_ASIN, 1 }, { L"arcsin", EF_ASIN, 1 }, { L"acos", EF_ACOS, 1 }, { L"arccos", EF_ACOS, 1 },
    { L"atan", EF_ATAN, 1 }, { L"arctan", EF_ATAN, 1 }, { L"atan2", EF_ATAN2, 2 },
    { L"sinh", EF_SINH, 1 }, { L"cosh", EF_COSH, 1 }, { L"tanh", EF_TANH, 1 },
    { L"exp", EF_EXP, 1 }, { L"ln", EF_LN, 1 }, { L"log", EF_LN, 1 }, { L"lg", EF_LOG10, 1 },
    { L"log10", EF_LOG10, 1 }, { L"log2", EF_LOG2, 1 },
    { L"sqrt", EF_SQRT, 1 }, { L"cbrt", EF_CBRT, 1 },
    { L"abs", EF_ABS, 1 }, { L"fabs", EF_ABS, 1 }, { L"sign", EF_SIGN, 1 }, { L"sgn", EF_SIGN, 1 },
    { L"floor", EF_FLOOR, 1 }, { L"ceil", EF_CEIL, 1 }, { L"round", EF_ROUND, 1 }, { L"trunc", EF_TRUNC, 1 },
    { L"fract", EF_FRACT, 1 }, { L"frac", EF_FRACT, 1 }, { L"tri", EF_TRI, 1 },
    { L"deg", EF_DEG, 1 }, { L"rad", EF_RAD, 1 },
    { L"min", EF_MIN, 2 }, { L"max", EF_MAX, 2 }, { L"pow", EF_POW, 2 }, { L"mod", EF_MOD, 2 },
    { L"hypot", EF_HYPOT, 2 }, { L"step", EF_STEP, 2 },
    { L"lerp", EF_LERP, 3 }, { L"smoothstep", EF_SMOOTHSTEP, 3 }, { L"clamp", EF_CLAMP, 3 }, { L"if", EF_IF, 3 },
};
static const int kExprFnCount = (int)(sizeof(kExprFns) / sizeof(kExprFns[0]));

static const ExprFnDef* FindFn(const std::wstring& nm) {
    for (int i = 0; i < kExprFnCount; i++) if (nm == kExprFns[i].name) return &kExprFns[i];
    return nullptr;
}

struct ExprTok {
    int kind;              // 0 结尾 / 1 数字 / 2 标识符 / 3 符号或运算符
    double num;
    std::wstring s;
    ExprTok() : kind(0), num(0) {}
};

// 把常见全角 / 数学符号归一成半角等价写法
static std::wstring NormExpr(const std::wstring& in) {
    std::wstring out;
    for (size_t i = 0; i < in.size(); i++) {
        wchar_t c = in[i];
        switch (c) {
            case 0xFF08: out += L'('; break;                                     // （
            case 0xFF09: out += L')'; break;                                     // ）
            case 0xFF0B: out += L'+'; break;                                     // ＋
            case 0xFF0D: case 0x2212: case 0x2013: case 0x2014: out += L'-'; break;  // － − – —
            case 0x00D7: case 0x00B7: case 0x2219: case 0xFF0A: out += L'*'; break;  // × · ∙ ＊
            case 0x00F7: case 0xFF0F: out += L'/'; break;                        // ÷ ／
            case 0xFF05: out += L'%'; break;
            case 0xFF3E: out += L'^'; break;
            case 0xFF01: out += L'!'; break;
            case 0xFF1C: out += L'<'; break;
            case 0xFF1E: out += L'>'; break;
            case 0xFF1D: out += L'='; break;
            case 0xFF0C: out += L','; break;
            case 0xFF1F: out += L'?'; break;
            case 0xFF1A: out += L':'; break;
            case 0x2260: out += L"!="; break;                                    // ≠
            case 0x2264: out += L"<="; break;                                    // ≤
            case 0x2265: out += L">="; break;                                    // ≥
            case 0x03C0: out += L"pi"; break;                                    // π
            case 0x3000: out += L' '; break;                                     // 全角空格
            default: out += c;
        }
    }
    return out;
}

static bool LexExpr(const std::wstring& src, std::vector<ExprTok>& out, std::wstring& err) {
    size_t i = 0;
    const std::wstring singles = L"+-*/%^()?,:<>!";
    while (i < src.size()) {
        wchar_t c = src[i];
        if (c == L' ' || c == L'\t' || c == L'\r' || c == L'\n') { i++; continue; }
        if ((c >= L'0' && c <= L'9') || (c == L'.' && i + 1 < src.size() && src[i + 1] >= L'0' && src[i + 1] <= L'9')) {
            size_t st = i;
            bool seenDot = false;
            while (i < src.size() && ((src[i] >= L'0' && src[i] <= L'9') || (src[i] == L'.' && !seenDot))) {
                if (src[i] == L'.') seenDot = true;
                i++;
            }
            if (i < src.size() && (src[i] == L'e' || src[i] == L'E')) {       // 科学计数法 1e-3（不是数字则留给常量 e）
                size_t j = i + 1;
                if (j < src.size() && (src[j] == L'+' || src[j] == L'-')) j++;
                if (j < src.size() && src[j] >= L'0' && src[j] <= L'9') {
                    i = j;
                    while (i < src.size() && src[i] >= L'0' && src[i] <= L'9') i++;
                }
            }
            std::wstring num = src.substr(st, i - st);
            ExprTok tk; tk.kind = 1; tk.num = wcstod(num.c_str(), nullptr);
            out.push_back(tk);
            continue;
        }
        if (iswalpha(c) || c == L'_') {
            size_t st = i;
            while (i < src.size() && (iswalpha(src[i]) || iswalnum(src[i]) || src[i] == L'_')) i++;
            std::wstring nm = src.substr(st, i - st);
            for (size_t k = 0; k < nm.size(); k++) nm[k] = (wchar_t)towlower(nm[k]);
            ExprTok tk; tk.kind = 2; tk.s = nm;
            out.push_back(tk);
            continue;
        }
        if (i + 1 < src.size()) {
            std::wstring two = src.substr(i, 2);
            if (two == L"<=" || two == L">=" || two == L"==" || two == L"!=" || two == L"<>" || two == L"&&" || two == L"||" || two == L"**") {
                ExprTok tk; tk.kind = 3;
                tk.s = (two == L"**") ? L"^" : (two == L"<>" ? L"!=" : two);
                out.push_back(tk);
                i += 2;
                continue;
            }
        }
        if (singles.find(c) != std::wstring::npos) {
            ExprTok tk; tk.kind = 3; tk.s = std::wstring(1, c);
            out.push_back(tk);
            i++;
            continue;
        }
        err = L"不认识的字符「" + std::wstring(1, c) + L"」（只能用数字、变量 x、字母函数名和 + - * / % ^ ( ) , ? : < > = ! & | 等）";
        return false;
    }
    ExprTok end; end.kind = 0;
    out.push_back(end);
    return true;
}

struct ExprParser {
    std::vector<ExprTok> t;
    size_t pos;
    bool fail;
    std::wstring err;
    int depth;
    std::vector<ExprNode> nodes;
    ExprParser() : pos(0), fail(false), depth(0) {}

    const ExprTok& Cur() const { return t[pos < t.size() ? pos : t.size() - 1]; }
    bool AtEnd() const { return pos >= t.size() || t[pos].kind == 0; }
    bool IsOp(const char* o) const {
        if (Cur().kind != 3) return false;
        const std::wstring& s = Cur().s;
        size_t n = 0; while (o[n]) n++;
        if (s.size() != n) return false;
        for (size_t i = 0; i < n; i++) if (s[i] != (wchar_t)(unsigned char)o[i]) return false;
        return true;
    }
    void Fail(const std::wstring& m) { if (!fail) { fail = true; err = m; } }
    int Add(int kind, int op, double num) {
        ExprNode n; n.kind = kind; n.op = op; n.num = num;
        nodes.push_back(n);
        return (int)nodes.size() - 1;
    }
    int AddOp(int op, int a, int b) {
        int n = Add(3, op, 0);
        nodes[(size_t)n].ch.push_back(a);
        nodes[(size_t)n].ch.push_back(b);
        return n;
    }

    int ParseExpr() { return ParseTernary(); }

    int ParseTernary() {
        int c = ParseOr();
        if (!fail && IsOp("?")) {
            pos++;
            int a = ParseExpr();
            if (!fail && !IsOp(":")) Fail(L"三元表达式 cond ? a : b 里缺少冒号 :");
            if (IsOp(":")) pos++;
            int b = ParseTernary();
            int n = Add(5, 0, 0);
            nodes[(size_t)n].ch.push_back(c);
            nodes[(size_t)n].ch.push_back(a);
            nodes[(size_t)n].ch.push_back(b);
            return n;
        }
        return c;
    }
    int ParseOr() {
        int l = ParseAnd();
        while (!fail && IsOp("||")) { pos++; int r = ParseAnd(); l = AddOp(14, l, r); }
        return l;
    }
    int ParseAnd() {
        int l = ParseCmp();
        while (!fail && IsOp("&&")) { pos++; int r = ParseCmp(); l = AddOp(13, l, r); }
        return l;
    }
    int ParseCmp() {
        int l = ParseAdd();
        while (!fail) {
            int op = 0;
            if (IsOp("<")) op = 7; else if (IsOp("<=")) op = 8; else if (IsOp(">")) op = 9;
            else if (IsOp(">=")) op = 10; else if (IsOp("==")) op = 11; else if (IsOp("!=")) op = 12;
            if (!op) break;
            pos++;
            int r = ParseAdd();
            l = AddOp(op, l, r);
        }
        return l;
    }
    int ParseAdd() {
        int l = ParseMul();
        while (!fail) {
            int op = 0;
            if (IsOp("+")) op = 1; else if (IsOp("-")) op = 2; else break;
            pos++;
            int r = ParseMul();
            l = AddOp(op, l, r);
        }
        return l;
    }
    int ParseMul() {
        int l = ParseUnary();
        while (!fail) {
            if (IsOp("*") || IsOp("/") || IsOp("%")) {
                int op = IsOp("*") ? 3 : (IsOp("/") ? 4 : 5);
                pos++;
                int r = ParseUnary();
                l = AddOp(op, l, r);
            } else if (Cur().kind == 1 || Cur().kind == 2 || IsOp("(")) {
                // 隐式乘法：2p、2(p+1)、(p+1)(p-1)、sin(p)cos(p)、2pi
                int r = ParseUnary();
                l = AddOp(3, l, r);
            } else break;
        }
        return l;
    }
    int ParseUnary() {
        if (fail) return Add(0, 0, 0);
        if (IsOp("-")) {
            pos++;
            int c = ParseUnary();
            int n = Add(2, 1, 0);
            nodes[(size_t)n].ch.push_back(c);
            return n;
        }
        if (IsOp("+")) { pos++; return ParseUnary(); }
        if (IsOp("!")) {
            pos++;
            int c = ParseUnary();
            int n = Add(2, 2, 0);
            nodes[(size_t)n].ch.push_back(c);
            return n;
        }
        return ParsePower();
    }
    int ParsePower() {
        int base = ParsePrimary();
        if (!fail && IsOp("^")) {
            pos++;
            int ex = ParseUnary();          // 右结合，且 2^-3 合法
            base = AddOp(6, base, ex);
        }
        return base;
    }
    int ParsePrimary() {
        if (fail) return Add(0, 0, 0);
        if (AtEnd()) { Fail(L"表达式不完整（后面还需要一个数、p 或函数）"); return Add(0, 0, 0); }
        const ExprTok& tk = Cur();
        if (tk.kind == 1) {
            double v = tk.num;
            pos++;
            return Add(0, 0, v);
        }
        if (tk.kind == 2) {
            std::wstring nm = tk.s;
            pos++;
            if (IsOp("(")) {                // 函数调用
                pos++;
                std::vector<int> args;
                if (!IsOp(")")) {
                    for (;;) {
                        int a = ParseExpr();
                        args.push_back(a);
                        if (fail) break;
                        if (IsOp(",")) { pos++; continue; }
                        break;
                    }
                }
                if (!fail && !IsOp(")")) Fail(L"函数 " + nm + L"( … ) 缺少右括号 )");
                if (IsOp(")")) pos++;
                const ExprFnDef* fd = FindFn(nm);
                if (!fd) { Fail(L"未知函数 " + nm + L"（可用 sin cos tan asin acos atan atan2 sinh cosh tanh exp ln lg log2 log10 sqrt cbrt abs sign floor ceil round trunc fract tri min max pow mod hypot step smoothstep lerp clamp if deg rad）"); return Add(0, 0, 0); }
                if ((int)args.size() != fd->arity) {
                    wchar_t b[96];
                    _snwprintf(b, 95, L"函数 %s 需要 %d 个参数（用了 %d 个）", nm.c_str(), fd->arity, (int)args.size());
                    b[95] = 0;
                    Fail(b);
                    return Add(0, 0, 0);
                }
                int n = Add(4, fd->fn, 0);
                for (size_t k = 0; k < args.size(); k++) nodes[(size_t)n].ch.push_back(args[k]);
                return n;
            }
            // 变量 / 常量：x 为主变量（0~100%）；p / t 为旧谱面兼容（0~1）
            if (nm == L"x") return Add(1, 0, 0);
            if (nm == L"p" || nm == L"t") return Add(1, 1, 0);
            if (nm == L"pi") return Add(0, 0, kPi);
            if (nm == L"tau") return Add(0, 0, 2.0 * kPi);
            if (nm == L"e") return Add(0, 0, 2.71828182845904523536);
            if (nm == L"phi") return Add(0, 0, 1.61803398874989484820);
            if (nm == L"true") return Add(0, 0, 1.0);
            if (nm == L"false") return Add(0, 0, 0.0);
            if (FindFn(nm)) { Fail(L"函数 " + nm + L" 后面要加括号，例如 " + nm + L"(x)"); return Add(0, 0, 0); }
            Fail(L"未知名称 " + nm + L"（变量只有 x，常量有 pi、tau、e、phi；函数名后面要加括号）");
            return Add(0, 0, 0);
        }
        if (IsOp("(")) {
            pos++;
            if (depth > 48) { Fail(L"括号嵌套太深"); return Add(0, 0, 0); }
            depth++;
            int v = ParseExpr();
            depth--;
            if (!fail && !IsOp(")")) Fail(L"缺少右括号 )");
            if (IsOp(")")) pos++;
            return v;
        }
        std::wstring bad = (tk.s.empty() ? std::wstring(L"?") : tk.s);
        Fail(L"这里不该出现「" + bad + L"」：需要一个数、变量 x、函数或左括号 (");
        return Add(0, 0, 0);
    }
};

static double ExprEvalNode(const ExprProgram& pr, int idx, double p) {
    if (idx < 0 || idx >= (int)pr.nodes.size()) return 0.0;
    const ExprNode& n = pr.nodes[(size_t)idx];
    switch (n.kind) {
        case 0: return n.num;
        case 1: return n.op == 1 ? p : p * 100.0;   // p/t 旧语义 0~1；x 新语义 0~100%
        case 2: {
            double a = ExprEvalNode(pr, n.ch[0], p);
            if (n.op == 1) return -a;
            return a == 0.0 ? 1.0 : 0.0;        // !
        }
        case 3: {
            double a = ExprEvalNode(pr, n.ch[0], p);
            double b = ExprEvalNode(pr, n.ch[1], p);
            switch (n.op) {
                case 1: return a + b;
                case 2: return a - b;
                case 3: return a * b;
                case 4: return a / b;
                case 5: return fmod(a, b);
                case 6: return pow(a, b);
                case 7: return a < b ? 1.0 : 0.0;
                case 8: return a <= b ? 1.0 : 0.0;
                case 9: return a > b ? 1.0 : 0.0;
                case 10: return a >= b ? 1.0 : 0.0;
                case 11: return a == b ? 1.0 : 0.0;
                case 12: return a != b ? 1.0 : 0.0;
                case 13: return (a != 0.0 && b != 0.0) ? 1.0 : 0.0;
                case 14: return (a != 0.0 || b != 0.0) ? 1.0 : 0.0;
                default: return 0.0;
            }
        }
        case 4: {
            double a = n.ch.size() > 0 ? ExprEvalNode(pr, n.ch[0], p) : 0.0;
            double b = n.ch.size() > 1 ? ExprEvalNode(pr, n.ch[1], p) : 0.0;
            double c = n.ch.size() > 2 ? ExprEvalNode(pr, n.ch[2], p) : 0.0;
            switch (n.op) {
                case EF_SIN: return sin(a);
                case EF_COS: return cos(a);
                case EF_TAN: return tan(a);
                case EF_ASIN: return asin(a);
                case EF_ACOS: return acos(a);
                case EF_ATAN: return atan(a);
                case EF_ATAN2: return atan2(a, b);
                case EF_SINH: return sinh(a);
                case EF_COSH: return cosh(a);
                case EF_TANH: return tanh(a);
                case EF_EXP: return exp(a);
                case EF_LN: return log(a);
                case EF_LOG10: return log10(a);
                case EF_LOG2: return log(a) / log(2.0);
                case EF_SQRT: return sqrt(a);
                case EF_CBRT: return cbrt(a);
                case EF_ABS: return fabs(a);
                case EF_SIGN: return a > 0 ? 1.0 : (a < 0 ? -1.0 : 0.0);
                case EF_FLOOR: return floor(a);
                case EF_CEIL: return ceil(a);
                case EF_ROUND: return floor(a + 0.5);
                case EF_TRUNC: return a < 0 ? ceil(a) : floor(a);
                case EF_FRACT: return a - floor(a);
                case EF_TRI: { double f = a - floor(a); return 1.0 - fabs(2.0 * f - 1.0); }
                case EF_DEG: return a * 180.0 / kPi;
                case EF_RAD: return a * kPi / 180.0;
                case EF_MIN: return a < b ? a : b;
                case EF_MAX: return a > b ? a : b;
                case EF_POW: return pow(a, b);
                case EF_MOD: return fmod(a, b);
                case EF_HYPOT: return sqrt(a * a + b * b);
                case EF_STEP: return b >= a ? 1.0 : 0.0;          // step(edge, x)
                case EF_LERP: return a + (b - a) * c;             // lerp(a, b, t)
                case EF_SMOOTHSTEP: {                             // smoothstep(e0, e1, x)
                    double d = b - a;
                    double t = fabs(d) < 1e-12 ? (c >= b ? 1.0 : 0.0) : (c - a) / d;
                    if (t < 0) t = 0;
                    if (t > 1) t = 1;
                    return t * t * (3.0 - 2.0 * t);
                }
                case EF_CLAMP: return a < b ? b : (a > c ? c : a); // clamp(x, lo, hi)
                case EF_IF: return a != 0.0 ? b : c;              // if(cond, a, b)
                default: return 0.0;
            }
        }
        case 5: {
            double cond = ExprEvalNode(pr, n.ch[0], p);
            return cond != 0.0 ? ExprEvalNode(pr, n.ch[1], p) : ExprEvalNode(pr, n.ch[2], p);
        }
        default: return 0.0;
    }
}

} // namespace

double ExprProgram::Eval(double p) const {
    if (!ok || root < 0) return 0.0;
    return ExprEvalNode(*this, root, p);
}

bool CompileExpr(const std::wstring& textIn, ExprProgram& out) {
    out = ExprProgram();
    std::wstring text = NormExpr(textIn);
    size_t a = text.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return false;       // 空表达式：不算错，只是不用
    std::vector<ExprTok> toks;
    std::wstring lerr;
    if (!LexExpr(text, toks, lerr)) { out.ok = false; out.err = lerr; return false; }
    ExprParser p;
    p.t = toks;
    int root = p.ParseExpr();
    if (!p.fail && !p.AtEnd()) p.Fail(L"多余的符号「" + p.Cur().s + L"」（是不是少写了运算符？）");
    if (p.fail) { out.ok = false; out.err = p.err; return false; }
    out.nodes = p.nodes;
    out.root = root;
    out.ok = true;
    bool anyX = false, anyOld = false;
    for (size_t k = 0; k < out.nodes.size(); k++) {
        if (out.nodes[k].kind != 1) continue;
        if (out.nodes[k].op == 0) anyX = true; else anyOld = true;
    }
    // 用了 x（或纯常量）按新的 0~100% 语义；只有写 p / t 的旧表达式才按 0~1 解释
    out.usesX = anyX || !anyOld;
    out.err.clear();
    return true;
}

double PointCurveEval(double p, const std::vector<CurvePoint>& pts, int interp) {
    if (p < 0) p = 0;
    if (p > 1) p = 1;
    if (pts.empty()) return p;
    // 拖拽/编辑过程中点可能暂时乱序：拷贝一份按 x 排序后再求值
    std::vector<CurvePoint> sp = pts;
    std::stable_sort(sp.begin(), sp.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.x < b.x; });
    if (interp == 1) {
        // 折线：起点 (0,0)、中间点、终点 (1,1) 直接连直线
        double px = 0.0, py = 0.0;
        for (size_t i = 0; i < sp.size(); i++) {
            double x = sp[i].x, y = sp[i].y;
            if (p <= x) {
                double d = x - px;
                return d > 1e-12 ? py + (y - py) * (p - px) / d : y;
            }
            px = x; py = y;
        }
        double d = 1.0 - px;
        return d > 1e-12 ? py + (1.0 - py) * (p - px) / d : 1.0;
    }
    // 多项式：n 个中间点 + 2 个固定端点 → n+2 个点，唯一 n+1 次多项式穿过全部点（拉格朗日插值）
    std::vector<CurvePoint> nd;
    nd.reserve(sp.size() + 2);
    nd.push_back(CurvePoint(0.0, 0.0));
    for (size_t i = 0; i < sp.size(); i++) nd.push_back(sp[i]);
    nd.push_back(CurvePoint(1.0, 1.0));
    double y = 0.0;
    for (size_t i = 0; i < nd.size(); i++) {
        double term = nd[i].y;
        for (size_t j = 0; j < nd.size(); j++) {
            if (j == i) continue;
            double dx = nd[i].x - nd[j].x;
            if (fabs(dx) < 1e-15) continue;
            term *= (p - nd[j].x) / dx;
        }
        y += term;
    }
    return y;
}

double CurveProgress(double p, int easing, bool bez, const float bz[4], const ExprProgram* expr,
                     int curve, int pointInterp, const std::vector<CurvePoint>* pts) {
    if (p < 0) p = 0;
    if (p > 1) p = 1;
    if (curve == CM_POINTS && pts) return PointCurveEval(p, *pts, pointInterp);
    if (curve == CM_EXPR && expr && expr->ok) {
        double v = expr->Eval(p);
        // x 语义：表达式返回 0~100% → 归一到 0~1；旧 p/t 语义直接按 0~1
        if (expr->usesX) v /= 100.0;
        if (v == v && v <= 1e12 && v >= -1e12) return v;   // NaN / Inf 时退回下面的缓动
    }
    if (bez) return BezierCurve(p, bz);
    return EasingCurve(p, easing);
}

// ---------------------------------------------------------------- TempoMap
void TempoMap::Build(const std::vector<BpmEntry>& list) {
    beat.clear(); spb.clear(); sec.clear();
    std::vector<BpmEntry> v = list;
    if (v.empty()) v.push_back(BpmEntry(120.0, 0.0));
    std::stable_sort(v.begin(), v.end(), [](const BpmEntry& a, const BpmEntry& b) { return a.beat < b.beat; });
    if (v[0].beat > 1e-9) v.insert(v.begin(), BpmEntry(v[0].bpm, 0.0));
    double prevBeat = 0, prevSec = 0, prevRate = 60.0 / (v[0].bpm > 0.01 ? v[0].bpm : 120.0);
    for (size_t i = 0; i < v.size(); i++) {
        double bpm = v[i].bpm > 0.01 ? v[i].bpm : 120.0;
        double b = v[i].beat, r = 60.0 / bpm;
        double s = prevSec + (b - prevBeat) * prevRate;
        beat.push_back(b); spb.push_back(r); sec.push_back(s);
        prevBeat = b; prevSec = s; prevRate = r;
    }
}

double TempoMap::Sec(double b, double factor) const {
    if (beat.empty()) return b * 0.5 * factor;
    int lo = 0, hi = (int)beat.size();
    while (lo < hi) { int mid = (lo + hi) / 2; if (beat[mid] <= b) lo = mid + 1; else hi = mid; }
    int k = lo - 1; if (k < 0) k = 0;
    return (sec[k] + (b - beat[k]) * spb[k]) * factor;
}

double TempoMap::Beat(double s, double factor) const {
    if (factor <= 1e-9) factor = 1.0;
    double v = s / factor;
    if (beat.empty()) return v * 2.0;
    int lo = 0, hi = (int)sec.size();
    while (lo < hi) { int mid = (lo + hi) / 2; if (sec[mid] <= v) lo = mid + 1; else hi = mid; }
    int k = lo - 1; if (k < 0) k = 0;
    return beat[k] + (v - sec[k]) / spb[k];
}

double TempoMap::BpmAtBeat(double b) const {
    if (beat.empty()) return 120.0;
    int lo = 0, hi = (int)beat.size();
    while (lo < hi) { int mid = (lo + hi) / 2; if (beat[mid] <= b) lo = mid + 1; else hi = mid; }
    int k = lo - 1; if (k < 0) k = 0;
    return 60.0 / spb[k];
}

// ---------------------------------------------------------------- 事件采样
static double SampleCEv(const CEv& e, double t) {
    if (e.eSec <= e.sSec) return e.e;
    double p = (t - e.sSec) / (e.eSec - e.sSec);
    if (p < 0) p = 0;
    if (p > 1) p = 1;
    double amt;
    if (e.curve == CM_POINTS) {
        amt = PointCurveEval(p, e.cpts, e.pointInterp);
    } else if (e.curve == CM_EXPR && e.hasExpr) {
        // 表达式扩展：按 easingLeft/Right 映射到 0..1 后求值
        double q = p;
        if (e.easeL > 1e-9 || e.easeR < 1.0 - 1e-9) {
            double span = e.easeR - e.easeL;
            q = span > 1e-9 ? (p - e.easeL) / span : 1.0;
            if (q < 0) q = 0;
            if (q > 1) q = 1;
        }
        amt = CurveProgress(q, e.easing, false, e.bz, &e.expr, CM_EXPR, 0, nullptr);
    } else if (e.bez) {
        // RPE Next：贝塞尔曲线不使用 easingLeft/easingRight
        amt = BezierCurve(p, e.bz);
    } else if (e.easeL > 1e-9 || e.easeR < 1.0 - 1e-9) {
        // RPE Next eventEasing：对整条缓动曲线取 [easeL, easeR] 子段，再按端点归一化
        double cl = EasingCurve(e.easeL, e.easing);
        double cr = EasingCurve(e.easeR, e.easing);
        double range = cr - cl;
        if (fabs(range) < 1e-9) amt = p;
        else amt = (EasingCurve(e.easeL + (e.easeR - e.easeL) * p, e.easing) - cl) / range;
    } else {
        amt = EasingCurve(p, e.easing);
    }
    return e.s + (e.e - e.s) * amt;
}

static double TrackValue(const CTrack& tr, double t) {
    if (tr.ev.empty()) return 0.0;
    // RPE Next EventTrack.value：取 start <= t 的最后一个事件；早于首个事件时取首个事件
    // （进度夹到 0），晚于其 end 时进度夹到 1 并保持终值，直到下一个事件开始。
    int lo = 0, hi = (int)tr.ev.size();
    while (lo < hi) { int mid = (lo + hi) / 2; if (tr.ev[mid].sSec <= t) lo = mid + 1; else hi = mid; }
    int k = lo - 1;
    if (k < 0) k = 0;
    return SampleCEv(tr.ev[(size_t)k], t);
}

static double TrackSum(const std::vector<CTrack>& tracks, double t) {
    double s = 0.0;
    for (size_t i = 0; i < tracks.size(); i++) s += TrackValue(tracks[i], t);
    return s;
}

// ---------------------------------------------------------------- 流速积分
static double IntegrateEv(const CEv& e, double a, double b) {
    double dur = b - a;
    if (dur <= 0) return 0.0;
    if (e.curve == CM_EASE && !e.bez && e.easing == 1) return dur * (SampleCEv(e, a) + SampleCEv(e, b)) * 0.5;
    const int N = 20;
    double step = (b - a) / (double)N;
    double sum = 0;
    for (int i = 0; i <= N; i++) {
        double w = (i == 0 || i == N) ? 1.0 : ((i & 1) ? 4.0 : 2.0);
        sum += w * SampleCEv(e, a + step * i);
    }
    return sum * step / 3.0;
}

static void BuildSpeed(CSpeed& sp, const std::vector<CEv>& evIn) {
    sp.ev = evIn;
    sp.cut.clear(); sp.dist.clear(); sp.segEv.clear();
    if (sp.ev.empty()) { sp.firstT = sp.lastT = 0; sp.lastDist = 0; sp.zero = 0; return; }
    std::vector<double> cuts;
    cuts.push_back(0.0);
    for (size_t i = 0; i < sp.ev.size(); i++) { cuts.push_back(sp.ev[i].sSec); cuts.push_back(sp.ev[i].eSec); }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end(), [](double a, double b) { return fabs(a - b) < 1e-9; }), cuts.end());
    sp.cut = cuts;
    double acc = 0.0;
    for (size_t i = 0; i + 1 < cuts.size(); i++) {
        double a = cuts[i], b = cuts[i + 1], mid = (a + b) * 0.5;
        int lo = 0, hi = (int)sp.ev.size();
        while (lo < hi) { int m = (lo + hi) / 2; if (sp.ev[m].sSec <= mid) lo = m + 1; else hi = m; }
        int idx = lo - 1;
        sp.segEv.push_back(idx);
        sp.dist.push_back(acc);
        if (idx >= 0) acc += IntegrateEv(sp.ev[(size_t)idx], a, b);
    }
    sp.firstT = cuts.front();
    sp.lastT = cuts.back();
    sp.lastDist = acc;
    // zero = raw(0)
    {
        double t = 0.0;
        if (t <= sp.firstT) sp.zero = (t - sp.firstT) * TrackValue(CTrack(), sp.firstT);   // 占位，下面重算
    }
    // 计算 raw(0)：用与 raw() 相同逻辑（不能递归）
    double t0 = 0.0;
    if (t0 <= sp.firstT) {
        // 取 firstT 处生效事件的值
        int lo = 0, hi = (int)sp.ev.size();
        while (lo < hi) { int m = (lo + hi) / 2; if (sp.ev[m].sSec <= sp.firstT) lo = m + 1; else hi = m; }
        int idx = lo - 1; if (idx < 0) idx = 0;
        sp.zero = (t0 - sp.firstT) * SampleCEv(sp.ev[(size_t)idx], sp.firstT);
    }
}

double CSpeed::raw(double t) const {
    if (ev.empty()) return 0.0;
    if (t <= firstT) {
        int lo = 0, hi = (int)ev.size();
        while (lo < hi) { int m = (lo + hi) / 2; if (ev[m].sSec <= firstT) lo = m + 1; else hi = m; }
        int idx = lo - 1; if (idx < 0) idx = 0;
        return (t - firstT) * SampleCEv(ev[(size_t)idx], firstT);
    }
    if (t >= lastT) {
        int lo = 0, hi = (int)ev.size();
        while (lo < hi) { int m = (lo + hi) / 2; if (ev[m].sSec <= lastT) lo = m + 1; else hi = m; }
        int idx = lo - 1; if (idx < 0) idx = 0;
        return lastDist + (t - lastT) * SampleCEv(ev[(size_t)idx], lastT);
    }
    int lo = 0, hi = (int)cut.size();
    while (lo < hi) { int m = (lo + hi) / 2; if (cut[m] <= t) lo = m + 1; else hi = m; }
    int seg = lo - 1;
    if (seg < 0) seg = 0;
    if (seg >= (int)segEv.size()) seg = (int)segEv.size() - 1;
    int idx = segEv[(size_t)seg];
    double d = dist[(size_t)seg];
    if (idx >= 0) d += IntegrateEv(ev[(size_t)idx], cut[(size_t)seg], t);
    return d;
}

double CSpeed::distance(double t) const { return (raw(t) - zero) * 120.0; }

// ---------------------------------------------------------------- 编译
static CEv MakeCEv(const Ev& ev, const TempoMap& tm, double factor) {
    CEv c;
    c.sSec = tm.Sec(ev.start, factor);
    c.eSec = tm.Sec(ev.end, factor);
    if (c.eSec < c.sSec) c.eSec = c.sSec;
    c.s = ev.s; c.e = ev.e; c.easing = ev.easing; c.bez = ev.bez;
    c.curve = ev.curve; c.pointInterp = ev.pointInterp; c.cpts = ev.cpts;
    c.easeL = ev.easeL; c.easeR = ev.easeR;
    for (int i = 0; i < 4; i++) c.bz[i] = ev.bz[i];
    c.hasExpr = false;
    if (ev.curve == CM_EXPR && !ev.expr.empty()) {
        ExprProgram pr;
        if (CompileExpr(ev.expr, pr) && pr.ok) { c.hasExpr = true; c.expr = pr; }
    }
    return c;
}

static double CLineFloor(const CLine& cl, double sec) {
    double f = 0.0;
    for (size_t k = 0; k < cl.spd.size(); k++) f += cl.spd[k].distance(sec);
    return f;
}

void CompileChart(const Chart& c, Compiled& out) {
    out.tempo.Build(c.bpms);
    out.lines.assign(c.lines.size(), CLine());
    for (size_t i = 0; i < c.lines.size(); i++) {
        const Line& L = c.lines[i];
        CLine& cl = out.lines[i];
        cl.factor = L.bpmFactor > 0.01 ? L.bpmFactor : 1.0;
        cl.spd.clear();
        for (int t = 0; t < 4; t++) cl.tr[t].assign(L.layers.size(), CTrack());
        for (size_t k = 0; k < L.layers.size(); k++) {
            const Layer& ly = L.layers[k];
            for (int t = 0; t < 4; t++) {
                std::vector<CEv> arr;
                arr.reserve(ly.tr[t].size());
                for (size_t j = 0; j < ly.tr[t].size(); j++) arr.push_back(MakeCEv(ly.tr[t][j], out.tempo, cl.factor));
                std::stable_sort(arr.begin(), arr.end(), [](const CEv& a, const CEv& b) { return a.sSec < b.sSec; });
                // 谱面模型里空轨就是没有任何事件；第 0 层空轨的默认值只在求值时提供
                // （alpha=255、moveX/moveY/rotate=0；额外的空层贡献 0）。
                if (arr.empty() && k == 0) {
                    CEv d;
                    d.sSec = d.eSec = 0.0;
                    d.s = d.e = (t == TR_ALPHA) ? 255.0 : 0.0;
                    arr.push_back(d);
                }
                cl.tr[t][k].ev.swap(arr);
            }
            std::vector<CEv> sp;
            for (size_t j = 0; j < ly.tr[TR_SPEED].size(); j++) sp.push_back(MakeCEv(ly.tr[TR_SPEED][j], out.tempo, cl.factor));
            std::stable_sort(sp.begin(), sp.end(), [](const CEv& a, const CEv& b) { return a.sSec < b.sSec; });
            if (sp.empty() && k == 0) {
                CEv d;   // 第 0 层空流速轨：默认流速 10（与 RPE Next 新建线一致）
                d.sSec = d.eSec = 0.0; d.s = d.e = 10.0;
                sp.push_back(d);
            }
            CSpeed cs;
            BuildSpeed(cs, sp);
            cl.spd.push_back(cs);
        }
        // 预算每个音符的秒与起始/结束 floor，预览每帧不再重复积分流速
        size_t nn = L.notes.size();
        cl.nStartSec.resize(nn); cl.nEndSec.resize(nn);
        cl.nStartFloor.resize(nn); cl.nEndFloor.resize(nn);
        cl.minSpeed = 1.0;
        for (size_t ni = 0; ni < nn; ni++) {
            const Note& n = L.notes[ni];
            double sSec = out.tempo.Sec(n.start, cl.factor);
            double eSec = (n.type == 2) ? out.tempo.Sec(n.end, cl.factor) : sSec;
            cl.nStartSec[ni] = sSec; cl.nEndSec[ni] = eSec;
            cl.nStartFloor[ni] = CLineFloor(cl, sSec);
            cl.nEndFloor[ni] = CLineFloor(cl, eSec);
            double av = fabs(n.speed);
            if (av < 1e-9) av = 1.0;
            if (av < cl.minSpeed) cl.minSpeed = av;
        }
    }
    // 同时音符判定（对齐 RPE Next noteDraft.simultaneous：同一时刻音符数 > 1 的全部高亮）
    std::unordered_map<long long, int> simCount;
    for (size_t i = 0; i < out.lines.size(); i++) {
        const CLine& cl = out.lines[i];
        for (double t : cl.nStartSec) simCount[llround(t * 1e6)]++;
    }
    for (size_t i = 0; i < out.lines.size(); i++) {
        CLine& cl = out.lines[i];
        cl.nHighlight.resize(cl.nStartSec.size(), 0);
        for (size_t ni = 0; ni < cl.nStartSec.size(); ni++)
            cl.nHighlight[ni] = simCount[llround(cl.nStartSec[ni] * 1e6)] > 1 ? 1 : 0;
    }
    out.zOrder.resize(c.lines.size());
    for (size_t i = 0; i < c.lines.size(); i++) out.zOrder[i] = (int)i;
    std::stable_sort(out.zOrder.begin(), out.zOrder.end(), [&c](int a, int b) {
        if (c.lines[(size_t)a].zOrder != c.lines[(size_t)b].zOrder) return c.lines[(size_t)a].zOrder < c.lines[(size_t)b].zOrder;
        return a < b;
    });
    out.valid = true;
}

// ---------------------------------------------------------------- 线状态
double LineFloorAt(const Compiled& cc, int idx, double sec) {
    if (idx < 0 || idx >= (int)cc.lines.size()) return 0.0;
    return CLineFloor(cc.lines[(size_t)idx], sec);
}

void EvalAllLinesAt(const Compiled& cc, const Chart& c, double sec, std::vector<LState>& out, double psx, double psy) {
    const size_t n = c.lines.size();
    out.assign(n, LState());
    for (size_t i = 0; i < n; i++) out[i].x = out[i].y = out[i].rot = out[i].alpha = out[i].floor = 0;
    if (!cc.valid || cc.lines.size() != n) return;
    // 本地状态（与 RPE Next SceneRuntime.sampler 一致：先适配 positionScale，再解析父线）
    for (size_t i = 0; i < n; i++) {
        const CLine& cl = cc.lines[i];
        out[i].alpha = TrackSum(cl.tr[0], sec);
        out[i].x = TrackSum(cl.tr[1], sec) * psx;
        out[i].y = TrackSum(cl.tr[2], sec) * psy;
        out[i].rot = TrackSum(cl.tr[3], sec);
        out[i].floor = CLineFloor(cl, sec);
    }
    // 迭代解析父线（避免递归过深）；out 就地保存结果
    std::vector<unsigned char> state(n, 0);   // 0 未算 1 计算中 2 完成
    std::vector<int> stack;
    for (size_t root = 0; root < n; root++) {
        if (state[root] == 2) continue;
        stack.push_back((int)root);
        while (!stack.empty()) {
            int i = stack.back();
            if (state[(size_t)i] == 2) { stack.pop_back(); continue; }
            int parent = c.lines[(size_t)i].father;
            bool hasParent = parent >= 0 && parent < (int)n && parent != i;
            if (hasParent && state[(size_t)parent] == 0) {
                state[(size_t)i] = 1;
                stack.push_back(parent);
                continue;
            }
            if (state[(size_t)i] == 0) state[(size_t)i] = 1;
            if (hasParent && state[(size_t)parent] == 2) {
                LState cur = out[(size_t)i];
                const LState& anc = out[(size_t)parent];
                double angle = -anc.rot * kPi / 180.0;
                double cs = cos(angle), sn = sin(angle);
                double x = cur.x, y = cur.y;
                cur.x = anc.x + x * cs - y * sn;
                cur.y = anc.y + x * sn + y * cs;
                if (c.lines[(size_t)i].rotateWithFather) cur.rot += anc.rot;
                out[(size_t)i] = cur;
            }
            state[(size_t)i] = 2;
            stack.pop_back();
        }
    }
}

LState EvalLineAt(const Compiled& cc, const Chart& c, int idx, double sec, double psx, double psy) {
    LState st;
    st.x = st.y = st.rot = st.alpha = st.floor = 0;
    if (!cc.valid || idx < 0 || idx >= (int)cc.lines.size() || idx >= (int)c.lines.size()) return st;
    std::vector<LState> all;
    EvalAllLinesAt(cc, c, sec, all, psx, psy);
    return all[(size_t)idx];
}

NoteGeo EvalNoteAt(const Compiled& cc, const Chart& c, int lineIdx, int noteIdx, const LState& ls, double sec,
                   double psx, double psy) {
    NoteGeo g;
    g.visible = false; g.activeHold = false; g.x = g.y = g.tx = g.ty = 0; g.lx = g.ly = g.ltx = g.lty = 0; g.alpha = 0; g.hold = false;
    if (!cc.valid || lineIdx < 0 || lineIdx >= (int)cc.lines.size() || lineIdx >= (int)c.lines.size()) return g;
    const Line& L = c.lines[(size_t)lineIdx];
    if (noteIdx < 0 || noteIdx >= (int)L.notes.size()) return g;
    const Note& n = L.notes[(size_t)noteIdx];
    const CLine& cl = cc.lines[(size_t)lineIdx];
    g.hold = (n.type == 2);
    double startSec, endSec, startFloor, endFloor;
    if (noteIdx < (int)cl.nStartSec.size()) {
        startSec = cl.nStartSec[(size_t)noteIdx]; endSec = cl.nEndSec[(size_t)noteIdx];
        startFloor = cl.nStartFloor[(size_t)noteIdx]; endFloor = cl.nEndFloor[(size_t)noteIdx];
    } else {
        startSec = cc.tempo.Sec(n.start, cl.factor);
        endSec = (n.type == 2) ? cc.tempo.Sec(n.end, cl.factor) : startSec;
        startFloor = CLineFloor(cl, startSec); endFloor = CLineFloor(cl, endSec);
    }
    // RPE Next visibleNotes：超出 end 或还没有进入 visibleTime 都不可见
    if (sec > endSec + 1e-9) return g;
    if (sec < startSec - n.visibleTime) return g;
    // RPE Next：isCover=1 时，非零速音符越过判定线后剪掉（Hold 以尾段 floor 判定）
    if (L.isCover == 1 && fabs(n.speed) > 1e-9) {
        double coverFloor = (n.type == 2 ? endFloor : startFloor) + n.yOff;
        if (coverFloor < ls.floor) return g;
    }
    bool activeHold = (n.type == 2) && (sec >= startSec - 1e-9);
    double off = n.yOff;
    double dist = activeHold ? off : (startFloor - ls.floor + off);
    double speed = n.speed;
    double side = n.above ? 1.0 : -1.0;
    double vertical = dist * speed * side;
    double horizontal = n.x;
    double tail = (endFloor - ls.floor + off) * speed * side;
    // RPE Next previewNotePosition：根判定线上的音符局部距离乘 positionScale；有父线时不缩放
    if (L.father < 0) {
        horizontal *= psx; vertical *= psy; tail *= psy;
    }
    // 局部 → 世界（绕判定线旋转；RPE 正角度 = 屏幕顺时针）
    double ang = ls.rot * kPi / 180.0;
    double cs = cos(ang), sn = sin(ang);
    auto toWorld = [&](double lx, double ly, double& wx, double& wy) {
        wx = ls.x + lx * cs + ly * sn;
        wy = ls.y - lx * sn + ly * cs;
    };
    toWorld(horizontal, vertical, g.x, g.y);
    toWorld(horizontal, tail, g.tx, g.ty);
    g.lx = horizontal; g.ly = vertical; g.ltx = horizontal; g.lty = tail;
    g.activeHold = activeHold;
    // RPE Next：音符透明度只来自自身 alpha（判定线消失事件不隐藏音符）
    g.alpha = n.alpha;
    g.visible = true;
    return g;
}
// ---- 噪域（Phigros blockAreaList）缓动与求值 ----
// 官方 easeType（GetEase 反汇编）：0 线性；1..3 Quad In/Out/InOut；4..6 Cubic；7..9 Quart；
// 10..12 Quint；13 恒 0；14 恒 1；>=15 线性。旧版把 1..3 当 Sine 是错位映射。
static double BlockEase(double x, int type) {
    if (x <= 0) return 0.0;
    if (x >= 1) return 1.0;
    int e = type;
    if (e >= 1 && e <= 12) {
        int n = (e - 1) / 3 + 2;
        int phase = (e - 1) % 3;
        if (phase == 0) return pow(x, (double)n);
        if (phase == 1) return 1.0 - pow(1.0 - x, (double)n);
        return x < 0.5 ? 0.5 * pow(2.0 * x, (double)n)
                       : 1.0 - 0.5 * pow(2.0 - 2.0 * x, (double)n);
    }
    if (e == 13) return 0.0;
    if (e == 14) return 1.0;
    return x;
}

static double BlockSafeDiv(double num, double den) {
    return fabs(den) > 1e-12 ? num / den : 1.0;
}

BlockEvalState EvalBlockArea(const BlockArea& a, double sec, double aspect) {
    BlockEvalState st;
    if (!(sec == sec) || sec < a.appearTime || sec >= a.disappearTime) return st;
    // ---- 阶段状态机（PreviewBlockControl.UpdateBlockActivation）----
    // enable >= disable：从未真正生效的预告块，整个 [appear, disappear) 都是 appear(预告层)
    int stage = 0;   // 1 appear / 2 ready / 3 enable / 4 disable
    if (a.enableTime >= a.disableTime) {
        stage = 1;
    } else if (sec < a.enableTime) {
        stage = 1;
    } else if (sec < a.disableTime) {
        stage = 3;
    } else if (a.disappearTime > a.disableTime && sec < a.disappearTime) {
        stage = 4;
    } else {
        return st;
    }
    if (stage == 1) {
        double dt = a.enableTime - sec;
        if (dt >= 0.0 && dt <= 0.5 + 1e-9) stage = 2;   // 激活前 0.5s 白扫光预备层
    }
    if (aspect <= 0.0) aspect = 16.0 / 9.0;

    double left = a.x1 < a.x2 ? a.x1 : a.x2;
    double right = a.x1 < a.x2 ? a.x2 : a.x1;
    double bottom = a.y1 < a.y2 ? a.y1 : a.y2;
    double top = a.y1 < a.y2 ? a.y2 : a.y1;
    double w = right - left, h = top - bottom;
    if (w <= 1e-12 || h <= 1e-12) return st;
    double bx = (left + right) * 0.5, by = (bottom + top) * 0.5;

    // ---- 移动：endPosition 就是目标中心（屏幕百分比，y 向上）----
    // 早于首个事件时不动；插值缓动取“当前事件”的 easeTypeX/Y
    bool hasMove = false;
    double mx = bx, my = by;
    if (!a.moveEvents.empty()) {
        int idx = -1;
        for (size_t i = 0; i < a.moveEvents.size(); i++) {
            if (a.moveEvents[i].time <= sec) idx = (int)i; else break;
        }
        if (idx >= 0) {
            hasMove = true;
            const BlockMoveEv& cur = a.moveEvents[(size_t)idx];
            if (idx + 1 < (int)a.moveEvents.size()) {
                const BlockMoveEv& nxt = a.moveEvents[(size_t)idx + 1];
                double p = nxt.time > cur.time ? (sec - cur.time) / (nxt.time - cur.time) : 0.0;
                double kx = BlockEase(p, cur.easeX);
                double ky = BlockEase(p, cur.easeY);
                mx = cur.x + (nxt.x - cur.x) * kx;
                my = cur.y + (nxt.y - cur.y) * ky;
            } else {
                mx = cur.x; my = cur.y;
            }
        }
    }

    // ---- 缩放（UpdateScale）：只有插值段的锚点会推动中心；末事件只改尺寸不动中心 ----
    struct ScaleNudge { double ax, ay, rx, ry; };
    std::vector<ScaleNudge> sn;
    double sx = 1.0, sy = 1.0;
    if (!a.scaleEvents.empty() && sec >= a.scaleEvents[0].time - 1e-9) {
        int idx = -1;
        for (size_t i = 0; i < a.scaleEvents.size(); i++) {
            if (a.scaleEvents[i].time <= sec) idx = (int)i; else break;
        }
        if (idx >= 0) {
            const BlockScaleEv& cur = a.scaleEvents[(size_t)idx];
            if (idx >= (int)a.scaleEvents.size() - 1) {
                for (int j = 0; j < idx; j++) {
                    const BlockScaleEv& e0 = a.scaleEvents[(size_t)j];
                    const BlockScaleEv& e1 = a.scaleEvents[(size_t)j + 1];
                    ScaleNudge n; n.ax = e0.ax; n.ay = e0.ay;
                    n.rx = BlockSafeDiv(e1.sx, e0.sx); n.ry = BlockSafeDiv(e1.sy, e0.sy);
                    sn.push_back(n);
                }
                sx = fabs(cur.sx); sy = fabs(cur.sy);
            } else {
                const BlockScaleEv& nxt = a.scaleEvents[(size_t)idx + 1];
                double p = nxt.time > cur.time ? (sec - cur.time) / (nxt.time - cur.time) : 0.0;
                double kx = BlockEase(p, cur.easeX), ky = BlockEase(p, cur.easeY);
                double ix = cur.sx + (nxt.sx - cur.sx) * kx;
                double iy = cur.sy + (nxt.sy - cur.sy) * ky;
                double rx = BlockSafeDiv(ix, cur.sx), ry = BlockSafeDiv(iy, cur.sy);
                ScaleNudge n; n.ax = cur.ax; n.ay = cur.ay; n.rx = rx; n.ry = ry;
                sn.push_back(n);
                for (int j = 0; j < idx; j++) {
                    const BlockScaleEv& e0 = a.scaleEvents[(size_t)j];
                    const BlockScaleEv& e1 = a.scaleEvents[(size_t)j + 1];
                    ScaleNudge q; q.ax = e0.ax; q.ay = e0.ay;
                    q.rx = BlockSafeDiv(e1.sx, e0.sx); q.ry = BlockSafeDiv(e1.sy, e0.sy);
                    sn.push_back(q);
                }
                sx = fabs(ix); sy = fabs(iy);
            }
        }
    }

    // ---- 旋转（UpdateRotation）：静态末事件只给绝对角，前面各段绕锚点的中心位移要保留 ----
    struct RotNudge { double ax, ay, ddeg; };
    std::vector<RotNudge> rn;
    double rot = 0.0;
    if (!a.rotateEvents.empty()) {
        int idx = -1;
        for (size_t i = 0; i < a.rotateEvents.size(); i++) {
            if (a.rotateEvents[i].time <= sec) idx = (int)i; else break;
        }
        if (idx >= 0) {
            if (idx >= (int)a.rotateEvents.size() - 1) {
                for (int j = 0; j < idx; j++) {
                    RotNudge n; n.ax = a.rotateEvents[(size_t)j].ax; n.ay = a.rotateEvents[(size_t)j].ay;
                    n.ddeg = a.rotateEvents[(size_t)j + 1].rot - a.rotateEvents[(size_t)j].rot;
                    rn.push_back(n);
                }
                rot = a.rotateEvents[(size_t)idx].rot;
            } else {
                const BlockRotEv& cur = a.rotateEvents[(size_t)idx];
                const BlockRotEv& nxt = a.rotateEvents[(size_t)idx + 1];
                double p = nxt.time > cur.time ? (sec - cur.time) / (nxt.time - cur.time) : 0.0;
                double angle = cur.rot + (nxt.rot - cur.rot) * BlockEase(p, cur.ease);
                for (int j = 0; j < idx; j++) {
                    RotNudge n; n.ax = a.rotateEvents[(size_t)j].ax; n.ay = a.rotateEvents[(size_t)j].ay;
                    n.ddeg = a.rotateEvents[(size_t)j + 1].rot - a.rotateEvents[(size_t)j].rot;
                    rn.push_back(n);
                }
                RotNudge n2; n2.ax = cur.ax; n2.ay = cur.ay; n2.ddeg = angle - cur.rot;
                rn.push_back(n2);
                rot = angle;
            }
        }
    }

    // ---- 累积中心位移（缩放/旋转的锚点都用屏幕归一化坐标）----
    double cx = bx, cy = by;
    for (size_t i = 0; i < sn.size(); i++) {
        cx = sn[i].ax + (cx - sn[i].ax) * sn[i].rx;
        cy = sn[i].ay + (cy - sn[i].ay) * sn[i].ry;
    }
    for (size_t i = 0; i < rn.size(); i++) {
        if (fabs(rn[i].ddeg) < 1e-14) continue;
        // 在像素空间（宽=aspect，高=1）绕锚点旋转，再换回归一化坐标
        double rad = rn[i].ddeg * 3.14159265358979323846 / 180.0;
        double c = cos(rad), sn_ = sin(rad);
        double dx = (cx - rn[i].ax) * aspect;
        double dy = (cy - rn[i].ay);
        cx = rn[i].ax + (dx * c - dy * sn_) / aspect;
        cy = rn[i].ay + (dx * sn_ + dy * c);
    }

    // ---- 四角：中心 + R(rot)·(±size/2)，再整体平移到 move 目标中心 ----
    double rad = rot * 3.14159265358979323846 / 180.0;
    double cs = cos(rad), snr = sin(rad);
    double halfW = w * sx * 0.5, halfH = h * sy * 0.5;
    const int ox[4] = { -1, 1, 1, -1 };
    const int oy[4] = { -1, -1, 1, 1 };
    double shiftx = hasMove ? (mx - bx) : 0.0;
    double shifty = hasMove ? (my - by) : 0.0;
    for (int i = 0; i < 4; i++) {
        double dx = ox[i] * halfW * aspect;
        double dy = oy[i] * halfH;
        double rx = dx * cs - dy * snr;
        double ry = dx * snr + dy * cs;
        st.x[i] = cx + rx / aspect + shiftx;
        st.y[i] = cy + ry + shifty;
    }
    st.visible = true;
    st.state = stage;
    st.active = (stage == 3);
    st.alpha = 1.0f;
    return st;
}
