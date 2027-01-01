// ============================================================================
//  preview_gpu.h — 预览区 Direct3D 11 加速渲染（背景 / 判定线 / 音符 / 打击特效）
//  以离屏纹理渲染到 GPU，再只做一次整帧回读贴进窗口后台缓冲；GDI+ 仅负责文字 HUD。
//  设备创建失败时自动回退到原有 GDI+ 绘制路径。
// ============================================================================
#ifndef PHIRA_PREVIEW_GPU_H
#define PHIRA_PREVIEW_GPU_H

#include "common.h"

// 开始一帧：初始化 D3D11 设备/着色器/纹理同步，并把渲染目标清为默认深色背景。
// 坐标均为相对预览内区左上角的像素坐标。成功返回 true；false 时调用方走 GDI+ 回退。
bool PreviewGpuBegin(int w, int h);
void PreviewGpuBackground();   // 绘制游玩背景（cover 裁切 + 压暗）；无背景时保持清屏色
void PreviewGpuLine(float x1, float y1, float x2, float y2, float thick, float r, float g, float b, float a);
void PreviewGpuRect(float x0, float y0, float x1, float y1, float r, float g, float b, float a);
void PreviewGpuQuad(int tex, const float xs[4], const float ys[4], float r, float g, float b, float a);
// 叠加一张与预览内区等大的预乘 alpha BGRA 覆盖层（噪域官方管线 CPU 渲染结果）
void PreviewGpuOverlay(const unsigned char* premulBGRA, int w, int h);
void PreviewGpuSprite(int tex, float cx, float cy, float w, float h, float deg, float alpha);
void PreviewGpuSubSprite(int tex, float cx, float cy, float w, float h, float deg,
                         float u0, float v0, float u1, float v1, float r, float g, float b, float a);
void PreviewGpuHold(float originX, float originY, float deg, float hx, float hy, float tx, float ty, float w,
                    float alpha, int tailPx, int headPx, bool showHead, int zeroDir, int tex);
void PreviewGpuHitEffect(float cx, float cy, float size, float deg, float alpha, double progress, unsigned int seed);
bool PreviewGpuEnd(HDC dc, int dx, int dy, int w, int h);   // 提交绘制并贴到 dc 的 (dx,dy,w,h)
void PreviewGpuShutdown();
bool PreviewGpuIsHardware();
const wchar_t* PreviewGpuBackendName();

#endif // PHIRA_PREVIEW_GPU_H