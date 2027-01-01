// ============================================================================
//  hitsound.cpp — 打击音效加载（WAV / OGG via audio_core / 内置合成）与多声部 waveOut
// ============================================================================
#include "hitsound.h"
#include "audio_core.h"
#include <deque>
#define STB_VORBIS_NO_STDIO
extern "C" {
#include "stb_vorbis.c"
}

static const int HS_RATE = 44100;
static const int HS_CH = 2;

struct HitBank {
    std::vector<int16_t> pcm[HS_COUNT];   // 44100 Hz / 2ch 交错
    float gain[HS_COUNT];
    std::wstring source[HS_COUNT];
    bool ready[HS_COUNT];
    HitBank() {
        for (int i = 0; i < HS_COUNT; i++) { gain[i] = 1.0f; ready[i] = false; source[i] = L"合成音"; }
    }
};
static HitBank g_bank;

bool HitSoundReady() { return g_bank.ready[0] || g_bank.ready[1] || g_bank.ready[2]; }
const wchar_t* HitSoundSourceName(int kind) {
    if (kind < 0 || kind >= HS_COUNT) return L"";
    return g_bank.source[kind].c_str();
}

// 任意采样率/声道 16bit PCM → 44100 Hz 立体声
static void ConvertToStereo44k(const int16_t* src, size_t frames, int sr, int ch, std::vector<int16_t>& out) {
    out.clear();
    if (!src || frames == 0 || sr <= 0 || ch <= 0) return;
    double ratio = (double)sr / (double)HS_RATE;
    size_t outFrames = (size_t)ceil((double)frames / ratio);
    if (outFrames < 1) outFrames = 1;
    out.resize(outFrames * HS_CH);
    for (size_t i = 0; i < outFrames; i++) {
        double pos = (double)i * ratio;
        size_t i0 = (size_t)pos;
        if (i0 >= frames) i0 = frames - 1;
        size_t i1 = i0 + 1 < frames ? i0 + 1 : i0;
        double fr = pos - (double)i0;
        float l = 0, r = 0;
        if (ch == 1) {
            double a = src[i0 * ch], b = src[i1 * ch];
            l = r = (float)(a + (b - a) * fr);
        } else {
            double l0 = src[i0 * ch], l1 = src[i0 * ch + 1], r0 = src[i1 * ch], r1 = src[i1 * ch + 1];
            l = (float)(l0 + (r0 - l0) * fr);
            r = (float)(l1 + (r1 - l1) * fr);
        }
        double v1 = l, v2 = r;
        if (v1 > 32767) v1 = 32767; if (v1 < -32768) v1 = -32768;
        if (v2 > 32767) v2 = 32767; if (v2 < -32768) v2 = -32768;
        out[i * 2] = (int16_t)v1;
        out[i * 2 + 1] = (int16_t)v2;
    }
}

// 读 RIFF WAV（16bit PCM），失败返回 false
static bool ReadWavPcm(const std::wstring& path, std::vector<int16_t>& pcm, int& sr, int& ch) {
    std::vector<u8> b;
    if (!ReadFileBytes(path, b) || b.size() < 44) return false;
    if (memcmp(&b[0], "RIFF", 4) != 0 || memcmp(&b[8], "WAVE", 4) != 0) return false;
    bool haveFmt = false, haveData = false;
    int fmtTag = 1, bits = 16;
    sr = 44100; ch = 2;
    size_t pos = 12;
    while (pos + 8 <= b.size()) {
        char id[4];
        memcpy(id, &b[pos], 4);
        u32 sz = (u32)b[pos + 4] | ((u32)b[pos + 5] << 8) | ((u32)b[pos + 6] << 16) | ((u32)b[pos + 7] << 24);
        size_t body = pos + 8;
        if (memcmp(id, "fmt ", 4) == 0 && body + 16 <= b.size()) {
            fmtTag = b[body] | (b[body + 1] << 8);
            ch = b[body + 2] | (b[body + 3] << 8);
            sr = (int)((u32)b[body + 4] | ((u32)b[body + 5] << 8) | ((u32)b[body + 6] << 16) | ((u32)b[body + 7] << 24));
            bits = b[body + 14] | (b[body + 15] << 8);
            haveFmt = true;
        } else if (memcmp(id, "data", 4) == 0) {
            size_t avail = b.size() - body;
            size_t n = sz < avail ? sz : avail;
            if (haveFmt && fmtTag == 1 && bits == 16 && ch >= 1 && ch <= 2 && sr >= 8000) {
                pcm.resize(n / 2);
                memcpy(&pcm[0], &b[body], (n / 2) * 2);
                haveData = true;
            }
            break;
        }
        pos = body + sz + (sz & 1);
    }
    return haveFmt && haveData && !pcm.empty();
}

static bool TryLoadOne(const std::wstring& dir, const wchar_t* base, int kind) {
    // 1) WAV
    {
        std::wstring p = dir + L"\\" + base + L".wav";
        std::vector<int16_t> raw;
        int sr = 0, ch = 0;
        if (ReadWavPcm(p, raw, sr, ch)) {
            ConvertToStereo44k(&raw[0], raw.size() / (size_t)ch, sr, ch, g_bank.pcm[kind]);
            if (!g_bank.pcm[kind].empty()) {
                g_bank.ready[kind] = true;
                g_bank.source[kind] = std::wstring(base) + L".wav";
                return true;
            }
        }
    }
    // 2) OGG Vorbis（官方材质包 click/drag/flick.ogg；用内置 stb_vorbis 解码，不依赖系统解码器）
    {
        std::wstring p = dir + L"\\" + base + L".ogg";
        std::vector<u8> bytes;
        if (ReadFileBytes(p, bytes) && bytes.size() > 8) {
            int ch = 0, sr = 0;
            short* out = nullptr;
            int frames = stb_vorbis_decode_memory(&bytes[0], (int)bytes.size(), &ch, &sr, &out);
            if (frames > 0 && out && sr > 0 && ch >= 1 && ch <= 2) {
                ConvertToStereo44k(out, (size_t)frames, sr, ch, g_bank.pcm[kind]);
                free(out);
                if (!g_bank.pcm[kind].empty()) {
                    g_bank.ready[kind] = true;
                    g_bank.source[kind] = std::wstring(base) + L".ogg";
                    return true;
                }
            } else if (out) {
                free(out);
            }
        }
    }
    return false;
}

// 内置合成打击音（材质包缺省/无法解码时使用）
static unsigned int g_rng = 0x1234567u;
static float RandF() {
    g_rng = g_rng * 1664525u + 1013904223u;
    return ((float)((g_rng >> 8) & 0xFFFF) / 32767.5f) - 1.0f;
}
static void SynthOne(int kind, std::vector<int16_t>& out) {
    int n = 0;
    if (kind == HS_CLICK) n = (int)(HS_RATE * 0.085);
    else if (kind == HS_DRAG) n = (int)(HS_RATE * 0.060);
    else n = (int)(HS_RATE * 0.130);
    out.resize((size_t)n * HS_CH);
    float lp = 0;
    for (int i = 0; i < n; i++) {
        double t = (double)i / HS_RATE;
        float v = 0;
        if (kind == HS_CLICK) {
            float env = (float)exp(-t / 0.010);
            float env2 = (float)exp(-t / 0.022);
            float nz = RandF();
            v = (float)sin(2.0 * kPi * 1750.0 * t) * env * 0.55f
              + (float)sin(2.0 * kPi * 430.0 * t) * env2 * 0.35f
              + nz * env * 0.35f;
        } else if (kind == HS_DRAG) {
            float env = (float)exp(-t / 0.007);
            v = (float)sin(2.0 * kPi * 1100.0 * t) * env * 0.40f + RandF() * env * 0.18f;
        } else {
            float env = (float)exp(-t / 0.035);
            double freq = 2600.0 - 1700.0 * (t / 0.13);
            lp += 0.35f * (RandF() - lp);
            v = (float)sin(2.0 * kPi * freq * t) * env * 0.45f + lp * env * 0.5f
              + (float)sin(2.0 * kPi * 700.0 * t) * (float)exp(-t / 0.02) * 0.25f;
        }
        float a = (float)sin(2.0 * kPi * 1800.0 * t) * 0;   // 保持
        (void)a;
        if (v > 0.98f) v = 0.98f;
        if (v < -0.98f) v = -0.98f;
        int16_t s = (int16_t)(v * 30000.0f);
        out[(size_t)i * 2] = s;
        out[(size_t)i * 2 + 1] = s;
    }
}

bool HitSoundLoad(const std::wstring& skinDir) {
    static const wchar_t* kBase[HS_COUNT] = {L"click", L"drag", L"flick"};
    bool any = false;
    for (int k = 0; k < HS_COUNT; k++) {
        g_bank.ready[k] = false;
        g_bank.pcm[k].clear();
        g_bank.source[k] = L"合成音";
        bool ok = false;
        if (!skinDir.empty()) ok = TryLoadOne(skinDir, kBase[k], k);
        if (!ok) {
            SynthOne(k, g_bank.pcm[k]);
            g_bank.ready[k] = true;
            g_bank.source[k] = L"合成音";
        }
        if (g_bank.ready[k] && !g_bank.pcm[k].empty()) any = true;
    }
    g_bank.gain[HS_CLICK] = 0.85f;
    g_bank.gain[HS_DRAG] = 0.70f;
    g_bank.gain[HS_FLICK] = 0.85f;
    return any;
}

void HitSoundShutdown() {
    for (int i = 0; i < HS_COUNT; i++) { g_bank.pcm[i].clear(); g_bank.ready[i] = false; }
}

// ---------------------------------------------------------------- 多声部 waveOut
static const int MAX_VOICES = 8;
struct HitVoice {
    HWAVEOUT hwo;
    WAVEHDR hdr;
    bool busy;
    std::vector<int16_t> data;
    HitVoice() : hwo(nullptr), busy(false) { memset(&hdr, 0, sizeof(hdr)); }
};

HitSoundPlayer::HitSoundPlayer() : v(nullptr), nextVoice(0), triedOpen(false), ok(false) {}
HitSoundPlayer::~HitSoundPlayer() {
    StopAll();
    if (v) {
        for (int i = 0; i < MAX_VOICES; i++) {
            if (v[i].hwo) waveOutClose(v[i].hwo);
        }
        delete[] v;
        v = nullptr;
    }
}

void HitSoundPlayer::Play(int kind, float gain) {
    if (kind < 0 || kind >= HS_COUNT) return;
    if (!g_bank.ready[kind] || g_bank.pcm[kind].empty()) return;
    if (!v) {
        v = new HitVoice[MAX_VOICES];
        triedOpen = true;
    }
    int pick = -1;
    for (int k = 0; k < MAX_VOICES; k++) {
        int idx = (nextVoice + k) % MAX_VOICES;
        if (!v[idx].hwo) {
            WAVEFORMATEX wf;
            memset(&wf, 0, sizeof(wf));
            wf.wFormatTag = WAVE_FORMAT_PCM;
            wf.nChannels = HS_CH;
            wf.nSamplesPerSec = HS_RATE;
            wf.wBitsPerSample = 16;
            wf.nBlockAlign = (WORD)(wf.nChannels * wf.wBitsPerSample / 8);
            wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;
            if (waveOutOpen(&v[idx].hwo, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
                v[idx].hwo = nullptr;
                ok = false;
                return;
            }
            ok = true;
        }
        if (!v[idx].busy) { pick = idx; break; }
    }
    if (pick < 0) { pick = nextVoice % MAX_VOICES; nextVoice = (nextVoice + 1) % MAX_VOICES; }
    HitVoice& vo = v[pick];
    if (vo.busy) {
        waveOutReset(vo.hwo);
        waveOutUnprepareHeader(vo.hwo, &vo.hdr, sizeof(WAVEHDR));
        vo.busy = false;
    }
    const std::vector<int16_t>& src = g_bank.pcm[kind];
    float g = g_bank.gain[kind] * gain;
    vo.data.resize(src.size());
    for (size_t i = 0; i < src.size(); i++) {
        float x = (float)src[i] * g;
        if (x > 32767) x = 32767;
        if (x < -32768) x = -32768;
        vo.data[i] = (int16_t)x;
    }
    memset(&vo.hdr, 0, sizeof(vo.hdr));
    vo.hdr.lpData = (LPSTR)&vo.data[0];
    vo.hdr.dwBufferLength = (DWORD)(vo.data.size() * sizeof(int16_t));
    if (waveOutPrepareHeader(vo.hwo, &vo.hdr, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) return;
    if (waveOutWrite(vo.hwo, &vo.hdr, sizeof(WAVEHDR)) == MMSYSERR_NOERROR) vo.busy = true;
}

void HitSoundPlayer::StopAll() {
    if (!v) return;
    for (int i = 0; i < MAX_VOICES; i++) {
        if (v[i].hwo) {
            waveOutReset(v[i].hwo);
            if (v[i].busy) {
                waveOutUnprepareHeader(v[i].hwo, &v[i].hdr, sizeof(WAVEHDR));
                v[i].busy = false;
            }
        }
    }
}
// 把打击音按输出采样率重采样后直接混入主播放器缓冲，避免逐音符调用 waveOut API 的延迟
void HitSoundMixInto(int16_t* dst, int frames, int sr, int ch, int offsetFrames, int kind, float gain) {
    if (!dst || frames <= 0 || sr <= 0 || ch <= 0 || kind < 0 || kind >= HS_COUNT) return;
    if (!g_bank.ready[kind] || g_bank.pcm[kind].empty()) return;
    const std::vector<int16_t>& src = g_bank.pcm[kind];
    int srcFrames = (int)(src.size() / 2);
    if (srcFrames < 2) return;
    double g = (double)g_bank.gain[kind] * (double)gain;
    int outN = (int)((long long)srcFrames * (long long)sr / HS_RATE);
    int jStart = offsetFrames < 0 ? -offsetFrames : 0;
    for (int j = jStart; j < outN; j++) {
        int df = offsetFrames + j;
        if (df >= frames) break;
        if (df < 0) continue;
        double pos = (double)j * (double)HS_RATE / (double)sr;
        int i0 = (int)pos;
        if (i0 >= srcFrames - 1) break;
        float f = (float)(pos - i0);
        float l = (float)src[i0 * 2] * (1.0f - f) + (float)src[(i0 + 1) * 2] * f;
        float r = (float)src[i0 * 2 + 1] * (1.0f - f) + (float)src[(i0 + 1) * 2 + 1] * f;
        float m = (l + r) * 0.5f;
        int16_t* p = dst + df * ch;
        if (ch >= 2) {
            float a = (float)p[0] + l * (float)g;
            float b = (float)p[1] + r * (float)g;
            p[0] = (int16_t)(a > 32767 ? 32767 : (a < -32768 ? -32768 : a));
            p[1] = (int16_t)(b > 32767 ? 32767 : (b < -32768 ? -32768 : b));
            for (int c = 2; c < ch; c++) {
                float q = (float)p[c] + m * (float)g;
                p[c] = (int16_t)(q > 32767 ? 32767 : (q < -32768 ? -32768 : q));
            }
        } else {
            float q = (float)p[0] + m * (float)g;
            p[0] = (int16_t)(q > 32767 ? 32767 : (q < -32768 ? -32768 : q));
        }
    }
}