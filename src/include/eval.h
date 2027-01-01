// ============================================================================
//  eval.h — 谱面运行时求值：缓动 29 种 + 贝塞尔、节拍↔秒(TempoMap)、
//           编译后的判定线事件轨（含流速积分与父线合成）、音符几何
//  语义对齐 Phira 游玩规则与 RPE Next 参考实现：
//    · 同类型事件跨事件层求和；事件按“起点≤t 的最后一个”生效
//    · 流速积分 floor(t) = Σ层 (∫speed dt − ∫₀speed dt) × 120
//    · 音符纵向距离 = (startFloor − floor(t) + yOffset) × speed × side
//    · 父线：子线本地坐标按父线旋转反向映射后平移
// ============================================================================
#ifndef PHIRA_EVAL_H
#define PHIRA_EVAL_H

#include "chart.h"

// 缓动（type 1..29）与贝塞尔（4 控制点）
double EasingCurve(double progress, int type);
double BezierCurve(double progress, const float pts[4]);
const wchar_t* EasingName(int type);            // 缓动 1..29 的中文名称（对话框 / 帮助显示用）

// ---- 变化曲线表达式 ----
// 语言：x 为时间（0~100%），表达式算出的 y 为变化进度（0~100%）。
//   为兼容旧谱面仍接受 p / t（0→1，结果按 0→1 解释）。
//   · 数字（含小数、科学计数法 1e-3）、常量 pi / tau / e / phi
//   · 运算 + - * / % ^（也可写 **）、括号、隐式乘法 2x / 2(x+1)
//   · 一元 + - !；比较 < <= > >= == !=；逻辑 && ||；三元 cond ? a : b
//   · 函数：sin cos tan asin acos atan atan2 sinh cosh tanh exp ln log lg log2 log10
//           sqrt cbrt abs sign floor ceil round trunc fract min max pow mod hypot
//           step smoothstep lerp clamp if deg rad tri
//   · 支持全角符号（（）×÷＋－＝等）、π、≤ ≥ ≠ 自动转成半角等价写法
struct ExprNode {
    int kind;              // 0 常数 / 1 变量 / 2 一元 / 3 二元 / 4 函数 / 5 三元条件
    int op;                // 变量 kind=1: 0=x(0~100) 1=p/t(0~1)；一元: 1 neg 2 not；二元: 1+ 2- 3* 4/ 5% 6^ 7< 8<= 9> 10>= 11== 12!= 13&& 14||；函数: 函数号
    double num;
    std::vector<int> ch;
    ExprNode() : kind(0), op(0), num(0) {}
};
struct ExprProgram {
    std::vector<ExprNode> nodes;
    int root;
    bool ok;
    bool usesX;            // 表达式里用了 x（0~100 语义）；否则按旧 p/t 的 0~1 语义
    std::wstring err;      // 编译失败原因（中文，带出错位置）
    ExprProgram() : root(-1), ok(false), usesX(false) {}
    double Eval(double p) const;
};
bool CompileExpr(const std::wstring& text, ExprProgram& out);   // 空文本 → ok=false（err 为空）
// 点描述曲线求值：固定端点 (0,0)、(1,1) + pts 中间点（x 递增）。interp: 0 多项式 / 1 折线
double PointCurveEval(double p, const std::vector<CurvePoint>& pts, int interp);
// 统一取“变化进度”：按 curve 选择 表达式 / 点描述 / 贝塞尔 / 缓动 1..29；p 自动夹到 [0,1]
double CurveProgress(double p, int easing, bool bez, const float bz[4], const ExprProgram* expr,
                     int curve = CM_EASE, int pointInterp = 1, const std::vector<CurvePoint>* pts = nullptr);

// ---- 噪域（blockAreaList）求值 ----
// 返回归一化坐标系（左下 (0,0)，右上 (1,1)，y 向上）下按顺时针顺序的左下/右下/右上/左上角点。
struct BlockEvalState {
    // 与 Phigros PreviewBlockControl 对齐的阶段：0 无 / 1 预告(appear) / 2 预备(ready，激活前 0.5s) / 3 生效(enable) / 4 失效(disable)
    bool visible;
    bool active;        // enableTime <= t < disableTime
    int state;
    float alpha;
    double x[4], y[4];
    BlockEvalState() : visible(false), active(false), state(0), alpha(0) {}
};
BlockEvalState EvalBlockArea(const BlockArea& a, double sec, double aspect = 16.0 / 9.0);

struct TempoMap {
    std::vector<double> beat, spb, sec;   // 各 BPM 段起点
    void Build(const std::vector<BpmEntry>& list);
    double Sec(double b, double factor = 1.0) const;
    double Beat(double s, double factor = 1.0) const;
    double BpmAtBeat(double b) const;
};

struct CEv {
    double sSec, eSec, s, e; int easing; bool bez; float bz[4];
    double easeL, easeR;   // RPE easingLeft / easingRight
    int curve;             // CurveMode
    int pointInterp;       // 点描述：0 多项式 / 1 折线（默认）
    std::vector<CurvePoint> cpts;
    bool hasExpr;          // 有可用的表达式（curve == CM_EXPR 且编译成功）
    ExprProgram expr;
    CEv() : sSec(0), eSec(0), s(0), e(0), easing(1), bez(false), easeL(0.0), easeR(1.0), curve(CM_EASE), pointInterp(1), hasExpr(false) { bz[0] = bz[1] = bz[2] = bz[3] = 0; }
};
struct CTrack { std::vector<CEv> ev; };   // 单个事件层的一条轨道

struct CSpeed {
    std::vector<CEv> ev;
    std::vector<double> cut;       // 分段切点
    std::vector<double> dist;      // 各切点处的累计积分（不含尾部外推）
    std::vector<int> segEv;        // 各段生效事件下标（-1 无）
    double firstT, lastT, lastDist, zero;
    CSpeed() : firstT(0), lastT(0), lastDist(0), zero(0) {}
    double raw(double t) const;
    double distance(double t) const;
};

struct CLine {
    double factor;
    std::vector<CTrack> tr[4];     // 0 alpha / 1 moveX / 2 moveY / 3 rotate；每层一条，求值后跨层求和
    std::vector<CSpeed> spd;       // 每个事件层一条流速积分
    // 编译时预算好的音符时间与 floor（与 RPE Next SceneRuntime.noteEntry 一致）
    std::vector<double> nStartSec, nEndSec, nStartFloor, nEndFloor;
    std::vector<unsigned char> nHighlight;   // 同时音符（同一时刻有 >=2 个音符）→ 预览使用官方包 *_mh 高亮贴图
    double minSpeed;
    CLine() : factor(1.0), minSpeed(1.0) {}
};

struct Compiled {
    TempoMap tempo;
    std::vector<CLine> lines;
    std::vector<int> zOrder;       // 按 zOrder 升序的线索引
    bool valid;
    Compiled() : valid(false) {}
};

void CompileChart(const Chart& c, Compiled& out);

struct LState { double x, y, rot, alpha, floor; };
LState EvalLineAt(const Compiled& cc, const Chart& c, int idx, double sec, double psx = 1.0, double psy = 1.0);
// 同一时刻一次算完所有线（预览/命中用）。psx/psy 为 RPE 预览 positionScale（16:9 时 1.0 / 0.84375）
void EvalAllLinesAt(const Compiled& cc, const Chart& c, double sec, std::vector<LState>& out, double psx = 1.0, double psy = 1.0);
double LineFloorAt(const Compiled& cc, int idx, double sec);

struct NoteGeo {
    bool visible;
    bool activeHold;
    double x, y;                   // 头部世界坐标（RPE 单位，y 向上）
    double tx, ty;                 // 尾部（仅 Hold）
    double lx, ly, ltx, lty;       // v16：判定线局部坐标（x 沿判定线，y 向上），Hold 贴图在判定线旋转系内竖直绘制
    double alpha;                  // 0..255
    bool hold;
};
NoteGeo EvalNoteAt(const Compiled& cc, const Chart& c, int lineIdx, int noteIdx, const LState& ls, double sec,
                   double psx = 1.0, double psy = 1.0);

#endif // PHIRA_EVAL_H