// 生成测试用 WAV：120 BPM 节拍（短促高频"咔哒"声）+ 每拍变化的旋律音 + 低频鼓点
// 用法：gen_wav.exe out.wav [seconds] [bpm] [t0]
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstdint>
#include <vector>

static const double PI = 3.14159265358979323846;

int main(int argc, char** argv) {
    const char* out = argc > 1 ? argv[1] : "test.wav";
    double secs = argc > 2 ? atof(argv[2]) : 24.0;
    double bpm = argc > 3 ? atof(argv[3]) : 120.0;
    double t0 = argc > 4 ? atof(argv[4]) : 0.25;
    const int sr = 44100;
    int n = (int)(secs * sr);
    std::vector<int16_t> pcm(n, 0);
    double beat = 60.0 / bpm;

    // 旋律音阶（每拍变一个音，C 大调五声音阶跨两个八度）
    static const double scale[] = {261.63, 293.66, 329.63, 392.00, 440.00, 523.25, 587.33, 659.25, 783.99, 880.00};
    int nScale = 10;

    for (int i = 0; i < n; i++) {
        double t = (double)i / sr;
        double v = 0.0;
        if (t >= t0) {
            double b = (t - t0) / beat;
            int bi = (int)floor(b);
            double ph = t - (t0 + bi * beat);   // 拍内时间
            // 1) 节拍"咔哒"：2ms 起音，40ms 指数衰减，1200Hz
            double env = ph < 0.002 ? ph / 0.002 : exp(-(ph - 0.002) / 0.012);
            v += 0.45 * env * sin(2 * PI * 1200.0 * ph);
            // 2) 每拍一个旋律音（方波感：正弦 + 少量 2 次谐波），持续 0.85 拍
            double f = scale[((bi % nScale) + nScale) % nScale];
            double dur = beat * 0.85;
            if (ph < dur) {
                double a = ph < 0.01 ? ph / 0.01 : exp(-(ph - 0.01) / (beat * 0.6));
                v += 0.22 * a * (sin(2 * PI * f * ph) + 0.3 * sin(2 * PI * 2 * f * ph));
            }
            // 3) 每 4 拍一个低频鼓（80Hz，指数衰减）
            int b4 = ((bi % 4) + 4) % 4;
            if (b4 == 0) {
                double d = exp(-ph / 0.06);
                v += 0.35 * d * sin(2 * PI * 80.0 * ph);
            }
        }
        // 轻微噪声底
        v += 0.002 * sin(2 * PI * 60.0 * t);
        if (v > 0.98) v = 0.98;
        if (v < -0.98) v = -0.98;
        pcm[i] = (int16_t)(v * 32000.0);
    }

    FILE* f = fopen(out, "wb");
    if (!f) { printf("cannot open %s\n", out); return 1; }
    uint32_t dataBytes = (uint32_t)(n * 2);
    uint32_t riffSize = 36 + dataBytes;
    uint16_t fmt = 1, ch = 1, bits = 16, block = 2;
    uint32_t sr32 = sr, byteRate = sr * 2, fmtSize = 16, dataSize = dataBytes;
    fwrite("RIFF", 1, 4, f); fwrite(&riffSize, 4, 1, f); fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f); fwrite(&fmtSize, 4, 1, f); fwrite(&fmt, 2, 1, f); fwrite(&ch, 2, 1, f);
    fwrite(&sr32, 4, 1, f); fwrite(&byteRate, 4, 1, f); fwrite(&block, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&dataSize, 4, 1, f);
    fwrite(&pcm[0], 2, n, f);
    fclose(f);
    printf("wrote %s: %.1fs, %d Hz, 16-bit mono, %.0f BPM, t0=%.3fs\n", out, secs, sr, bpm, t0);
    return 0;
}