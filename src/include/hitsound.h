// ============================================================================
//  hitsound.h — 打击音效：读取材质包 click/drag/flick（wav 或 ogg，失败用内置合成音），
//               用 waveOut 多声部低延迟播放（与主播放器的 waveOut 流互不干扰）
// ============================================================================
#ifndef PHIRA_HITSOUND_H
#define PHIRA_HITSOUND_H

#include "common.h"

enum HitSoundKind { HS_CLICK = 0, HS_DRAG = 1, HS_FLICK = 2, HS_COUNT = 3 };

// 从材质包目录加载音效（click|drag|flick .wav/.ogg）；缺的用内置合成音。返回是否至少加载了 1 种。
bool HitSoundLoad(const std::wstring& skinDir);
void HitSoundShutdown();
bool HitSoundReady();
const wchar_t* HitSoundSourceName(int kind);   // sourceName[kind] 实际来源：文件名 / 合成

struct HitVoice;
class HitSoundPlayer {
public:
    HitSoundPlayer();
    ~HitSoundPlayer();
    void Play(int kind, float gain = 1.0f);
    void StopAll();
private:
    HitVoice* v;
    int nextVoice;
    bool triedOpen;
    bool ok;
};

#endif // PHIRA_HITSOUND_H