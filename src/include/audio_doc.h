// ============================================================================
//  audio_doc.h — 音频文档 + 后台加载线程（只解码，供预览播放用；不做逐帧分析）
//  解码调用 audio_core.dll 的 ac_decode()（与 mp3_analyzer.exe 同一套解码核心）。
//  谱面编辑器不分析音频、不呈现波形：加载完只保留 PCM 与时长。
// ============================================================================
#ifndef PHIRA_AUDIO_DOC_H
#define PHIRA_AUDIO_DOC_H

#include "common.h"
#include "audio_core.h"
#include "chart.h"

#define WM_APP_LOAD_DONE (WM_APP + 41)

struct AudioDoc {
    std::wstring fileName;       // 展示用文件名
    std::wstring pathForLoad;    // 交给 ac_decode 的实际路径（可能为临时文件）
    AcAudio audio;               // audio_core 分配的交错 16 位 PCM（ac_free_audio 释放）
    bool hasAudio;

    AudioDoc() : hasAudio(false) { memset(&audio, 0, sizeof(audio)); }

    double duration() const {
        if (!hasAudio || audio.sampleRate <= 0) return 0.0;
        return (double)audio.frameCount / (double)audio.sampleRate;
    }
};

struct Loader {
    HANDLE thread;
    volatile LONG progress;     // 0..1000
    volatile LONG done;         // 0 运行中 / 1 成功 / -1 失败
    volatile LONG abortFlag;
    HWND notifyWnd;
    std::wstring err;           // 失败原因
    AudioDoc* doc;

    Loader() : thread(nullptr), progress(0), done(0), abortFlag(0), notifyWnd(nullptr), doc(nullptr) {}

    bool Start(HWND notify, const std::wstring& path, AudioDoc* d);
    void Join();                // 等线程退出并关闭句柄（若仍在运行会先置 abort）
    bool Running() const { return thread != nullptr && done == 0; }
};

#endif // PHIRA_AUDIO_DOC_H