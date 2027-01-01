// ============================================================================
//  app.h — 应用状态、命令、模态框、输入（app.cpp / ui.cpp）
//  约定：1 帧 = 1 ms（固定不可调）；谱面时间轴 = 所选音频 [0, 时长]
// ============================================================================
#ifndef PHIRA_APP_H
#define PHIRA_APP_H

#include "common.h"
#include "chart.h"
#include "eval.h"
#include "audio_doc.h"
#include "noteskin.h"
#include "wsola_player.h"
#include "zip.h"
#include "editbox.h"
#include "hitsound.h"
#include "keyframes.h"

// 普通按钮描述（携带悬停提示：停留 ~0.7 秒后显示约 10 字功能说明）
struct Btn {
    RECT r;
    int id;
    std::wstring label;
    std::wstring tip;
    bool active;
    bool disabled;
    Btn() : id(0), active(false), disabled(false) { memset(&r, 0, sizeof(r)); }
};

// 输入框命中区（主界面/右栏/模态框通用；带 ▲▼ 步进箭头）
struct BoxHit {
    int id;
    RECT r, up, down;
    bool arrows;
    BoxHit() : id(0), arrows(false) { memset(&r, 0, sizeof(r)); memset(&up, 0, sizeof(up)); memset(&down, 0, sizeof(down)); }
};

// 模态框输入项
struct Field {
    std::wstring label;
    std::wstring text;
    RECT r;
    int mode;          // BM_INT / BM_DOT / BM_TEXT
    bool allowMinus;
    bool visible;      // false 时该行不布局、不绘制（事件对话框按曲线方式折叠）
    Field() : r(), mode(BM_INT), allowMinus(false), visible(true) { memset(&r, 0, sizeof(r)); }
};

// 模态框种类
enum ModalKind {
    M_NONE = 0,
    M_NOTE_ADD, M_NOTE_EDIT,
    M_EVENT_ADD, M_EVENT_EDIT,
    M_EVPOINTS,
    M_LINE,
    M_META,
    M_BPM,
    M_LOUD,
    M_HITVOL,
    M_FIT,
    M_BLOCK,
    M_HELP
};

// 普通按钮 ID
enum BtnId {
    B_NEW = 1, B_OPEN, B_AUDIO, B_SAVEJ, B_SAVEASJ, B_PEZ, B_META, B_BPM, B_HELP,
    B_ANALYZEKEYS,
    B_HITVOL, B_FIT, B_KEYS, B_SHOWKEYS,
    B_PLAY, B_SPDN, B_SPDP, B_FOLLOW,
    B_LINE_PREV, B_LINE_NEXT, B_LINE_ADD, B_LINE_DUP, B_LINE_DEL, B_LINE_PROP, B_LINE_COPYNOTES, B_NOISE,
    B_LAYER_PREV, B_LAYER_NEXT, B_LAYER_ADD, B_LAYER_DEL,
    B_ADD_TAP, B_ADD_DRAG, B_ADD_FLICK, B_ADD_HOLD,
    B_NT0, B_NT1, B_NT2, B_NT3,
    B_N_ABOVE, B_N_FAKE,
    B_N_EDIT, B_N_DEL, B_N_COPY, B_N_CUT, B_N_PASTE, B_N_DUP,
    B_E_ADD, B_E_EDIT, B_E_DEL, B_E_DUP,
    B_SNAP, B_ZOOM_IN, B_ZOOM_OUT, B_ZOOM_FIT,
    B_FRAME_DEC, B_FRAME_INC,
    B_EV_ADD0 = 100,   // 行头 + 添加事件：100 + track
    B_MODAL_OK = 500, B_MODAL_CANCEL = 501, B_MODAL_DEL = 502,
    B_TYPE0 = 510,     // 音符类型单选：510 + (type-1)
    B_ABOVE0 = 520, B_ABOVE1 = 521,
    B_BPM_ADD = 530, B_BPM_DEL0 = 540, B_BPM_AUTO = 560,   // 540 + row
    B_FRAME_BOX_DEC = 570, B_FRAME_BOX_INC = 571,
    B_META_COVER = 580, B_META_BG = 581, B_META_COVER_DEF = 582, B_META_BG_DEF = 583,
    B_LOUD = 590, B_LOUD_CUR = 591, B_LOUD_ALL = 592,
    B_CURVE_EASE = 600, B_CURVE_EXPR = 601, B_CURVE_POINTS = 602, B_EV_PT_EDIT = 603,
    B_PT_DEL_SEL = 604,
    B_PT_ADD = 610, B_PT_DEL0 = 620, B_PT_POLY = 640, B_PT_LINE = 641
};

// 输入框逻辑 ID（1..999 主界面，1000+ 为模态框字段）
enum BoxId {
    BX_NONE = 0,
    BX_FRAME = 1, BX_X, BX_LEN, BX_SPEED, BX_FRAME_TOP,
    BX_N_START, BX_N_END, BX_N_X, BX_N_SIZE, BX_N_ALPHA, BX_N_YOFF, BX_N_SPEED,
    BX_E_START, BX_E_END, BX_E_S, BX_E_E, BX_E_EASING,
    BX_FIELD0 = 1000,
    BX_FIELD_MAX = 1400
};

// 音符剪贴板项（相对第一枚音符的毫秒偏移）
struct ClipNote {
    int type, above, isFake;
    int offMs, lenMs;
    double x, yOff, alpha, size, speed, visibleTime;
    ClipNote() : type(1), above(1), isFake(0), offMs(0), lenMs(0), x(0), yOff(0), alpha(255), size(1), speed(1), visibleTime(999999) {}
};

struct UndoEntry {
    Chart chart;
    unsigned long long fpA, fpB;   // v16：该状态的内容指纹，撤销/重做时 O(1) 恢复
    std::wstring label;            // 这次操作的名字（例如“添加音符”“移动音符”），撤销/重做时显示
    // v19：如果这次是“改音频响度”，记录该状态下这段 PCM 的样本与本状态音频指纹，撤销/重做时按段还原
    bool hasAudio;
    size_t aStart, aEnd;
    std::vector<int16_t> aSamples;
    unsigned long long audioFpA, audioFpB;
    UndoEntry() : fpA(0), fpB(0), hasAudio(false), aStart(0), aEnd(0), audioFpA(0), audioFpB(0) {}
};

struct PtSnapshot {
    std::vector<CurvePoint> pts;
    int interp;
    int sel;
    PtSnapshot() : interp(1), sel(-1) {}
};

#define WM_APP_KEYFRAME_DONE (WM_APP + 42)
#define WM_APP_AAR_KF_REQUEST (WM_APP + 43)   // AAr 请求 PEr 统一分析关键帧并回推（wParam=1 时 lParam=KfAnalyzeRequest*）
#define WM_APP_AAR_KF_DIRTY (WM_APP + 45)     // AAr 通知 PEr：音频已修改，共享关键帧需要重新分析

// ---- 关键帧后台分析缓存（v12 模型，按帧频谱哈希做差异增量） ----
struct KeyFrameCache {
    bool valid;                     // 当前显示的关键帧与当前音频长度匹配（可作为显示/列表缓存）
    int T;                          // 1ms 帧数
    unsigned long long fpA, fpB;    // 上次 PEr 分析对应的音频 PCM 指纹
    std::vector<unsigned long long> hash;   // T，上次分析时每帧 256 频带的频谱哈希
    std::vector<float> prob;                // T，上次分析时每帧关键帧概率
    std::vector<uint8_t> q;                 // T*256，上次分析时每帧频带量化值（增量更新复用，避免整曲重算 FFT）
    std::vector<unsigned long long> pcmHash;// T，上次分析时每个 1ms PCM 帧的内容哈希
    std::vector<KeyFrameInfo> events;
    KeyFrameCache() : valid(false), T(0), fpA(0), fpB(0) {}
    void Clear() {
        valid = false; T = 0; fpA = fpB = 0;
        hash.clear(); prob.clear(); q.clear(); pcmHash.clear(); events.clear();
    }
};

struct KeyFrameJob {
    HANDLE thread;
    volatile LONG progress;         // 0..1000
    volatile LONG cancel;
    volatile LONG done;             // 0 运行中 / 1 成功 / -1 失败 / -2 取消
    bool fromAar;                   // true = 用 AAr 当前 PCM + AAr 上次频谱基准分析
    bool noChange;                  // 频谱未变化，直接复用上次概率
    int T;
    std::vector<int16_t> pcm;       // 线程使用的 PCM 快照
    int sampleRate, channels, frameCount;
    std::vector<unsigned long long> prevHash;   // 上次分析频谱哈希（baseN 个）
    std::vector<float> prevProb;                // 上次分析概率（baseN 个）
    std::vector<uint8_t> prevQ;                 // baseN*256，上次分析的频谱频带缓存
    std::vector<unsigned long long> prevPcmHash;// baseN，上次分析的每 1ms PCM 内容哈希
    std::vector<unsigned long long> newHash;    // 本次频谱哈希（T 个）
    std::vector<unsigned long long> newPcmHash; // 本次每 1ms PCM 内容哈希（T 个）
    std::vector<uint8_t> newQ;                  // T*256，本次最新频带缓存
    std::vector<float> probs;                   // T，本次最终每帧概率
    std::vector<KeyFrameInfo> events;
    HWND notifyWnd;
    unsigned long long audioFpA, audioFpB;      // PEr 源使用；AAr 源仅作记录
    KeyFrameJob() : thread(nullptr), progress(0), cancel(0), done(0), fromAar(false), noChange(false),
                    T(0), sampleRate(0), channels(0), frameCount(0), notifyWnd(nullptr), audioFpA(0), audioFpB(0) {}
};

struct App {
    HWND hwnd;
    int W, H;

    // ---- 谱面 ----
    Chart chart;
    Compiled cc;
    unsigned chartRev, ccRev;
    std::vector<UndoEntry> undoStack, redoStack;
    bool dirty;
    bool busy;                 // 打开谱面等同步耗时操作的加载遮罩
    std::wstring busyText;
    unsigned long long fpA, fpB;          // v16：当前谱面内容指纹（双 64 位，增量维护，每次编辑 O(k)）
    unsigned long long baseFpA, baseFpB;  // v16：上次打开/保存时的基准指纹；dirty = (fp != baseFp)，比较 O(1)
    // v19：音频 PCM 双 64 位指纹（增量维护 O(k)）：当前 / 已保存基准 / 源文件（判断是否改过响度，决定导出 WAV）
    unsigned long long audioFpA, audioFpB;
    unsigned long long baseAudioFpA, baseAudioFpB;
    unsigned long long srcAudioFpA, srcAudioFpB;
    std::wstring filePath, fileName;
    int lastAddType;                      // 最近一次添加/使用的音符类型（Ctrl+左键快速添加用）

    // ---- 音频 / 播放 ----
    AudioDoc doc;
    Loader loader;
    bool loading;
    float loadProgress;
    Player player;
    HitSoundPlayer hitSnd;
    bool playing;
    double playSpeed;
    double hitVolume;                     // 预览打击音效音量倍率（0.0=静音，1.0=100%）
    double fitTolPct;                     // 导出时自定义曲线拟合误差上限（百分比，默认 0.5%）
    bool follow;
    double playTime;
    double lastHitAudio;
    double effectsSince;      // 只绘制谱面时间 >= 此值之后产生的命中特效（播放起点/seek 时重置）
    unsigned long long silentStartTick;  // 未导入音频时的静音预览时钟起点
    double silentStartPos;
    // ---- 关键帧（采音帧）列表 / 时间轴标记：调出或开启显示时才统一分析 ----
    HWND keyWnd, keyList;
    std::vector<KeyFrameInfo> keyFrames;
    bool showKeyFrames;           // 顶栏“显示关键帧”勾选框：在时间轴上用细框线包裹关键帧
    KeyFrameCache kfCache;        // 关键帧缓存（显示/列表共用；音频不变时直接复用）
    KeyFrameJob kfJob;            // 后台分析线程
    bool kfBusy;                  // 正在后台分析/更新关键帧（绘制加载提示）
    float kfProgress;             // 0..1
    bool kfWantedList;            // 用户请求打开关键帧列表，分析完成后自动弹出
    int kfDirtyF0, kfDirtyF1;     // 音频响度改动累积的帧范围（-1 = 无），用于只重算受影响帧
    bool kfSharedDirty;           // PEr/AAr 共享关键帧结果已过期（有声频修改、尚未重新分析）
    bool kfPErAudioDirty;         // 最近一次修改来自 PEr 侧音频（决定 AAr 请求分析时以哪边 PCM 为准）

    // ---- 光标 / 视图 ----
    int frame;
    double viewStart;
    double pxPerSec;
    bool snapOn;

    // ---- 选中 ----
    int selKind;                 // 0 无 / 1 音符（可多选）/ 2 事件
    int selLine, selLayer, selTrack, selEvIdx, selNoteIdx;
    std::vector<int> selNotes;   // 当前线上多选的音符下标
    std::vector<ClipNote> noteClip;

    // ---- 输入框 ----
    int activeBox;               // 0 = 没有输入框在编辑
    std::vector<EditBox> boxEd;  // 以 BX_* 为下标（大小 BX_FIELD_MAX）
    std::vector<BoxHit> boxHits; // 本轮布局的可点输入框
    int dragFieldIdx;            // 模态框拖选文字的字段下标（-1 无）
    std::wstring quickXText, quickLenText, frameText, speedText;

    // ---- 模态框 ----
    int modal;
    std::wstring modalTitle;
    std::vector<Field> fields;
    std::vector<Btn> mbtns;
    int focusField, caret;
    int noteTypeSel, aboveSel, evTrackSel;
    int modalLineIdx;
    int modalInt;
    bool editingNote, editingEv;
    Note editingNoteTmp;
    Ev editingEvTmp;              // 事件对话框草稿（添加/编辑、切换曲线方式、进入点曲线窗口都围绕它）
    std::vector<CurvePoint> ptEdit;   // 点描述曲线窗口的中间点草稿（x,y 为 0~1）
    int ptInterp;                 // 0 多项式 / 1 折线（默认折线）
    int ptSel;                    // 点曲线窗口：当前选中的中间点下标，-1 = 无
    bool ptAddMode;               // 点曲线窗口：“添加点”按钮是否处于开启状态
    bool ptCtrlHold;              // 点曲线窗口：Ctrl+左键进入的连续加点状态（松开 Ctrl 自动退出）
    bool ptDrag;                  // 是否正在拖拽中间点
    bool ptDragChanged;           // 本次拖拽是否真的移动过点（决定是否写入撤销历史）
    PtSnapshot ptDragSnap;        // 拖拽开始前的点曲线快照
    std::vector<PtSnapshot> ptUndo, ptRedo;   // 点曲线窗口内部的撤销 / 重做栈
    int ptDragIdx;                // 正在拖拽的中间点下标
    double ptDragOffX, ptDragOffY; // 抓取偏移（归一化坐标）
    RECT rcPtPrev;                // 点曲线窗口的正方形预览区（可鼠标选点 / 拖点 / 加点）
    double evPrevYMin;            // 事件对话框曲线预览：纵轴视图下界（1.0 = 100%，滚轮上下平移）
    double ptPrevYMin;            // 点曲线窗口预览：纵轴视图下界（1.0 = 100%，滚轮上下平移）
    int evReturnEdit;             // 从点曲线窗口返回时是否编辑已有事件（0 添加 / 1 编辑）
    std::vector<BpmEntry> bpmEdit;
    // v18：谱面信息对话框中的“封面 illustration / 游玩背景 background”暂存（取消对话框时丢弃）
    std::wstring metaCoverPath, metaCoverName, metaBgPath, metaBgName;
    RECT rcMetaCoverLabel, rcMetaCoverText, rcMetaBgLabel, rcMetaBgText;
    RECT rcLoudHint;                       // v19：响度对话框底部说明文字区域

    // ---- v14：帮助窗口折行 + 纵向滚动条；事件对话框右侧的变化曲线实时预览 ----
    std::vector<std::wstring> helpLines;   // 折行后的帮助文字（LayoutModal 计算）
    std::vector<char> helpHead;            // 对应行是否【小标题】（粗体高亮）
    int helpLineH;                         // 每行高度（px）
    int helpScroll;                        // 当前纵向滚动量（px）
    int helpMaxScroll;                     // 最大滚动量（px）
    RECT rcHelpView, rcHelpTrack, rcHelpThumb;
    bool dragHelpScroll;                   // 正在拖帮助窗口滚动条滑块
    int dragHelpGrab, dragHelpTravel, dragHelpMax;
    RECT rcEvPrev;                         // 事件对话框的变化曲线实时预览区（其它模态框为空）

    // ---- 融合页面：0 = PhiraEditor 主页面，1 = 音频分析器模块（进程内 DLL 子窗口）----
    int workPage;
    HWND aarWnd;                 // audio_module.dll 创建的子窗口
    HMODULE aarMod;              // audio_module.dll
    void* aarCreate;             // aar_module_create 函数指针
    bool aarLaunchFailed;
    RECT rcPageToggle, rcPagePEr, rcPageAAr;

    // ---- 布局与按钮 ----
    std::vector<Btn> btns;
    RECT rcTop, rcTop2, rcLeft, rcRight, rcPreview, rcTimeline, rcStatus;
    RECT rcTlHead, rcTlPlot, rcTlRuler, rcTlNotes, rcTlKeys, rcTlRows[5], rcTlHScroll;
    RECT rcLineList, rcLeftBtns, rcModal, rcFrameTop, rcTop2Info;
    double lineListScroll;                 // 左侧判定线列表当前像素滚动位置（支持连续平滑滚动）
    double lineListScrollTarget;           // 滚轮/自动跟随的目标像素位置
    int lineListCurLine;                   // 上一次自动跟随到的当前判定线（避免手动滚动被拉回）
    RECT rcBoxFrameTop, rcBoxFrameRight, rcBoxX, rcBoxLen, rcBoxSpeed;
    RECT rcBoxNStart, rcBoxNEnd, rcBoxNX, rcBoxNSize, rcBoxNAlpha, rcBoxNYOff, rcBoxNSpeed;
    RECT rcBoxEStart, rcBoxEEnd, rcBoxES, rcBoxEE, rcBoxEEasing;
    int tlRowH;

    // ---- 悬停提示 ----
    POINT lastMouse;
    int hoverBtn;
    int pressBtn;
    ULONGLONG hoverSince;
    bool tipVisible;
    RECT tipRect;
    int kfTipFrame;              // 鼠标悬停在时间轴关键帧上时对应的帧（-1=无）

    // ---- 鼠标拖动 ----
    int dragMode;                // 0 无 / 1 定位(scrub) / 2 中键平移 / 3 拖音符 / 4 拖Hold尾 / 5 框选
                                 // 6 拖事件 / 7 拖事件起点 / 8 拖事件终点 / 9 预览拖X / 10 拖滚动条 / 11 框内拖选
    POINT dragStart;
    int dragMoved;
    bool dragPushedUndo;
    double dragViewStart0;
    int dragStartFrame;
    std::vector<int> dragNoteIdx;
    std::vector<double> dragOrigStart, dragOrigEnd;
    double dragOrigVal, dragOrigVal2;
    int dragEvIdx;
    std::vector<double> dragEvS, dragEvE;
    bool dragBoxSel;
    RECT boxSelRect;

    // ---- 预览 / 时间轴 交互缓存 ----
    double previewScale;
    int ivX, ivY, ivW, ivH;

    // ---- 提示条 ----
    std::wstring notice;
    ULONGLONG noticeUntil;

    // ---- 文件对话框记忆 ----
    std::wstring lastDir;
    int bpmDelPending;
    App();
};

extern App g;
extern bool g_litePaint;   // 播放定时刷新：只重绘变化区域，静态面板沿用后台缓冲

// ---------------- app.cpp
void AppInit(HWND hwnd);
void AppDestroy();
void Refresh();
void Notice(const std::wstring& s, ULONGLONG ms = 3000);
void UpdateTitle();
void PushUndo(const std::wstring& label = L"编辑");
void SyncDirtyFromFp();     // v16：dirty = (当前指纹 != 基准指纹)，O(1)
void SetFpBaseline();       // v16：把当前指纹记为“未改动”基准（打开/保存后调用）
void Undo();
void Redo();
void MarkChartChanged();
void EnsureCompiled();

double AudioSecOfFrame(int f);
int    FrameOfAudioSec(double s);
double ChartSecOfAudio(double a);
double AudioOfChartSec(double s);
double BeatOfFrame(int f);
int    FrameOfBeat(double b);
double AudioDuration();
double PreviewEndAudio();
double TotalDuration();
int    MaxFrame();
void   SetFrame(int f, bool ensureVisible);
void   SyncFrameText();
int    SnapFrame(int f, bool quarter);

void ClearSel();
void SelectNote(int idx, bool add = false);
void SelectEvent(int track, int idx);
bool IsNoteSel(int idx);
void DeleteSelection();
void CopySelection();
void CutSelection();
void PasteClipboard();
void DuplicateSelection();
int  SelNoteCount();
int  MinSelNoteFrame();

// 输入框
BoxHit* FindBoxHitById(int id);
std::wstring BoxGetText(int id);
bool BoxEnabled(int id);
int  BoxModeOf(int id, bool* allowMinus);
double BoxStepOf(int id);
void BoxRangeOf(int id, double* lo, double* hi);
bool BoxApplyText(int id, const std::wstring& text);
void BeginBoxEdit(int id, int clickX, bool selectAll);
void CommitBox();
void CancelBox();
void StepBox(int id, int dir);
void FocusNextBox(int id, int dir);   // 输入框内 Tab：提交并跳到下一个可编辑输入框
bool BoxArrowClick(int id, int dir);

void TogglePlay();
void StopPlayback();
void SeekFrame(int f, bool keepPlaying);
void SetPlaySpeed(double s);
void ZoomAt(double newPxPerSec, int anchorX);
void FitView();
void InitViewOnOpen();

// 命令
void CmdNewChart();
void CmdOpenFile();
void CmdImportAudio();
void CmdSave();                // Ctrl+S：保存当前（未创建则创建并保存）
void CmdSaveAs();              // “另存为…”按钮：另存为 .pez / .zip / .json（不改当前打开文件）
void CmdOpenHitVolumeDialog(); // 顶栏“打击音量”：调整预览打击音效音量
void CmdOpenFitDialog();       // 顶栏“拟合精度”：调整导出曲线拆段误差上限
bool ConfirmDiscardOrSave();   // v17：当前谱面有未保存修改时询问 保存/不保存/取消；返回 false = 取消后续操作
void CmdAddLine();
void CmdDuplicateLine();
void CmdDeleteLine();
void CmdCopyNotes();
void CmdSwitchLine(int delta);
void CmdAddLayer();
void CmdRemoveLayer();
void CmdQuickAddNote(int type);
void CmdOpenNoteDialog(bool edit);
void CmdOpenEventDialog(bool edit, int track);
void CmdOpenLineDialog();
void CmdOpenMetaDialog();
void CmdOpenLoudDialog();
void CmdOpenBpmDialog();
void CmdOpenHelp();
void CmdOpenKeyFrames();
void CmdOpenNoiseDialog();
void CloseNoiseWindow();
void CloseKeyFrameWindow();
void EnsureKeyFrames();       // 确保当前音频的关键帧已分析/后台分析中（缓存命中则直接复用）
void CmdAnalyzeKeyFrames();   // 顶栏“分析关键帧”：只重新分析频谱相对上次分析有变化的帧
void OnAarKeyFrameAnalyzeRequest(const KfAnalyzeRequest* req);  // AAr 请求用统一后台线程分析 AAr 侧 PCM
bool KeyFramesNeedAnalysis(); // “分析关键帧”按钮是否显示 *
void ToggleShowKeyFrames();   // 顶栏“显示关键帧”勾选框
void OnKeyFrameJobDone();     // 后台关键帧分析线程完成回调（WM_APP_KEYFRAME_DONE）
void OnAudioPcmRangeChanged(int f0, int f1);  // 音频 PCM 帧范围改动后更新关键帧缓存（只重算受影响窗口）
void StopKeyFrameJob();       // 取消并等待后台关键帧线程结束
void CmdSetNoteType(int type);
void CmdToggleAbove();
void CmdToggleFake();

// 模态框
void OpenModal(int kind, const std::wstring& title);
void BuildModalFields();
void AddField(const std::wstring& label, const std::wstring& text, int mode, bool allowMinus);
void ModalSubmit();
void ModalCancel();
void ModalDelete();
void ModalClickBtn(int id);
void ModalTabField(int delta);
void UpdateEvFieldVisibility();       // 事件对话框：按曲线方式/缓动值显示或隐藏贝塞尔、表达式行
void OpenEventDialogFromDraft();       // 用 g.editingEvTmp 重新打开事件对话框（点曲线窗口返回时用）
bool ParseBezierPacked(const std::wstring& s, float out[4]);   // 解析 “x1, y1, x2, y2”
void CurvePlotRectFor(const RECT& rc, RECT* out);              // 变化曲线预览：在 rc 内取正方形绘图区
void SyncPtFieldsToDraft();                                    // 点曲线窗口：把右侧选中点 X/Y 输入框同步回 g.ptEdit

// 输入
void OnKeyDown(WPARAM vk, bool shift, bool ctrl);
void OnKeyUp(WPARAM vk);
void OnChar(wchar_t ch);
void OnLButtonDown(POINT pt);
void OnLButtonUp(POINT pt);
void OnLButtonDblClk(POINT pt);
void OnRButtonDown(POINT pt);
void OnMouseMove(POINT pt, bool capture);
void OnMouseWheel(int delta, POINT pt, bool ctrl);
void OnMiddleDown(POINT pt);
void OnMiddleUp(POINT pt);
void OnMouseMoveDispatch(POINT pt);
void OnTimer();
void OnLoadDone();
void OnDropFiles(HDROP h);
void OpenAnyPath(const std::wstring& path, bool createIfAudio = true);
bool LoadChartFromJsonText(const std::string& utf8, const std::wstring& srcName);
std::string JsonTextOfChart();

// 工具
std::wstring FormatFrameInfo(int f);
std::wstring FmtNum(double v);
double ParseD(const std::wstring& s, double def);
bool   IsIntText(const std::wstring& s);

// ui.cpp 提供
int  HitTestBtn(int x, int y);
void RebuildBoxHits();
int  UiCursorPosInBox(int id, int clickX);
double TimeOfX(int x);
double XOfTime(double t);
int  FrameOfPlotX(int x);
void ClampView();
void EnsureFrameVisible();
void FollowFrameAnchor();
void LayoutAll();
void LayoutModal();
void PaintAll(HDC dc);
void PaintPageSwitch(HDC dc);
void SwitchWorkPage(int page);
void EnsureAarEmbedded();
void CloseAarEmbedded();
void InitGdi();
void ShutdownGdi();
bool HitPreviewNote(POINT pt, int* lineIdx, int* noteIdx);
bool HitTimelineNote(POINT pt, int* idx, bool* onTail);
bool HitTimelineEvent(POINT pt, int* track, int* idx, int* part);
void PreviewScreenPos(double wx, double wy, int* sx, int* sy);
RECT PreviewInnerRect();
RECT ScrollThumbRect();
double MaxScrollStart();     // 可滚动上限（秒）= 总时长 − 可见时长

#endif // PHIRA_APP_H
