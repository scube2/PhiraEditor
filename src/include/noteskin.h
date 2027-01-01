// ============================================================================
//  noteskin.h — Phira 音符材质包（当前附带 Phigros 官方资源包）（note-skin 目录）加载与贴图绘制（GDI+）
//  目录格式：click/drag/flick/hold.png + info.yml（+ 可选 hit_fx.png）
//  新增：旋转 + 透明度贴图（预览区判定线按角度摆放音符）、Hold 三段切片、
//        曲绘（illustration）背景图加载与铺满绘制。
// ============================================================================
#ifndef PHIRA_NOTESKIN_H
#define PHIRA_NOTESKIN_H

#include "common.h"

enum SkinTex {
    SKIN_CLICK = 0,
    SKIN_DRAG  = 1,
    SKIN_FLICK = 2,
    SKIN_HOLD  = 3,
    SKIN_CLICK_MH = 4,   // 同时音符高亮贴图（官方材质包 *_mh.png）
    SKIN_DRAG_MH  = 5,
    SKIN_FLICK_MH = 6,
    SKIN_HOLD_MH  = 7,
    SKIN_HITFX = 8,
    SKIN_NOISE_ON = 9,    // 噪域激活贴图（noise_on.png，可选；缺失时用内置颜色）
    SKIN_NOISE_OFF = 10,  // 噪域未激活贴图（noise_off.png，可选）
    SKIN_COUNT = 11
};

struct NoteSkin {
    bool loaded;
    std::wstring dir;        // 材质目录
    std::wstring name;       // info.yml 里的 name
    std::wstring author;     // info.yml 里的 author
    int holdAtlasW, holdAtlasH;   // holdAtlas [尾段像素(hold.png 顶部行数), 头段像素(底部行数)]
    int holdAtlasMHW, holdAtlasMHH;   // holdAtlasMH（hold_mh.png，同时音符高亮时使用）
    bool holdKeepHead;            // info.yml 的 holdKeepHead（按住时是否仍画头部，默认 false）
    int hitFxCols, hitFxRows;     // hit_fx.png 图集列数/行数（info.yml hitFx: [列, 行]）
    double hitFxDuration;         // 命中特效总时长（秒，默认 0.5）
    double hitFxScale;            // 命中特效宽度倍率（默认 1）
    bool hitFxRotate;             // 命中特效是否跟随判定线旋转
    bool hitFxTinted;             // 是否按 colorPerfect 着色
    bool hideParticles;           // 是否隐藏四角方形粒子
    unsigned int colorPerfect;    // 0xRRGGBB 或 0xAARRGGBB（默认 0xe1ffec9f）
    NoteSkin();
};

extern NoteSkin g_skin;

bool LoadNoteSkinDir(const std::wstring& dir);   // 加载指定目录（失败时保持已加载的材质不变）
bool AutoLoadNoteSkin();                         // 在 ExeDir()\skins 下找第一个可用材质包
void ShutdownNoteSkin();                         // 释放全部 GDI+ 资源（程序退出时调用）

bool SkinHas(SkinTex t);
int  SkinW(SkinTex t);                           // 原图宽（无贴图返回 0）
int  SkinH(SkinTex t);                           // 原图高

// 把贴图 t 居中画到 (cx,cy)，尺寸 w×h，顺时针旋转 deg 度，alpha∈[0,1]
void SkinDrawRot(HDC dc, SkinTex t, float cx, float cy, float w, float h, float deg, float alpha);
// v17：预览音符批处理——Begin 后同帧内所有 SkinDrawRot / SkinDrawHold 复用同一个 GDI+ Graphics，
//      整帧只 Flush 一次（贴图缩放结果有缓存，1:1 贴缓存位图）。
void SkinBatchBegin(HDC dc);
void SkinBatchEnd();
// 旧接口：轴对齐，带纵向裁剪
void SkinDraw(HDC dc, SkinTex t, int x, int y, int w, int h, int clipTop = 0, int clipBot = 0);
// v16（严格按 RePhiEdit Next / Phira note-skin 规范）：
//   在判定线旋转后的局部坐标系里绘制整条 Hold（无论是否已到点击时刻，始终画 头+身体+尾）：
//   origin = 判定线原点屏幕坐标；deg = 判定线旋转角（顺时针度）；hx,hy = 头部相对原点的局部屏幕坐标（y 向下）；
//   tx,ty = 尾部局部坐标；w = 贴图宽度；showHead = 是否画头部（未击中 true；按住中 = holdKeepHead）；zeroDir = 长度 0 时方向（上=1/下=-1）。
//   贴图 宽 = w（不横向拉伸），头/尾段等比高度，只有身体沿长条方向拉伸。
void SkinDrawHold(HDC dc, float originX, float originY, float deg, float hx, float hy, float tx, float ty, float w, float alpha,
                  int tailPx, int headPx, bool showHead, int zeroDir, SkinTex holdTex = SKIN_HOLD);
// Hold 头部（取 hold.png 底部 headPx 行，按原图比例，居中于 cx,cy，可旋转 deg）
void SkinDrawHoldHead(HDC dc, float cx, float cy, float w, float alpha, float deg, int headPx);

// 命中特效（按 RePhiEdit Next drawHit：hit_fx.png 帧动画 + 四向方形粒子）
//   cx,cy = 命中点屏幕坐标；size = 特效基准宽度（RPE 中为 175*1.4*scale）；deg = 判定线角度；
//   alpha = 当前不透明度倍率；progress∈[0,1)；seed = 粒子随机种子
void SkinDrawHitEffect(HDC dc, float cx, float cy, float size, float deg, float alpha, double progress, unsigned int seed);

// 曲绘背景
bool BgLoad(const std::wstring& path);
void BgUnload();
bool BgLoaded();
void BgDraw(HDC dc, int x, int y, int w, int h);

// GPU 预览渲染用：导出贴图/背景像素（BGRA，预乘 alpha）与资源版本号
int  SkinGeneration();
int  BgGeneration();
bool SkinReadPixels(SkinTex t, std::vector<unsigned char>& bgra, int& w, int& h);
bool BgReadPixels(std::vector<unsigned char>& bgra, int& w, int& h);

#endif // PHIRA_NOTESKIN_H