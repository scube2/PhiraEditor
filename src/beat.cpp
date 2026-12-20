// ============================================================================
//  beat.cpp — BPM / 拍线估计（1 ms 帧）
//   1) 起音强度 s[i] = clamp(db[i] - db[i-1], 0, 12)
//   2) 自相关 r[k]（lag = lag×1ms），lag ∈ [250,1050] 帧（≈ 57~240 BPM）：
//        score(lag) = r[lag] + 0.5·r[2·lag] + 0.25·r[3·lag]
//      乘以 125 BPM 为中心的温和先验
//   3) 最佳 lag 抛物线插值 → 亚帧精度 BPM（取整 0.01）
//   4) 相位：把强起音按拍周期折叠成加权直方图（高斯核 σ≈13ms），峰值处为 t0
// ============================================================================
#include "beat.h"
#include "chart.h"

BeatResult DetectBeat(const FrameInfo* fr, int n) {
    BeatResult res;
    if (!fr || n < 4000) return res;
    const double fs = kFrameSec;                 // 每帧秒数 = 0.001
    const int fps = (int)floor(1.0 / fs + 0.5);  // 每秒帧数 = 1000

    std::vector<float> s((size_t)n, 0.0f);
    double energy = 0;
    for (int i = 1; i < n; i++) {
        float d = fr[i].db - fr[i - 1].db;
        s[i] = d > 0 ? d : 0.0f;
        if (s[i] > 12.0f) s[i] = 12.0f;
        energy += (double)s[i] * s[i];
    }
    if (energy <= 1e-6) return res;

    // 只用前 90 秒
    int useN = std::min(n, 90 * fps);
    int lagMin = (int)floor(0.25 * fps + 0.5);     // 240 BPM
    int lagMax = (int)floor(1.05 * fps + 0.5);     // 57 BPM
    if (lagMin < 2) lagMin = 2;
    if (lagMax >= useN / 3) lagMax = std::max(lagMin + 1, useN / 3);
    const int K = lagMax * 3;
    std::vector<double> r((size_t)K + 1, 0.0);
    for (int k = 0; k <= K; k++) {
        double acc = 0;
        int cnt = useN - k;
        if (cnt <= 0) break;
        for (int i = 0; i < cnt; i++) acc += (double)s[(size_t)i] * (double)s[(size_t)(i + k)];
        r[(size_t)k] = acc / (double)cnt;
    }

    double bestScore = -1;
    int bestLag = 0;
    double sumScore = 0;
    int cntScore = 0;
    std::vector<double> raw((size_t)lagMax + 1, 0.0);
    for (int lag = lagMin; lag <= lagMax; lag++) {
        double sc = r[(size_t)lag];
        if (2 * lag <= K) sc += 0.5 * r[(size_t)(2 * lag)];
        if (3 * lag <= K) sc += 0.25 * r[(size_t)(3 * lag)];
        double bpm = 60.0 / (fs * (double)lag);
        double lg = log(bpm / 125.0) / log(2.0);
        double prior = exp(-0.5 * (lg / 0.85) * (lg / 0.85));
        sc *= (0.35 + 0.65 * prior);
        raw[(size_t)lag] = sc;
        sumScore += sc;
        cntScore++;
        if (sc > bestScore) { bestScore = sc; bestLag = lag; }
    }
    if (bestLag == 0 || bestScore <= 0) return res;

    double frac = 0.0;
    if (bestLag > lagMin && bestLag < lagMax) {
        double a = log(raw[(size_t)(bestLag - 1)] + 1e-12);
        double b = log(raw[(size_t)bestLag] + 1e-12);
        double c = log(raw[(size_t)(bestLag + 1)] + 1e-12);
        double den = (a - 2 * b + c);
        if (fabs(den) > 1e-12) {
            frac = 0.5 * (a - c) / den;
            if (frac > 0.5) frac = 0.5;
            if (frac < -0.5) frac = -0.5;
        }
    }
    double lagStar = (double)bestLag + frac;
    double bpm = 60.0 / (fs * lagStar);
    bpm = floor(bpm * 100.0 + 0.5) / 100.0;
    if (bpm < 30.0) bpm = 30.0;
    if (bpm > 300.0) bpm = 300.0;

    double mean = cntScore > 0 ? sumScore / (double)cntScore : 1.0;
    double conf = (mean > 1e-12) ? (bestScore / mean - 1.0) / 1.8 : 0.0;
    conf = ClampD(conf, 0.0, 1.0);

    // ---- 相位 ----
    double periodF = 60.0 / bpm / fs;          // 一拍的帧数
    struct Peak { double f; double w; };
    std::vector<Peak> peaks;
    for (int i = 1; i < n; i++) {
        if (s[(size_t)i] < 1.2f) continue;
        if (s[(size_t)i] < s[(size_t)(i - 1)]) continue;
        if (i + 1 < n && s[(size_t)i] < s[(size_t)(i + 1)]) continue;
        Peak pk;
        pk.f = (double)i;
        pk.w = s[(size_t)i] * (fr[i].onset ? 1.5 : 1.0);
        peaks.push_back(pk);
        if (peaks.size() > 20000) break;
    }
    if (peaks.empty()) {
        res.bpm = bpm; res.t0 = 0.0; res.conf = conf * 0.5; res.ok = true;
        return res;
    }
    // 每隔 0.25 帧（0.25 ms）试探一个相位
    int steps = (int)ceil(periodF / 0.25);
    if (steps < 4) steps = 4;
    double sigmaF = 0.013 / fs;                 // 13 ms
    double inv2s2 = 1.0 / (2.0 * sigmaF * sigmaF);
    double bestPhaseScore = -1, bestPhaseF = 0;
    for (int st = 0; st < steps; st++) {
        double p = periodF * (double)st / (double)steps;
        double acc = 0;
        for (size_t k = 0; k < peaks.size(); k++) {
            double diff = peaks[k].f - p;
            double m = diff - floor(diff / periodF + 0.5) * periodF;
            acc += peaks[k].w * exp(-m * m * inv2s2);
        }
        if (acc > bestPhaseScore) { bestPhaseScore = acc; bestPhaseF = p; }
    }
    double t0 = bestPhaseF * fs;
    double periodSec = 60.0 / bpm;
    while (t0 >= periodSec) t0 -= periodSec;
    while (t0 < 0) t0 += periodSec;

    res.bpm = bpm;
    res.t0 = t0;
    res.conf = conf;
    res.ok = true;
    return res;
}