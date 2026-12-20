// ============================================================================
//  beat.h — 基于起音强度（响度突增）的 BPM 自动估计与拍线相位估计
//  输入为 1 ms 固定帧的 FrameInfo 数组（kFrameSec = 0.001）。
// ============================================================================
#ifndef PHIRA_BEAT_H
#define PHIRA_BEAT_H

#include "common.h"

struct FrameInfo {
    float db;        // RMS dBFS
    float domFreq;   // 主导频率 Hz（0 = 无清晰分量）
    float domDb;     // 主导分量强度 dBFS
    float rms;       // 线性 RMS
    float peakDb;    // 峰值 dBFS
    float rise;      // 相对上一帧的 dB 增量（<0 记 0）
    u8 onset;        // 响度起音（上升 > 3 dB/ms 且 > -45 dBFS，间隔 ≥ 60 ms）
    u8 pitchOn;      // 音高起音（主导频率相对 40 ms 前跳变 ≥ 1 个半音）
    u8 pad[2];
};

struct BeatResult {
    double bpm;
    double t0;     // 拍线原点：t = t0 + k × 60/bpm（秒，t0 ∈ [0, 一拍时长)）
    double conf;   // 0..1 置信度
    bool ok;
    BeatResult() : bpm(0), t0(0), conf(0), ok(false) {}
};

// fr 为整曲逐帧数据（1 ms 一帧），n 为帧数
BeatResult DetectBeat(const FrameInfo* fr, int n);

#endif // PHIRA_BEAT_H