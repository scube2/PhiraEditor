// ============================================================================
//  keyframes.h — 关键帧（采音帧）检测接口
//  真正的检测引擎在闭源模块 keyframe_core.dll 中（需与 exe 放在同一目录）；
//  这里只做动态加载与 C ABI 转接，方便单独替换 DLL 更新识别算法。
//
//  接口约定：
//    kf_detect(pcm, frameCount, sampleRate, channels,
//              outFrame, outTime, outDb, outJump, maxOut) -> 结果数量
//    pcm 为 int16 交错数据；frameCount 为每个声道的采样帧数（与音频文档一致）；
//    输出帧号为 1ms 固定帧（0 起），timeSec = frame / 1000.0。
// ============================================================================
#ifndef AAR_KEYFRAMES_H
#define AAR_KEYFRAMES_H

#include <stdint.h>
#include <vector>
#include <windows.h>

struct KeyFrameInfo {
    int frame;          // 0 起的帧号（1 帧 = 1 ms）
    double timeSec;     // frame / 1000
    float db;           // 该处短时响度（dBFS）
    float jumpDb;       // 相对前 15ms 的短时能量跃升（dB，>= 0）
    KeyFrameInfo() : frame(0), timeSec(0.0), db(-120.0f), jumpDb(0.0f) {}
};

typedef int (__cdecl *KFDetectFn)(const int16_t*, int, int, int,
                                  int*, double*, float*, float*, int);

// 动态加载 exe 同目录下的 keyframe_core.dll（只尝试一次）
inline KFDetectFn LoadKeyFrameDetector() {
    static int state = 0;            // 0 = 未尝试，1 = 已尝试
    static KFDetectFn fn = nullptr;
    if (state != 0) return fn;
    state = 1;
    wchar_t path[MAX_PATH];
    DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        wchar_t* slash = wcsrchr(path, L'\\');
        if (slash) {
            slash[1] = 0;
            const wchar_t* dllName = L"keyframe_core.dll";
            size_t cur = wcslen(path);
            size_t add = wcslen(dllName);
            if (cur + add + 1 < MAX_PATH) {
                wcscat(path, dllName);
                HMODULE h = LoadLibraryW(path);
                if (h) fn = (KFDetectFn)GetProcAddress(h, "kf_detect");
            }
        }
    }
    if (!fn) {
        HMODULE h = LoadLibraryW(L"keyframe_core.dll");
        if (h) fn = (KFDetectFn)GetProcAddress(h, "kf_detect");
    }
    return fn;
}

// 返回空数组表示没有音频 / DLL 未加载 / 分析失败
inline std::vector<KeyFrameInfo> DetectKeyFrames(const int16_t* pcm, int frameCount,
                                                 int sampleRate, int channels) {
    std::vector<KeyFrameInfo> out;
    KFDetectFn fn = LoadKeyFrameDetector();
    if (!fn || !pcm || frameCount <= 0 || sampleRate <= 0 || channels <= 0) return out;
    const int kMax = 30000;
    static std::vector<int> vFrame;
    static std::vector<double> vTime;
    static std::vector<float> vDb, vJump;
    vFrame.assign(kMax, 0);
    vTime.assign(kMax, 0.0);
    vDb.assign(kMax, 0.0f);
    vJump.assign(kMax, 0.0f);
    int n = fn(pcm, frameCount, sampleRate, channels,
               &vFrame[0], &vTime[0], &vDb[0], &vJump[0], kMax);
    if (n <= 0) return out;
    if (n > kMax) n = kMax;
    out.reserve((size_t)n);
    for (int i = 0; i < n; i++) {
        KeyFrameInfo k;
        k.frame = vFrame[(size_t)i];
        k.timeSec = vTime[(size_t)i];
        k.db = vDb[(size_t)i];
        k.jumpDb = vJump[(size_t)i];
        out.push_back(k);
    }
    return out;
}


// ---- v6 增量接口：对任意窗口起点列表求 512 帧概率（后台线程调用） ----
// kf_windows(pcm, frameCount, sampleRate, channels, winStarts, nWin, outProbs, cb, user, cancel)
//   outProbs: nWin * 512 个 float（已 sigmoid 的概率）
//   cb(done, total, user): 进度回调，done/total 约 0..1000
//   cancel: 指向 volatile LONG，置非 0 时尽快返回 -2
typedef void (__cdecl *KFProgressCb)(int done, int total, void* user);
typedef int (__cdecl *KFWindowsFn)(const int16_t*, int, int, int, const int*, int, float*,
                                   KFProgressCb, void*, volatile LONG*);

inline KFWindowsFn LoadKeyFrameWindows() {
    static int state = 0;
    static KFWindowsFn fn = nullptr;
    if (state != 0) return fn;
    state = 1;
    wchar_t path[MAX_PATH];
    DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        wchar_t* slash = wcsrchr(path, L'\\');
        if (slash) {
            slash[1] = 0;
            const wchar_t* dllName = L"keyframe_core.dll";
            size_t cur = wcslen(path);
            size_t add = wcslen(dllName);
            if (cur + add + 1 < MAX_PATH) {
                wcscat(path, dllName);
                HMODULE h = LoadLibraryW(path);
                if (h) fn = (KFWindowsFn)GetProcAddress(h, "kf_windows");
            }
        }
    }
    if (!fn) {
        HMODULE h = LoadLibraryW(L"keyframe_core.dll");
        if (h) fn = (KFWindowsFn)GetProcAddress(h, "kf_windows");
    }
    return fn;
}

// ---- 基于频谱差异的增量分析接口 ----
// kf_bands: 计算 [t0,t1) 每帧 256 个频带量化值 q（每帧 256 字节，0..240）
typedef int (__cdecl *KfBandsFn)(const int16_t*, int, int, int, int, int, uint8_t*,
                                 KFProgressCb, void*, volatile LONG*);
// kf_probs_mask: 对已有 q 只重算 mask[t]!=0 的目标帧概率，其余 outProbs 保持不变
typedef int (__cdecl *KfProbsMaskFn)(const uint8_t*, int, const uint8_t*, float*,
                                     KFProgressCb, void*, volatile LONG*);

inline KfBandsFn LoadKeyFrameBands() {
    static int state = 0;
    static KfBandsFn fn = nullptr;
    if (state != 0) return fn;
    state = 1;
    wchar_t path[MAX_PATH];
    DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        wchar_t* slash = wcsrchr(path, L'\\');
        if (slash) {
            slash[1] = 0;
            const wchar_t* dllName = L"keyframe_core.dll";
            size_t cur = wcslen(path), add = wcslen(dllName);
            if (cur + add + 1 < MAX_PATH) {
                wcscat(path, dllName);
                HMODULE h = LoadLibraryW(path);
                if (h) fn = (KfBandsFn)GetProcAddress(h, "kf_bands");
            }
        }
    }
    if (!fn) {
        HMODULE h = LoadLibraryW(L"keyframe_core.dll");
        if (h) fn = (KfBandsFn)GetProcAddress(h, "kf_bands");
    }
    return fn;
}

inline KfProbsMaskFn LoadKeyFrameProbsMask() {
    static int state = 0;
    static KfProbsMaskFn fn = nullptr;
    if (state != 0) return fn;
    state = 1;
    wchar_t path[MAX_PATH];
    DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        wchar_t* slash = wcsrchr(path, L'\\');
        if (slash) {
            slash[1] = 0;
            const wchar_t* dllName = L"keyframe_core.dll";
            size_t cur = wcslen(path), add = wcslen(dllName);
            if (cur + add + 1 < MAX_PATH) {
                wcscat(path, dllName);
                HMODULE h = LoadLibraryW(path);
                if (h) fn = (KfProbsMaskFn)GetProcAddress(h, "kf_probs_mask");
            }
        }
    }
    if (!fn) {
        HMODULE h = LoadLibraryW(L"keyframe_core.dll");
        if (h) fn = (KfProbsMaskFn)GetProcAddress(h, "kf_probs_mask");
    }
    return fn;
}

// 每帧 256 频带频谱的行哈希（PEr 与 AAr 必须用同一套算法比较“上次分析时”的频谱）
inline uint64_t KfHashRow(const uint8_t* row, int n) {
    if (!row || n <= 0) return 0;
    uint64_t h = 1469598103934665603ULL;
    for (int i = 0; i < n; i++) {
        h ^= (uint64_t)row[i];
        h *= 1099511628211ULL;
    }
    h ^= (uint64_t)n;
    h *= 1099511628211ULL;
    return h;
}

// AAr -> PEr 的关键帧分析请求（同步 SendMessage 期间有效，PEr 会立即拷贝快照）
struct KfAnalyzeRequest {
    const int16_t* pcm;
    int frameCount;
    int sampleRate;
    int channels;
    int T;
    const unsigned long long* prevHash;
    int hashCount;
    const float* prevProb;
    int probCount;
    unsigned long long fpA;
    unsigned long long fpB;
};

#endif // AAR_KEYFRAMES_H