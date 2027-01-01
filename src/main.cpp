// ============================================================================
//  main.cpp — WinMain、窗口过程、双缓冲绘制分发
// ============================================================================
#include "app.h"
#include "ui.h"
#include "preview_gpu.h"

static HDC g_memDC = nullptr;
static HBITMAP g_memBmp = nullptr;
static int g_memW = 0, g_memH = 0;
static std::wstring g_pendingOpen;

// 禁用输入法（与 mp3_analyzer 一样动态加载 imm32，避免中文输入法弹框打断键入）
static void DisableIme(HWND hwnd) {
    HMODULE h = GetModuleHandleW(L"imm32.dll");
    if (!h) h = LoadLibraryW(L"imm32.dll");
    if (!h) return;
    typedef HIMC (WINAPI *PImmAssociateContext)(HWND, HIMC);
    PImmAssociateContext p = (PImmAssociateContext)GetProcAddress(h, "ImmAssociateContext");
    if (p) p(hwnd, nullptr);
}

static void ReleaseBackBuffer() {
    if (g_memDC) { DeleteDC(g_memDC); g_memDC = nullptr; }
    if (g_memBmp) { DeleteObject(g_memBmp); g_memBmp = nullptr; }
    g_memW = g_memH = 0;
}

static void EnsureBackBuffer(HDC hdc, int w, int h) {
    if (w <= 0 || h <= 0) return;
    if (g_memDC && g_memW == w && g_memH == h) return;
    ReleaseBackBuffer();
    g_memDC = CreateCompatibleDC(hdc);
    g_memBmp = CreateCompatibleBitmap(hdc, w, h);
    if (g_memDC && g_memBmp) SelectObject(g_memDC, g_memBmp);
    g_memW = w; g_memH = h;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            AppInit(hwnd);
            InitGdi();
            AutoLoadNoteSkin();
            HitSoundLoad(g_skin.dir);
            DisableIme(hwnd);
            DragAcceptFiles(hwnd, TRUE);
            LayoutAll();
            UpdateTitle();
            SetTimer(hwnd, 1, 20, nullptr);
            return 0;
        }
        case WM_SETFOCUS: {
            DisableIme(hwnd);
            return 0;
        }
        case WM_SIZE: {
            LayoutAll();
            if (g.aarWnd && IsWindow(g.aarWnd)) {
                int w = g.W, h = g.H;
                int statH = (g.rcStatus.top > 0 && g.rcStatus.top < h) ? (h - g.rcStatus.top) : 30;
                int ah = h > statH ? h - statH : h;
                MoveWindow(g.aarWnd, 0, 0, w, ah, TRUE);
            }
            Refresh();
            return 0;
        }
        case WM_GETMINMAXINFO: {
            MINMAXINFO* mmi = (MINMAXINFO*)lParam;
            mmi->ptMinTrackSize.x = 1000;
            mmi->ptMinTrackSize.y = 620;
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            int w = rc.right - rc.left, h = rc.bottom - rc.top;
            if (w > 0 && h > 0) {
                EnsureBackBuffer(hdc, w, h);
                if (g_memDC) {
                    PaintAll(g_memDC);
                    BitBlt(hdc, 0, 0, w, h, g_memDC, 0, 0, SRCCOPY);
                }
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_TIMER:
            if (wParam == 1) { OnTimer(); }
            else if (wParam == 2) {
                KillTimer(hwnd, 2);
                if (!g_pendingOpen.empty()) {
                    std::wstring p = g_pendingOpen;
                    g_pendingOpen.clear();
                    OpenAnyPath(p);
                }
            }
            return 0;
        case WM_KEYDOWN: {
            bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            OnKeyDown(wParam, shift, ctrl);
            return 0;
        }
        case WM_KEYUP: {
            OnKeyUp(wParam);
            return 0;
        }
        case WM_SYSKEYDOWN: {   // Alt+←/→/↑/↓：微调选中对象（不进系统菜单）
            if ((wParam == VK_LEFT || wParam == VK_RIGHT || wParam == VK_UP || wParam == VK_DOWN) &&
                g.modal == M_NONE && g.activeBox == 0) {
                bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                OnKeyDown(wParam, shift, ctrl);
                return 0;
            }
            break;
        }
        case WM_SYSCHAR: {      // 吞掉 Alt+方向键 的系统蜂鸣；Alt+F4 等仍交回系统
            if (wParam != VK_F4 && wParam != VK_SPACE) return 0;
            break;
        }
        case WM_CHAR: {
            OnChar((wchar_t)wParam);
            return 0;
        }
        case WM_LBUTTONDOWN: {
            POINT pt;
            pt.x = (int)(short)LOWORD(lParam);
            pt.y = (int)(short)HIWORD(lParam);
            OnLButtonDown(pt);
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            POINT pt;
            pt.x = (int)(short)LOWORD(lParam);
            pt.y = (int)(short)HIWORD(lParam);
            OnLButtonDblClk(pt);
            return 0;
        }
        case WM_LBUTTONUP: {
            POINT pt;
            pt.x = (int)(short)LOWORD(lParam);
            pt.y = (int)(short)HIWORD(lParam);
            OnLButtonUp(pt);
            return 0;
        }
        case WM_RBUTTONDOWN: {
            POINT pt;
            pt.x = (int)(short)LOWORD(lParam);
            pt.y = (int)(short)HIWORD(lParam);
            OnRButtonDown(pt);
            return 0;
        }
        case WM_MBUTTONDOWN: {
            POINT pt;
            pt.x = (int)(short)LOWORD(lParam);
            pt.y = (int)(short)HIWORD(lParam);
            OnMiddleDown(pt);
            return 0;
        }
        case WM_MBUTTONUP: {
            POINT pt;
            pt.x = (int)(short)LOWORD(lParam);
            pt.y = (int)(short)HIWORD(lParam);
            OnMiddleUp(pt);
            return 0;
        }
        case WM_MOUSEMOVE: {
            POINT pt;
            pt.x = (int)(short)LOWORD(lParam);
            pt.y = (int)(short)HIWORD(lParam);
            OnMouseMoveDispatch(pt);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            POINT pt;
            pt.x = (int)(short)LOWORD(lParam);
            pt.y = (int)(short)HIWORD(lParam);
            ScreenToClient(hwnd, &pt);
            int delta = (int)(short)HIWORD(wParam);
            bool ctrl = (LOWORD(wParam) & MK_CONTROL) != 0;
            OnMouseWheel(delta, pt, ctrl);
            return 0;
        }
        case WM_APP_LOAD_DONE: {
            OnLoadDone();
            return 0;
        }
        case WM_APP_KEYFRAME_DONE: {
            OnKeyFrameJobDone();
            return 0;
        }
        case WM_APP_AAR_KF_REQUEST: {
            if (wParam == 1 && lParam) OnAarKeyFrameAnalyzeRequest((const KfAnalyzeRequest*)lParam);
            else EnsureKeyFrames();   // 兼容旧请求：确保共享缓存可用
            return 0;
        }
        case WM_APP_AAR_KF_DIRTY: {
            if (g.doc.hasAudio) {
                g.kfSharedDirty = true;
                g.kfPErAudioDirty = false;   // 最近一次修改来自 AAr 侧
            }
            Refresh();
            return 0;
        }
        case WM_DROPFILES: {
            OnDropFiles((HDROP)wParam);
            return 0;
        }
        case WM_CLOSE: {
            if (!ConfirmDiscardOrSave()) return 0;
            DestroyWindow(hwnd);
            return 0;
        }
        case WM_DESTROY: {
            KillTimer(hwnd, 1);
            CloseKeyFrameWindow();
            AppDestroy();
            PreviewGpuShutdown();
            ShutdownNoteSkin();
            ShutdownGdi();
            ReleaseBackBuffer();
            PostQuitMessage(0);
            return 0;
        }
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR lpCmdLine, int nShow) {
    {
        typedef BOOL (WINAPI *PfnDpi)(void);
        PfnDpi p = (PfnDpi)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDPIAware");
        if (p) p();
    }
    // 控制台无输出；如需调试可改窗口标题
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"PhiraEditorWnd";
    RegisterClassExW(&wc);

    // 默认窗口大小适配屏幕工作区（1440x880 上限，最小 1024x660）
    RECT wa;
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0)) wa = RECT{ 0, 0, 1366, 740 };
    int workW = wa.right - wa.left, workH = wa.bottom - wa.top;
    int winW = 1440, winH = 880;
    if (winW > workW - 2) winW = workW - 2;
    if (winH > workH - 2) winH = workH - 2;
    if (winW < 1004) winW = 1004;
    if (winH < 640) winH = 640;
    DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    int winX = wa.left + (workW - winW) / 2;
    int winY = wa.top + (workH - winH) / 2;
    if (winX < wa.left) winX = wa.left;
    if (winY < wa.top) winY = wa.top;
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"PhiraEditor", style,
                                winX, winY, winW, winH,
                                nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    ShowWindow(hwnd, nShow);
    UpdateWindow(hwnd);

    // 命令行直接带文件：打开它
    if (lpCmdLine && lpCmdLine[0]) {
        std::wstring arg = lpCmdLine;
        if (arg.size() >= 2 && arg.front() == L'"' && arg.back() == L'"') arg = arg.substr(1, arg.size() - 2);
        g_pendingOpen = arg;
        SetTimer(hwnd, 2, 120, nullptr);
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}