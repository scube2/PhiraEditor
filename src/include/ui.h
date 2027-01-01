// ============================================================================
//  ui.h — 界面布局、绘制、按钮命中、鼠标坐标 ↔ 时间
// ============================================================================
#ifndef PHIRA_UI_H
#define PHIRA_UI_H

#include "app.h"

void InitGdi();
void ShutdownGdi();
void LayoutAll();
void LayoutModal();
void PaintAll(HDC hdc);

// 单行文字超宽时的横向拖动条（与 DrawTextClip 联动）
bool TextScrollMouseDown(POINT pt);
void TextScrollMouseMove(POINT pt);
void TextScrollMouseUp();
bool TextScrollDragging();

void EnsureFrameVisible();      // 让光标帧落在时间轴可见范围内
void ClampView();               // 限制 viewStart 范围
double TimeOfX(int x);          // 时间轴像素 → 音频秒
double XOfTime(double t);       // 音频秒 → 时间轴像素（画布绝对 x）
int    FrameOfPlotX(int x);     // 时间轴像素 → 帧号

std::wstring FormatFrameInfo(int f);

#endif // PHIRA_UI_H