// ============================================================================
//  audio_doc.cpp — 后台加载线程实现（只做解码：音频 → 16 位 PCM + 时长）
//  不做逐帧分析、不做 BPM 检测：谱面编辑器只需要在预览谱面时播放这段音频。
// ============================================================================
#include "audio_doc.h"

static void DecodeProgressCb(void* user, int permille) {
    Loader* l = (Loader*)user;
    if (!l) return;
    InterlockedExchange(&l->progress, ClampI(permille, 0, 1000));
}

static DWORD WINAPI LoaderThread(LPVOID param) {
    Loader* l = (Loader*)param;
    AudioDoc* d = l->doc;

    InterlockedExchange(&l->progress, 0);
    wchar_t errBuf[AC_ERR_CAP];
    errBuf[0] = L'\0';
    AcAudio aud;
    memset(&aud, 0, sizeof(aud));
    if (!ac_decode(d->pathForLoad.c_str(), &aud, errBuf, AC_ERR_CAP, DecodeProgressCb, l)) {
        l->err = errBuf[0] ? std::wstring(errBuf) : std::wstring(L"解码失败（不支持的文件或已损坏）");
        InterlockedExchange(&l->done, -1);
        if (l->notifyWnd) PostMessageW(l->notifyWnd, WM_APP_LOAD_DONE, 0, 0);
        return 0;
    }
    if (l->abortFlag) { ac_free_audio(&aud); return 0; }
    if (aud.frameCount <= 0 || aud.sampleRate <= 0 || aud.channels <= 0 || !aud.pcm) {
        l->err = L"解码结果为空";
        ac_free_audio(&aud);
        InterlockedExchange(&l->done, -1);
        if (l->notifyWnd) PostMessageW(l->notifyWnd, WM_APP_LOAD_DONE, 0, 0);
        return 0;
    }
    d->audio = aud;
    d->hasAudio = true;
    d->fileName = FileNameOf(d->pathForLoad);

    InterlockedExchange(&l->progress, 1000);
    InterlockedExchange(&l->done, 1);
    if (l->notifyWnd) PostMessageW(l->notifyWnd, WM_APP_LOAD_DONE, 0, 0);
    return 0;
}

bool Loader::Start(HWND notify, const std::wstring& path, AudioDoc* d) {
    Join();
    notifyWnd = notify;
    doc = d;
    d->pathForLoad = path;
    err.clear();
    InterlockedExchange(&progress, 0);
    InterlockedExchange(&abortFlag, 0);
    InterlockedExchange(&done, 0);
    thread = CreateThread(nullptr, 0, LoaderThread, this, 0, nullptr);
    if (!thread) {
        err = L"无法创建加载线程";
        return false;
    }
    return true;
}

void Loader::Join() {
    if (!thread) return;
    InterlockedExchange(&abortFlag, 1);
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    thread = nullptr;
}