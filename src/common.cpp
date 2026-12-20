// ============================================================================
//  common.cpp — 公共小工具实现
// ============================================================================
#include "common.h"

std::wstring WFromU8(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

std::string U8FromW(const std::wstring& s) {
    if (s.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return std::string();
    std::string u((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &u[0], n, nullptr, nullptr);
    return u;
}

std::wstring WFormat(const wchar_t* fmt, ...) {
    wchar_t small[512];
    va_list ap;
    va_start(ap, fmt);
    int n = _vsnwprintf(small, 511, fmt, ap);
    va_end(ap);
    if (n < 0) {
        // 超过 511 个字符：放大缓冲再试
        va_list ap2;
        va_start(ap2, fmt);
        int need = _vscwprintf(fmt, ap2);
        va_end(ap2);
        if (need <= 0) return std::wstring();
        std::wstring big((size_t)need + 1, L'\0');
        va_start(ap, fmt);
        _vsnwprintf(&big[0], (size_t)need, fmt, ap);
        va_end(ap);
        big.resize((size_t)need);
        return big;
    }
    small[n < 0 ? 0 : (n > 511 ? 511 : n)] = L'\0';
    return std::wstring(small);
}

std::wstring TimeStr(double sec) {
    if (sec < 0) sec = 0;
    int cs = (int)floor(sec * 100.0 + 0.5);
    int m = cs / 6000; cs %= 6000;
    int s = cs / 100; cs %= 100;
    return WFormat(L"%02d:%02d.%02d", m, s, cs);
}

std::wstring TimeStrMs(double sec) {
    if (sec < 0) sec = 0;
    int ms = (int)floor(sec * 1000.0 + 0.5);
    int m = ms / 60000; ms %= 60000;
    int s = ms / 1000; ms %= 1000;
    return WFormat(L"%02d:%02d.%03d", m, s, ms);
}

std::wstring ExeDir() {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2 - 1);
    buf[n] = L'\0';
    std::wstring s(buf);
    size_t p = s.find_last_of(L"\\/");
    return p == std::wstring::npos ? std::wstring(L".") : s.substr(0, p);
}

std::wstring FileNameOf(const std::wstring& path) {
    size_t p = path.find_last_of(L"\\/");
    return p == std::wstring::npos ? path : path.substr(p + 1);
}

std::wstring DirOf(const std::wstring& path) {
    size_t p = path.find_last_of(L"\\/");
    return p == std::wstring::npos ? std::wstring(L".") : path.substr(0, p);
}

std::wstring BaseNameNoExt(const std::wstring& path) {
    std::wstring f = FileNameOf(path);
    size_t p = f.find_last_of(L'.');
    return (p == std::wstring::npos || p == 0) ? f : f.substr(0, p);
}

std::wstring ExtLower(const std::wstring& path) {
    std::wstring f = FileNameOf(path);
    size_t p = f.find_last_of(L'.');
    if (p == std::wstring::npos) return std::wstring();
    std::wstring e = f.substr(p);
    for (size_t i = 0; i < e.size(); i++) e[i] = (wchar_t)towlower(e[i]);
    return e;
}

bool ReadFileBytes(const std::wstring& path, std::vector<u8>& out) {
    out.clear();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0 || sz.QuadPart > (LONGLONG)0x7FFFFFF0) {
        CloseHandle(h);
        return false;
    }
    out.resize((size_t)sz.QuadPart);
    DWORD total = 0;
    while (total < out.size()) {
        DWORD got = 0;
        DWORD want = (DWORD)std::min<size_t>(out.size() - total, 1u << 24);
        if (!ReadFile(h, out.empty() ? nullptr : &out[total], want, &got, nullptr) || got == 0) break;
        total += got;
    }
    CloseHandle(h);
    return total == out.size();
}

bool WriteFileBytes(const std::wstring& path, const void* data, size_t len) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    const u8* p = (const u8*)data;
    size_t done = 0;
    bool ok = true;
    while (done < len) {
        DWORD wrote = 0;
        DWORD want = (DWORD)std::min<size_t>(len - done, 1u << 24);
        if (!WriteFile(h, p + done, want, &wrote, nullptr) || wrote == 0) { ok = false; break; }
        done += wrote;
    }
    CloseHandle(h);
    if (!ok) DeleteFileW(path.c_str());
    return ok;
}

std::wstring TempFilePath(const std::wstring& suffix) {
    wchar_t tmp[MAX_PATH * 2];
    DWORD n = GetTempPathW(MAX_PATH * 2 - 1, tmp);
    if (n == 0 || n >= MAX_PATH * 2) tmp[0] = L'\0';
    static int counter = 0;
    counter++;
    return WFormat(L"%sPhiraEditor_%lu_%d%s", tmp, (unsigned long)GetCurrentProcessId(), counter, suffix.c_str());
}