# 第三方组件与素材说明

本仓库中由 PhiraEditor 项目作者编写的源代码、构建脚本与文档以根目录 `LICENSE` 中的 MIT 许可证发布。以下第三方组件与素材不在该 MIT 授权范围内，其版权归各自权利人所有。

| 路径 | 说明 | 授权 / 备注 |
|---|---|---|
| `third_party/stb_vorbis.c` | OGG Vorbis 解码器（Sean Barrett） | 公有领域 / MIT，以文件内原始说明为准 |
| `third_party/audio_core/audio_core.dll`、`libaudio_core.a` | 预编译音频解码库，由 audio_analyzer 项目编译产物提供 | 与 audio_analyzer 项目一致，以该项目许可证为准 |
| `assets/skins/` | note-skin 材质包，来自 Phigros 官方资源包 | 版权归 Phigros / Pigeon Games 及原素材权利人所有，仅用于谱面兼容与预览；不在 MIT 授权范围内 |
| `assets/fonts/cmdysj.ttf` | 预览 HUD 字体（RPEGame / cmdysj） | 版权归原字体权利人所有，不在 MIT 授权范围内 |
| `assets/default_picture.png` | 1×1 纯黑默认占位图 | 可随项目一并使用 |

如果公开仓库后需要严格的许可证边界，建议将 `assets/skins/` 与 `assets/fonts/cmdysj.ttf` 从公开仓库中排除，改为在 Releases 中说明获取方式，或替换为你有权再分发的素材。使用本软件游玩、编辑谱面时仍需遵守 Phigros、Phira、Re:PhiEdit 等相关项目的用户协议与素材使用规则。