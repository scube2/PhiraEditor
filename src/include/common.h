// ============================================================================
//  common.h — 公共头文件与小工具函数（UTF-8/UTF-16 转换、文件读写、时间格式化等）
// ============================================================================
#ifndef PHIRA_COMMON_H
#define PHIRA_COMMON_H

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#ifndef WINVER
#define WINVER 0x0600
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <mmsystem.h>
#include <commdlg.h>
#include <shellapi.h>

#include <vector>
#include <string>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdarg>
#include <cwchar>
#include <cwctype>

typedef unsigned char u8;
typedef unsigned int u32;
typedef unsigned long long u64;

static const double kPi = 3.14159265358979323846;

// ---------------------------------------------------------------- 字符串转换
std::wstring WFromU8(const std::string& s);
std::string  U8FromW(const std::wstring& s);

// 宽字符格式化（printf 风格）
std::wstring WFormat(const wchar_t* fmt, ...);

// 时间 mm:ss.cc
std::wstring TimeStr(double sec);
// 时间 mm:ss.ccc（含毫秒）
std::wstring TimeStrMs(double sec);

// ---------------------------------------------------------------- 路径与文件
std::wstring ExeDir();
std::wstring FileNameOf(const std::wstring& path);
std::wstring DirOf(const std::wstring& path);
std::wstring BaseNameNoExt(const std::wstring& path);   // 文件名去扩展名
std::wstring ExtLower(const std::wstring& path);          // 小写扩展名，带点，如 L".mp3"
bool ReadFileBytes(const std::wstring& path, std::vector<u8>& out);
bool WriteFileBytes(const std::wstring& path, const void* data, size_t len);
std::wstring TempFilePath(const std::wstring& suffix);

// ---------------------------------------------------------------- 数值
inline double ClampD(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline int    ClampI(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float  ClampF(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// 颜色线性插值
inline COLORREF LerpColor(COLORREF a, COLORREF b, double t) {
    t = ClampD(t, 0.0, 1.0);
    int r = (int)(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * t + 0.5);
    int g = (int)(GetGValue(a) + (GetGValue(b) - GetGValue(a)) * t + 0.5);
    int bl = (int)(GetBValue(a) + (GetBValue(b) - GetBValue(a)) * t + 0.5);
    return RGB(r, g, bl);
}

#endif // PHIRA_COMMON_H