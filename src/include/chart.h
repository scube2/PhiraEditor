// ============================================================================
//  chart.h — Phira 谱面数据模型（chart.json：沿用 RPE 字段约定，供 Phira 游玩的自制谱）
//
//  时间基准：RPE 以“拍 (beat)”为单位，拍↔秒由 TempoMap(BPMList) 换算；
//  编辑器界面统一展示“帧”：1 帧 = 1 ms（frame f ↔ 秒 = f × 0.001），
//  与 audio_core 的 1 ms 分析帧一一对应。
//  偏移 offset(ms)：音频秒 = beat 秒 − offset / 1000（即 offset = −t0×1000）。
// ============================================================================
#ifndef PHIRA_CHART_H
#define PHIRA_CHART_H

#include "common.h"
#include "json.h"

static const double kFrameSec = 0.001;        // 1 帧 = 1 ms（精准固定帧，分析帧与谱面时间轴统一）
static const int    kFramesPerSec = 1000;

// 事件轨道类型
enum TrackKind { TR_ALPHA = 0, TR_MOVEX = 1, TR_MOVEY = 2, TR_ROTATE = 3, TR_SPEED = 4, TR_COUNT = 5 };

// 变化曲线描述方式（三选一）
enum CurveMode { CM_EASE = 0, CM_EXPR = 1, CM_POINTS = 2 };

// 点描述曲线的中间点：x、y 都是 0~1 的归一化进度（界面按 0~100% 显示）
struct CurvePoint {
    double x, y;
    CurvePoint() : x(0), y(0) {}
    CurvePoint(double px, double py) : x(px), y(py) {}
};

// 一个事件（关键帧对：起点→终点 + 三种变化曲线描述之一）
struct Ev {
    double start, end;     // 拍
    double s, e;           // 起始值 / 结束值
    int curve;             // CurveMode：内置缓动 / 表达式 / 点描述
    int easing;            // 1..29；bez=true 时走贝塞尔
    bool bez;              // 是否贝塞尔（三次贝塞尔 P0(0,0) P1(x1,y1) P2(x2,y2) P3(1,1)）
    float bz[4];           // bezierPoints: x1,y1,x2,y2
    double easeL, easeR;   // easingLeft / easingRight（RPE 缓动区间，默认 0..1）
    std::wstring expr;     // 表达式 y=f(x)，x 时间 0~100%，y 变化进度 0~100%（旧 p 写法仍兼容）
    int pointInterp;       // 0 = n+1 次多项式穿过 n+2 个点；1 = 点间折线（默认）
    std::vector<CurvePoint> cpts;   // 中间点（不含固定端点 (0,0) 与 (1,1)），x 递增
    Ev() : start(0), end(0), s(0), e(0), curve(CM_EASE), easing(1), bez(false), easeL(0.0), easeR(1.0), pointInterp(1) {
        bz[0] = bz[1] = bz[2] = bz[3] = 0;
    }
};

// 事件层（一条判定线可有多层，同类型事件按层求和）
struct Layer {
    std::vector<Ev> tr[TR_COUNT];
};

// 音符（RPE 字段）
struct Note {
    int type;              // 1 Tap / 2 Hold / 3 Flick / 4 Drag
    int above;             // 1 = 线之上（正向），0 = 线之下
    double start, end;     // 拍（Hold 的 end = 尾）
    double x;              // positionX（-675 ~ 675，可更大）
    double yOff;           // yOffset（floor 单位）
    double alpha;          // 0..255
    double size;           // 尺寸（默认 1）
    double speed;          // 单音符速度倍率（默认 1）
    int isFake;            // 1 = 假音符
    double visibleTime;    // 可见时间（秒，999999 默认）
    int uid;               // 编辑器内部唯一编号
    Note() : type(1), above(1), start(0), end(0), x(0), yOff(0), alpha(255), size(1), speed(1),
             isFake(0), visibleTime(999999), uid(0) {}
};

// 判定线
struct Line {
    std::wstring name;
    std::wstring texture;  // 默认 "line.png"
    double anchorX, anchorY;
    int father;            // 父线索引（-1 无）
    int isCover;
    double zOrder;
    double bpmFactor;      // bpmfactor（1.0）
    bool rotateWithFather; // RPE rotateWithFather：子线是否继承父线旋转（新建判定线默认 true，与 RPE Next 一致）
    int uid;               // v16：编辑器内部稳定编号（不写入 chart.json，只用于内容指纹区分同名/同内容的判定线）
    std::vector<Layer> layers;
    std::vector<Note> notes;
    Line() : texture(L"line.png"), anchorX(0.5), anchorY(0.5), father(-1), isCover(1), zOrder(0), bpmFactor(1.0), rotateWithFather(true), uid(0) {}
};

struct BpmEntry {
    double bpm;
    double beat;           // 从该拍开始生效
    BpmEntry() : bpm(120), beat(0) {}
    BpmEntry(double b, double at) : bpm(b), beat(at) {}
};

// ---- 噪域（Phigros 4.0 blockAreaList；时间单位=音乐秒，不是拍）----
struct BlockMoveEv {
    double time;           // 音乐秒（与谱面时间轴 sec 一致）
    double x, y;           // 目标中心（归一化，0~1 对应渲染范围）
    int easeX, easeY;
    BlockMoveEv() : time(0), x(0.5), y(0.5), easeX(0), easeY(0) {}
};
struct BlockScaleEv {
    double time;
    double ax, ay;         // 缩放中心（归一化）
    double sx, sy;
    int easeX, easeY;
    BlockScaleEv() : time(0), ax(0.5), ay(0.5), sx(1), sy(1), easeX(0), easeY(0) {}
};
struct BlockRotEv {
    double time;
    double ax, ay;         // 旋转中心（归一化）
    double rot;            // 角度
    int ease;
    BlockRotEv() : time(0), ax(0.5), ay(0.5), rot(0), ease(0) {}
};
struct BlockArea {
    double x1, y1, x2, y2; // bottomLeftPercentage / topRightPercentage（可不保证顺序）
    double appearTime, enableTime, disableTime, disappearTime;   // 音乐秒
    bool isSubtract;       // 反转噪域
    std::vector<BlockMoveEv> moveEvents;
    std::vector<BlockScaleEv> scaleEvents;
    std::vector<BlockRotEv> rotateEvents;
    int uid;
    BlockArea() : x1(0.35), y1(0.35), x2(0.65), y2(0.65), appearTime(0), enableTime(0),
                  disableTime(1e9), disappearTime(1e9), isSubtract(false), uid(0) {}
};

struct Chart {
    std::wstring name, charter, composer, illustrator, level;
    double offset;         // ms（音频秒 = 拍秒 − offset/1000）
    int rpeVersion;
    std::vector<BpmEntry> bpms;
    std::vector<Line> lines;
    std::vector<BlockArea> blocks;   // 噪域 blockAreaList（可选）
    int curBlock;          // 编辑器当前噪域索引
    int curLine;           // 编辑器当前判定线
    int curLayer;          // 编辑器当前事件层
    int nextUid;

    // 资源（v18：按 Phira 标准拆分为 封面 illustration 与 游玩背景 background）
    std::wstring musicPath;    // 原始音乐文件绝对路径（导出时读取字节）
    std::wstring musicName;    // 导出时 zip 内的文件名
    std::wstring illustPath;   // 封面（info.yml: illustration）本地路径；空 = 使用 default_picture.png
    std::wstring illustName;   // 封面在谱面包内的文件名（默认 default_picture.png）
    std::wstring bgPath;       // 游玩背景（info.yml: background / RPE META.background）本地路径；空 = 使用 default_picture.png
    std::wstring bgName;       // 游玩背景在谱面包内的文件名（默认 default_picture.png）

    Chart() : offset(0), rpeVersion(150), curBlock(0), curLine(0), curLayer(0), nextUid(1) {
        name = L"未命名谱面"; charter = L""; composer = L""; illustrator = L""; level = L"Lv.1";
        illustName = L"default_picture.png"; bgName = L"default_picture.png";
        bpms.push_back(BpmEntry(120.0, 0.0));
    }

    void NewDefault(const std::wstring& title);
    Line MakeLine(const std::wstring& nm) const;
    Line& CurLine() { if (lines.empty()) { lines.push_back(MakeLine(L"主判定线")); lines.back().uid = nextUid++; } if (curLine < 0 || curLine >= (int)lines.size()) curLine = 0; return lines[(size_t)curLine]; }
    const Line& CurLine() const { static Line dummy; if (lines.empty() || curLine < 0 || curLine >= (int)lines.size()) return dummy; return lines[(size_t)curLine]; }
    Layer& CurLayer() {
        Line& l = CurLine();
        if (l.layers.empty()) l.layers.push_back(Layer());
        if (curLayer < 0 || curLayer >= (int)l.layers.size()) curLayer = 0;
        return l.layers[(size_t)curLayer];
    }
};

// 节拍 <-> JSON 拍三元组 [i, n, d]
double BeatFromJson(const Json* j, double def = 0.0);
Json   JsonOfBeat(double beat);
double BeatFromTriple(double i, double n, double d);

// chart.json（RPE 格式）读写
bool ChartFromJson(const Json& root, Chart& c, std::wstring* err);
// fitTolPct：导出拟合误差上限（占变化进度 0~100% 的百分点，默认 0.5，越小分段越密）
// 表达式 / 点描述等扩展曲线在导出时会烘焙成 Phira 标准的多段线性事件，不再写出任何私有扩展字段。
Json ChartToJson(const Chart& c, double fitTolPct = 0.5);

// info.yml（Phira ChartInfo；v18 额外写出 background 字段供游玩背景使用）
std::wstring WriteInfoYml(const Chart& c);
bool ParseInfoYml(const std::string& txt, std::wstring* name, std::wstring* chartFile, std::wstring* music,
                  std::wstring* illustration, std::wstring* background, std::wstring* level,
                  std::wstring* charter, std::wstring* composer, std::wstring* illustrator);

// 工具
std::wstring NoteTypeName(int type);
const wchar_t* TrackName(int track);
std::wstring EvDesc(const Ev& ev);
void SortEvents(std::vector<Ev>& v);

#endif // PHIRA_CHART_H