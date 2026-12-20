// ============================================================================
//  editbox.cpp — 自绘输入框逻辑（语义与 mp3_analyzer.cpp 的 EditBox 一致）
// ============================================================================
#include "editbox.h"

void BoxBegin(EditBox& e, const std::wstring& text, int cursorPos, bool selectAll) {
    e.editing = true;
    e.buf = text;
    if (selectAll) {
        e.anchor = 0;
        e.cursor = (int)e.buf.size();
        return;
    }
    e.anchor = -1;
    if (cursorPos < 0 || cursorPos > (int)e.buf.size()) cursorPos = (int)e.buf.size();
    e.cursor = cursorPos;
}

void BoxEnd(EditBox& e) {
    e.editing = false;
    e.anchor = -1;
    e.cursor = 0;
    e.buf.clear();
}

bool BoxSel(const EditBox& e, int& a, int& b) {
    if (e.anchor < 0 || e.anchor == e.cursor) return false;
    if (e.anchor < e.cursor) { a = e.anchor; b = e.cursor; }
    else                     { a = e.cursor; b = e.anchor; }
    if (a < 0) a = 0;
    int len = (int)e.buf.size();
    if (b > len) b = len;
    if (a > len) a = len;
    return a < b;
}

void BoxDeleteSel(EditBox& e) {
    int a, b;
    if (!BoxSel(e, a, b)) return;
    e.buf.erase((size_t)a, (size_t)(b - a));
    e.cursor = a;
    e.anchor = -1;
}

bool BoxKey(EditBox& e, WPARAM vk, bool ctrl, bool shift) {
    if (!e.editing) return false;
    int len = (int)e.buf.size();
    int sa, sb;
    bool hasSel = BoxSel(e, sa, sb);
    switch (vk) {
        case VK_LEFT:
            if (hasSel && !shift) { e.cursor = sa; e.anchor = -1; }
            else {
                if (shift) { if (e.anchor < 0) e.anchor = e.cursor; }
                else e.anchor = -1;
                if (e.cursor > 0) e.cursor--;
            }
            return true;
        case VK_RIGHT:
            if (hasSel && !shift) { e.cursor = sb; e.anchor = -1; }
            else {
                if (shift) { if (e.anchor < 0) e.anchor = e.cursor; }
                else e.anchor = -1;
                if (e.cursor < len) e.cursor++;
            }
            return true;
        case VK_HOME:
            if (shift) { if (e.anchor < 0) e.anchor = e.cursor; }
            else e.anchor = -1;
            e.cursor = 0;
            return true;
        case VK_END:
            if (shift) { if (e.anchor < 0) e.anchor = e.cursor; }
            else e.anchor = -1;
            e.cursor = len;
            return true;
        case VK_DELETE:
            if (hasSel) BoxDeleteSel(e);
            else if (e.cursor < len) { e.buf.erase((size_t)e.cursor, 1); e.anchor = -1; }
            return true;
        case 'A':
            if (ctrl) { e.anchor = 0; e.cursor = len; return true; }
            return false;
    }
    return false;
}

bool BoxChar(EditBox& e, wchar_t ch, int maxLen, int mode, bool allowMinus) {
    if (!e.editing) return false;
    if (ch == 8) {
        int sa, sb;
        if (BoxSel(e, sa, sb)) BoxDeleteSel(e);
        else if (e.cursor > 0) { e.buf.erase((size_t)(e.cursor - 1), 1); e.cursor--; }
        return true;
    }
    if (mode == BM_TEXT) {
        if (ch < 32 || ch == 127) return false;
        int a, b;
        if (BoxSel(e, a, b)) BoxDeleteSel(e);
        if ((int)e.buf.size() >= maxLen) return true;
        if (e.cursor < 0) e.cursor = 0;
        if (e.cursor > (int)e.buf.size()) e.cursor = (int)e.buf.size();
        e.buf.insert(e.buf.begin() + e.cursor, ch);
        e.cursor++;
        return true;
    }
    if (ch >= L'0' && ch <= L'9') {
        int a, b;
        if (BoxSel(e, a, b)) BoxDeleteSel(e);
        if ((int)e.buf.size() < maxLen) {
            if (e.cursor < 0) e.cursor = 0;
            if (e.cursor > (int)e.buf.size()) e.cursor = (int)e.buf.size();
            e.buf.insert(e.buf.begin() + e.cursor, ch);
            e.cursor++;
        }
        return true;
    }
    if (ch == L'.' && mode == BM_DOT) {
        int sa, sb;
        bool hadSel = BoxSel(e, sa, sb);
        if (hadSel) BoxDeleteSel(e);
        if ((hadSel || e.buf.find(L'.') == std::wstring::npos) && (int)e.buf.size() < maxLen) {
            if (e.cursor < 0) e.cursor = 0;
            if (e.cursor > (int)e.buf.size()) e.cursor = (int)e.buf.size();
            e.buf.insert(e.buf.begin() + e.cursor, L'.');
            e.cursor++;
        }
        return true;
    }
    if (ch == L'-' && allowMinus) {
        int sa, sb;
        bool hadSel = BoxSel(e, sa, sb);
        if (hadSel) BoxDeleteSel(e);
        if ((hadSel || e.buf.find(L'-') == std::wstring::npos) && (int)e.buf.size() < maxLen) {
            if (e.cursor < 0) e.cursor = 0;
            if (e.cursor > (int)e.buf.size()) e.cursor = (int)e.buf.size();
            e.buf.insert(e.buf.begin() + e.cursor, L'-');
            e.cursor++;
        }
        return true;
    }
    return false;
}

// 文字左端 x：非编辑/编辑态都右对齐到框右内边距（切入编辑时字符原地不动）；
// 编辑态超长时向左滚动，保证光标始终在框内可见。
int BoxTextLeft(HDC dc, HFONT font, const EditBox& e, const RECT& rc, int tw, int caretIdx, bool editing) {
    int minX = rc.left + 4;
    int x0 = (rc.right - 4) - tw;
    if (x0 >= minX) return x0;
    if (!editing) return minX;
    SIZE sz;
    sz.cx = sz.cy = 0;
    if (font) SelectObject(dc, font);
    if (caretIdx > 0) GetTextExtentPoint32W(dc, e.buf.c_str(), caretIdx, &sz);
    int scrolled = (rc.right - 5) - sz.cx;
    if (scrolled < x0) scrolled = x0;
    if (scrolled > minX) scrolled = minX;
    return scrolled;
}

int BoxCursorFromX(HDC dc, HFONT font, const EditBox& e, const RECT& rc, int x) {
    HGDIOBJ of = font ? SelectObject(dc, font) : nullptr;
    SIZE full;
    full.cx = full.cy = 0;
    if (!e.buf.empty()) GetTextExtentPoint32W(dc, e.buf.c_str(), (int)e.buf.size(), &full);
    int x0 = BoxTextLeft(dc, font, e, rc, full.cx, -1, false);
    int best = 0, bestDist = 1 << 30;
    int len = (int)e.buf.size();
    for (int i = 0; i <= len; i++) {
        SIZE sz;
        sz.cx = sz.cy = 0;
        if (i > 0) GetTextExtentPoint32W(dc, e.buf.c_str(), i, &sz);
        int px = x0 + sz.cx;
        int d = px - x;
        if (d < 0) d = -d;
        if (d < bestDist) { bestDist = d; best = i; }
    }
    if (of) SelectObject(dc, of);
    return best;
}