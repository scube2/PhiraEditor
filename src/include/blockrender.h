// ============================================================================
//  blockrender.h — Phigros 4.x 噪域（blockAreaList）官方管线复刻
//  参考社区逆向 phigros-noise-field：1/8 屏掩码 + BlockCompose 位移撕边 +
//  EdgeMask 膨胀描边 + ActiveBlock 颗粒/星屑/填充合成 + DisabledBlock 预告层。
//  贴图：官方解包 BlockNoise1 / FD_Noise_00000 / PointNoise / Block（skins\noise\*.bin）
// ============================================================================
#ifndef PHIRA_BLOCKRENDER_H
#define PHIRA_BLOCKRENDER_H

#include "chart.h"
#include <vector>

// 输出预乘 alpha 的 BGRA 覆盖层（w*h*4，可直接用 ONE / INV_SRC_ALPHA 混合到预览上）。
// bgBGRA：当前预览背景（w*h*4，BGRA 直通颜色，可传 nullptr 用纯黑），用于星屑取色。
bool RenderBlockOverlay(const std::vector<BlockArea>& blocks, double sec, int w, int h,
                        const unsigned char* bgBGRA, std::vector<unsigned char>& outPremulBGRA);

#endif // PHIRA_BLOCKRENDER_H