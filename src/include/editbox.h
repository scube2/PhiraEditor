// ============================================================================
//  editbox.h — 与 mp3_analyzer.exe 完全同款的自绘输入框逻辑（不建子窗口 EDIT）
//  · 点入保留原数值文字，光标落在点到字符处；可按住鼠标拖选（蓝底白字）
//  · 有选区时键入替换整个选区；小数点/负号唯一；Backspace 走 WM_CHAR(8)
//  · ← → Home End Delete Ctrl+A；超长时编辑态向左滚动保证光标可见
//  · 回车提交、Esc 还原；配合 ui.cpp 的 PaintBox 绘制（右对齐 + ▲▼ 步进）
// ============================================================================
#ifndef PHIRA_EDITBOX_H
#define PHIRA_EDITBOX_H

#include "common.h"

enum BoxMode { BM_INT = 0, BM_DOT = 1, BM_TEXT = 2 };

struct EditBox {
    bool editing;
    int anchor;              // 选择锚点；-1 = 无选择
    int cursor;              // 光标位置 0..buf.size()
    std::wstring buf;
    EditBox() : editing(false), anchor(-1), cursor(0) {}
};

void BoxBegin(EditBox& e, const std::wstring& text, int cursorPos, bool selectAll);
void BoxEnd(EditBox& e);
bool BoxSel(const EditBox& e, int& a, int& b);
void BoxDeleteSel(EditBox& e);
bool BoxKey(EditBox& e, WPARAM vk, bool ctrl, bool shift);
bool BoxChar(EditBox& e, wchar_t ch, int maxLen, int mode, bool allowMinus);
int  BoxTextLeft(HDC dc, HFONT font, const EditBox& e, const RECT& rc, int tw, int caretIdx, bool editing);
int  BoxCursorFromX(HDC dc, HFONT font, const EditBox& e, const RECT& rc, int x);

#endif // PHIRA_EDITBOX_H