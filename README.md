# PhiraEditor

> **简介**：Windows 端 Phira 谱面编辑器：1 帧=1 ms 精确编辑多判定线、事件与音符，支持 PEZ/ZIP/JSON、材质包、打击音效与 Direct3D 11 预览。

Windows 桌面端的 **Phira 谱面编辑器**（C++11 · Win32 · Direct3D 11 预览渲染 + GDI+ 界面）。这里的“谱面”指 Phira 谱面文件（`chart.json` 及 `.pez` 谱面包）；其中字段约定沿用前辈编辑器 RPE 的格式，但产物是给 Phira 游玩的自制谱。面向需要按精确帧号编辑谱面的场景，支持多判定线、事件层、材质包预览与打击音效。

## 下载与更新

- 直接使用：打开 [最新 Release](https://github.com/scube2/PhiraEditor/releases/latest)，下载 `PhiraEditor-win64.zip`，解压后运行 `PhiraEditor.exe`（需保留同目录的 `audio_core.dll`、`default_picture.png`、`fonts\`、`skins\`）。
- 固定最新版直链：`https://github.com/scube2/PhiraEditor/releases/latest/download/PhiraEditor-win64.zip`。
- 更新：下载最新 Release 压缩包，解压并覆盖旧文件即可，不需要自行编译。
- 仓库内只放源码（`src\`）、已编译程序与运行资源（`release\`）、README、许可证与构建脚本；每次更新的压缩包上传到 GitHub Releases，不提交进仓库。

## 推荐搭配

建议与同作者的 [audio_analyzer](https://github.com/scube2/audio_analyzer) 一起使用：先用 audio_analyzer 分析歌曲节奏与响度、调整音量或裁剪音频，再把处理后的音频导入 PhiraEditor 制作谱面。两个程序相互独立，单独运行也可以。

## 核心约定

- **1 帧 = 1 ms（固定不可调）**。时间轴、光标、音符与事件的时间都按帧号输入和显示；有音频时总帧数等于音频时长，谱面与音频同起同止。
- **添加音符按指定帧号**：顶栏或右栏帧号框定位/输入帧号，再通过 `Q/W/E/R`、右栏按钮或 `Ctrl+左键` 打开“添加音符”弹窗，填写帧号、X、Hold 尾帧等属性后确定。
- **主页面只读与定位**：主页面的输入框只用于定位光标或查看只读信息；所有修改（音符时间、X、Hold 尾帧、事件范围与数值等）都在属性弹窗里完成。
- 按钮悬停约 0.65 秒显示功能提示；输入框为自绘交互（点击落光标、拖动选字、双击全选、`Ctrl+A`、▲▼ 步进、编辑时屏蔽页面快捷键）。
- 编辑器不分析音频、不显示波形：导入音频只用于预览播放；音符到判定线时播放材质包里的打击音效（`wav` 优先，其次内置 OGG Vorbis 解码 `click/drag/flick.ogg`；材质包缺失或无法解码时才用内置合成音）。顶栏“打击音量”按钮可打开弹窗调整预览打击音效音量（0~200%，默认 100%），确定后立即试听一次。

## 目录结构

```text
PhiraEditor/
├─ README.md                 项目说明
├─ LICENSE                   MIT 许可证
├─ THIRD_PARTY_NOTICES.md    第三方组件与素材说明
├─ build.bat / build.ps1     一键编译并同步资源到 release/
├─ src/
│  ├─ main.cpp               入口、窗口过程、双缓冲、禁用输入法
│  ├─ app.cpp                状态、输入框、鼠标与快捷键、弹窗、撤销重做、播放、文件读写
│  ├─ ui.cpp                 布局、绘制、命中测试、tooltip、帮助
│  ├─ editbox.cpp            自绘输入框逻辑
│  ├─ hitsound.cpp           打击音效加载与混音播放
│  ├─ noteskin.cpp           材质包加载、音符 / Hold / 背景绘制与缓存
│  ├─ preview_gpu.cpp        Direct3D 11 GPU 预览渲染（动态加载，失败回退 GDI+）
│  ├─ chart.cpp              数据模型、Phira 谱面文件读写（兼容旧版 Phigros 导入）、导出事件规范化
│  ├─ eval.cpp               缓动 / 贝塞尔 / 表达式、BPM、事件轨、流速、父线、音符几何
│  ├─ audio_doc.cpp          音频文档与后台解码线程（只解码）
│  ├─ json.cpp / zip.cpp / common.cpp / beat.cpp
│  └─ include/               全部头文件
├─ third_party/
│  ├─ stb_vorbis.c           OGG Vorbis 解码（供 hitsound.cpp 使用）
│  └─ audio_core/            audio_core.dll、libaudio_core.a（预编译音频解码库）
├─ assets/                   构建时同步到 release/ 的素材
│  ├─ default_picture.png    1×1 纯黑默认封面 / 游玩背景
│  ├─ fonts/cmdysj.ttf       预览 HUD 字体
│  └─ skins/                 note-skin 材质包目录
├─ tools/                    开发辅助：测试音频 / 打击音效生成源码
└─ release/                  直接双击 PhiraEditor.exe 运行
   ├─ PhiraEditor.exe
   ├─ audio_core.dll         音频解码，必须与 exe 同目录
   ├─ default_picture.png
   ├─ fonts/                 预览 HUD 字体
   └─ skins/                 note-skin 材质包
```

## 界面

- **顶栏**：新建、打开、导入音频、保存、另存为…、谱面信息、BPM、音频响度、打击音量、帮助、拟合精度（`拟合 0.5%`，点击可调整导出时的曲线拟合误差上限）。
- **工具条**：播放 / 暂停、倍速 −/+、跟随开关、帧号输入框与前后跳转、当前拍数 / BPM / 帧数 / 时长。
- **左栏**：判定线列表、新建线、复制线、删除线等。
- **中间**：上半部分是实时预览（判定线、事件轨迹、音符与材质包贴图、游玩背景）；下半部分是时间轴（标尺、音符行、透明度 / X / Y / 旋转 / 流速五条事件行、横向滚动条）。
- **右栏**：当前帧号、只读的选中音符 / 选中事件 / 判定线与事件层信息，以及“编辑属性”“添加 Tap / Drag / Flick / Hold”“复制 / 剪切 / 粘贴 / 克隆 / 删除”等操作按钮。
- **状态栏**：就绪信息、缩放比例、常用快捷键提示、撤销 / 重做提示、音频信息。

## 使用流程

1. **打开 / 新建**：`Ctrl+O` 打开 `.pez` / `.zip` / `.json`（也支持拖入窗口）；`Ctrl+N` 新建。当前谱面有改动时，新建 / 打开 / 关闭都会先询问保存、放弃或取消。
2. **导入音频**：`导入音频` 或拖入音频文件，后台解码，时间轴按音频时长铺满。
3. **定位帧**：顶栏帧号框输入帧号回车，或用 `←/→`（±1 帧，`Shift` ±10 帧）、`↑/↓`（±5 秒）、`Home/End`、`PgUp/PgDn`、时间轴标尺点击 / 拖动、滚轮与 `Ctrl+滚轮`（`Ctrl+滚轮` 以鼠标光标所在时间为基准缩放，普通滚轮在时间轴内横向滚动）。打开谱面时时间轴初始缩放最多显示 100 拍（谱面不足 100 拍时显示全曲），按 `F` 可随时适应整窗。
4. **添加音符**：按 `Q/W/E/R`（Tap/Drag/Flick/Hold）、点右栏按钮、时间轴音符行空白处 `Ctrl+左键`、预览区 `Ctrl+左键`（预填鼠标对应的 X；若遇冲突可 `Ctrl+双击`），都会打开添加音符弹窗。吸附默认关闭，音符速默认 1，Hold 默认时长 250 帧；新建判定线的默认流速事件值为 10。
5. **编辑音符**：时间轴或预览区单击只选中，不直接拖动修改；双击音符、按 `Enter` 或点“编辑属性”打开音符属性弹窗，修改起始帧 / 尾帧 / X / 大小 / 透明度 / Y 偏移 / 音符速 / 上下方 / 假键 / 类型。
6. **添加 / 编辑事件**：时间轴事件行空白处 `Ctrl+左键`，或按 `N`、点事件行行头 `＋` 打开事件弹窗；双击事件条或选中后按 `Enter` 打开属性弹窗。可编辑轨道、起止帧、起止值、缓动（1~29）、贝塞尔控制点、自定义曲线表达式，右侧实时预览变化曲线。
7. **判定线与事件层**：左栏切换判定线，`T` 打开判定线属性；右栏可切换上/下一条线、复制 / 删除判定线、增删事件层。新判定线自动写入五条轨道的垫底事件。
8. **预览播放**：空格从光标帧开始播放 / 暂停，`−/+` 调倍速（0.10×~4.00×），`A` 切换跟随。预览按 Phira / RPE Next 语义实时求值：29 种缓动、三次贝塞尔、表达式、点描述曲线、父线合成、流速积分、音符材质包与背景；Hold 完整结束后才计连击。
9. **保存 / 另存**：
   - `Ctrl+S` / “保存”按钮：若谱面文件尚未创建，则弹出另存为对话框并创建保存；已打开文件则原地保存（`.json` 写 JSON，`.pez` / `.zip` 原地重写谱面包）。
   - “另存为…”按钮（没有快捷键）：把当前谱面另存为 `.pez` / `.zip` / `.json`；另存完成后仍停留在原打开的文件，不切换当前项目。
   - 保存/另存的谱面包包含 `chart.json + info.yml + 音乐 + 封面 + 游玩背景`。
10. **撤销 / 重做**：`Ctrl+Z` / `Ctrl+Y`（或 `Ctrl+Shift+Z`），底部提示会说明撤销或重做了什么操作。点描述曲线窗口内另有独立的撤销栈，可撤销/重做加点、删点、拖点、修改 X/Y 和切换连接方式。

## 快捷键

| 操作 | 按键 |
|---|---|
| 播放 / 暂停 | 空格 |
| 光标 ±1 帧（Shift ±10 帧） | ← / → |
| 光标 ±5 秒（Shift ±1 秒） | ↑ / ↓ |
| 翻页 / 首尾 | PgUp / PgDn / Home / End |
| 适应整窗 / 自动跟随 / 缩放 | F / A / `+` `-` |
| 打开添加 Tap / Drag / Flick / Hold 弹窗 | Q / W / E / R |
| 添加事件 / 谱面信息 / BPM / 判定线属性 | N / M / B / T |
| 吸附开关（1/4 拍，默认关） | S |
| 切换判定线 / 输入框间切换 | Tab（Shift 反向） |
| 提交输入框 / 打开选中属性 / 删除选中 | Enter / Del |
| 复制 / 剪切 / 粘贴 / 克隆 / 全选 | Ctrl+C / Ctrl+X / Ctrl+V / Ctrl+D / Ctrl+A |
| 撤销 / 重做 | Ctrl+Z / Ctrl+Y（或 Ctrl+Shift+Z） |
| 保存当前 / 打开 / 新建 | Ctrl+S / Ctrl+O / Ctrl+N |
| 音频响度弹窗 | Ctrl+L |
| 帮助 | F1 或 Ctrl+H |

输入框处于编辑状态时会屏蔽页面级快捷键，不会误触发复制、保存或缩放。

## 变化曲线

事件在起止帧之间把值从 `s` 变到 `e`。把这段时间归一化为 `p ∈ [0,1]`，曲线给出变化进度 `amt`，实际值为 `s + (e-s) * amt`。事件弹窗用三个勾选框选择描述方式，右侧预览图的横轴 `x` 是时间（0~100%），纵轴 `y` 是变化进度（0~100%）。

- **内置缓动**：`easingType` 1~29，包含线性、正弦、二次、三次、四次、五次、指数、圆形、回弹、弹性、弹跳及其缓入 / 缓出 / 缓入缓出组合。只有这一项且缓动填 `0` 时才展开下面的贝塞尔参数。
- **贝塞尔**：内置缓动填 `0` 即启用；三次贝塞尔固定起点 `(0%,0%)` 与终点 `(100%,100%)`，在单独一行填写 `x1, y1, x2, y2`（范围 0~1，可超出做回弹）。导出为 `bezier: 1` 与 `bezierPoints`，Phira 可识别。
- **表达式**：变量 `x` 为时间（0~100%），表达式结果 `y` 为变化进度（0~100%），实际进度 `amt = y / 100`。支持 `+ - * / % ^`、括号、隐式乘法、比较、逻辑与三元表达式，常用数学函数如 `sin cos exp ln sqrt abs floor clamp smoothstep lerp if` 等。例：`x`、`100*(1-(1-x/100)^3)`、`50-50*cos(pi*x/100)`。旧谱面里的 `p` / `t`（0~1）写法仍兼容。表达式是 PEr 内部编辑用的曲线描述，**导出时不会写入 `expr` 字段**，而是烘焙成 Phira 标准的多段事件（见下方“标准导出”）。
- **点描述**（单独窗口编辑）：左侧是放大的正方形预览画布（默认 640×640，随窗口大小自动收缩；曲线与预览线按 1px 细线绘制，方便密点时精细操作；x=时间 0~100%、y=进度，两轴都按 25% 倍数标刻度；画布内滚轮连续平滑上下平移纵轴，不限制范围，可查看超出 0~100% 的部分）。固定端点为 `(0%,0%)` 与 `(100%,100%)`，可添加 `n` 个中间点（最多 32 个），共 `n+2` 个点。鼠标点击中间点可选中并拖动，也可在右侧直接改选中点的 X/Y 数值；点击“添加点”按钮亮起后，鼠标移到画布会显示灰色虚点与灰色虚线预示加点后的曲线，点击添加一个点后自动关闭，再点按钮取消；按住 `Ctrl` 在画布空白处左键可进入连续加点状态，松开 `Ctrl` 自动退出。两种连法二选一，默认 **折线连接**（点间直线相连），可切换 **多项式曲线**（唯一的 `n+1` 次多项式穿过全部 `n+2` 个点）。窗口内 `Ctrl+Z` / `Ctrl+Y` 可撤销 / 重做加点、删点、拖点、改数值和切换连法。**导出时不会写入 `curveMode` / `curvePoints` / `curveInterp` 等私有字段**，而是烘焙成 Phira 标准的多段事件（见下方“标准导出”）。

事件弹窗右侧是正方形实时预览曲线（x、y 两轴都按 25% 倍数标刻度）：修改任一字段立刻重画，表达式有错时红字提示并阻止确定；预览框内可用鼠标滚轮连续平滑地上下平移纵轴（普通滚轮一格约 4%，不限制平移范围），查看超出 0~100% 的回弹/过冲部分。时间轴事件条内也绘制曲线预览。

## 谱面信息与格式兼容

- **谱面信息**（`M`）：曲名、曲师、谱师、画师、等级、偏移，以及：
  - **封面 `illustration`**：选曲页封面图；
  - **游玩背景 `background`**：预览与游玩时判定线后的背景图。
  未设置时两者都使用 `default_picture.png`（1×1 纯黑 PNG）。
- **PEZ 包内容**：`chart.json`、`info.yml`、音乐文件、封面与游玩背景。`info.yml` 写 `illustration` 与 `background`，`chart.json` 的 `META.background` 也写背景文件名。
- **RPEVersion 字段**：`RPEVersion` 是 Phira / RPE 谱面 JSON 的格式版本标记（沿用 RPE 约定），不是程序版本，也不需要用户填写；导出固定写 Phira 稳定识别的 `150`。
- **导入兼容**：
  - `.pez` / `.zip` 不要求固定内部文件名：`info.yml` 或 `info.txt` 的键名不区分大小写（`Song`、`Picture` 等旧写法也认），谱面、音乐、图片按声明名查找，找不到时按扩展名 / 常见文件名兜底。
  - 同时支持 Phira 谱面 `chart.json`（RPE 系字段约定）与旧版 Phigros 格式（如 `formatVersion: 3`、`notesAbove/notesBelow`、`[0,1]` 归一化移动坐标、1/32 拍时间、旧音符类型编号），导入后统一转换为编辑器内部模型。注意：Phira 谱面文件与 Phigros 原版谱面文件不同，本项目编辑和导出的是 Phira 谱面。
- **导出事件规范化**：导出 `chart.json` 时会把每条事件轨道整理成按起始拍递增、连续且不重叠的区间（保留用户事件，自动补全空档与尾部常量段），避免 Phira 因重叠事件导致判定线事件不生效。
- **标准导出（无私有 / RPE / PE 扩展字段）**：导出的 `chart.json` 只包含 Phira 标准事件字段：`startTime` / `endTime` / `start` / `end` / `easingType` / `easingLeft` / `easingRight` / `linkgroup`，非流速事件始终输出标准 `bezier` 与 `bezierPoints`（无贝塞尔时为 `0` 与 `[0,0,0,0]`），流速事件按标准不输出 `bezier` / `bezierPoints`；不会出现 `curveMode`、`expr`、`curvePoints`、`curveInterp` 等任何 PEr 私有字段或 RPE / PE 扩展字段。
  - 内置缓动与符合标准的贝塞尔直接输出为标准事件。
  - **点描述（折线连接）**按原始折点精确拆成多段标准线性事件，折点位置不损失。
  - **点描述（多项式曲线）**、**表达式**，以及流速事件上的贝塞尔，会自适应细分成足够密的标准线性事件段（`easingType = 1`、`bezier = false`、`easingLeft = 0`、`easingRight = 1`）；时间按 1/9600 拍的整数 tick 量化并顺序切段，保证首尾衔接、不重叠、不错位。
  - **拟合精度**：顶栏 `拟合 0.5%` 按钮打开“曲线导出拟合精度”弹窗，可填 `0.01` ~ `10`（进度 %，默认 `0.5`）。烘焙时在每段 1/4、1/2、3/4 处检查与真实曲线的误差，超过该上限就继续细分（单事件最多 512 段）；精度越高，事件段数越多、文件越大但越贴近原曲线。
  - 由于导出结果是标准分段事件，**用 PEr 重新打开已导出的谱面时，原来的表达式 / 点描述曲线会显示为分段后的关键帧**；需要保留可编辑曲线时请以 PEr 内部工程或未导出前的状态为准，并在导出前调好拟合精度。

## 材质包（note-skin）

材质包文件直接放在 `release\skins\` 下（也可放在其子目录中，启动时自动加载第一个可用材质包）；当前附带的是 Phigros 官方资源包（`click/drag/flick/hold`、对应 `*_mh` 高亮贴图、`hit_fx.png`、打击音效与 `info.yml`）。源码仓库中材质包存放在 `assets\skins\`，构建时同步到 `release\skins\`。

- 文件：`click.png`、`drag.png`、`flick.png`、`hold.png`（必需），`*_mh.png`、`hit_fx.png`（可选），`info.yml`，以及可选的 `click / drag / flick` 打击音效。
- `info.yml` 支持 `name / author / holdAtlas [尾段像素行数, 头段像素行数] / holdAtlasMH / hitFx [列, 行] / hitFxDuration / hitFxScale / hitFxRotate / hitFxTinted / hideParticles / colorPerfect / holdKeepHead` 等字段。
- 渲染：预览场景（游玩背景、判定线、全部音符、Hold 三段、命中帧动画与四向粒子）由 Direct3D 11（GPU）离屏合成后整帧贴入窗口，CPU 只负责文字 HUD 与时间轴；D3D11 不可用时自动回退原 GDI+ 绘制。预览右下角会显示当前后端（`D3D11 GPU` / `D3D11 WARP` / `GDI+`）。背景在 GPU 端做 cover 裁切并以约 0.36 的亮度压暗。普通音符与 Flick 保持原图宽高比；同时音符（同一时刻有多个音符）使用官方包 `*_mh.png` 高亮贴图并按 `click_mh/click` 宽度比放大；Hold 贴图为竖向长条，头尾按像素比例等比绘制，中段沿上下方向拉伸、不横向拉伸，未到点击时刻也完整显示整条 Hold。
- 背景：谱面只有一张图片时，该图作为封面 `illustration`；预览/游玩的背景取封面图居中裁切后模糊并压暗铺满预览区（与 Phira 实际画面一致）。
- 预览 HUD：位置、字号、字体对齐 RPE Next 的 `game-ui`（随窗口缩放，逻辑画布 1350×759.375）：右上角为分数（逻辑字号 49，右/上对齐）与其下方准确率；上方居中为连击数字（逻辑字号 67，居中）及小写 `combo` 标签（逻辑字号 35），连击数不足 3 时隐藏。使用与 RPE 相同的 `cmdysj`（RPEGame）字体，文件位于 `release\fonts\cmdysj.ttf`。预览无判定输入，非假音符全部按 Perfect 计：Tap / Flick / Drag 到达判定线即计入连击；Hold 必须整条过完判定线（模拟按下准确并维持按压到音符完整）才计入连击与分数。
- 命中特效：按 RePhiEdit Next 的 `drawHit` / `hitParticles` 实现：普通音符在命中时刻播放 `hit_fx.png` 帧动画（`info.yml` 的 `hitFx` 切帧，默认 0.5 秒，按 `hitFxTint / colorPerfect` 着色）并溅出 4 个方形粒子；Hold 在按住期间每 1/6 秒在头部生成一次命中脉冲。播放或 seek 时只显示该时刻之后产生的命中，暂停即清空；假键不产生特效。

## 导出与求值语义

- 事件轨：对齐 Phira / RPE Next 语义：每个事件层取 `start <= t` 的最后一个事件，早于首个事件时取首个事件的起始值，越过事件结束后保持终值直到下一个事件开始；同类型事件跨事件层逐层求和；支持 29 种内置缓动、三次贝塞尔、表达式与点描述曲线，`easingLeft/easingRight` 为整条缓动曲线的归一化子段。
- 判定线：没有事件的轨道按 0 求值；同一时间一次算出全部判定线状态；子线只有在 `rotateWithFather` 为真时继承父线旋转。
- 流速：按事件轨积分得到滚动距离（`距离 = 积分 × 120`），音符纵向位置按当前流速与音符速度计算；Hold 头部在按住期间贴在判定线，尾段按结束帧滚动距离绘制；`isCover=1` 且非零速的音符越过判定线后不再显示。
- 父线：子线本地坐标先按 `positionScale` 适配，再按父线旋转的逆变换与父线位置合成。
- 坐标：16:9 预览使用 1350×759.375 逻辑画布与 `positionScale = (1, 0.84375)`，与 Re:PhiEdit Next 预览一致。
- 时间与偏移：对齐 Re:PhiEdit Next / Phira：`音乐时间 = 谱面时间 + META.offset / 1000`（负偏移表示谱面整体比音乐提前，正偏移表示谱面整体比音乐延后）。预览、时间轴、打击音效与导出都使用同一换算。
- 旧版 Phigros 格式（formatVersion 3）导入：流速乘 4.5、旋转取负、移动坐标由 `[0,1]` 映射到 Phira / RPE 坐标、Hold 音符速度固定为 1 等，均按 RPE Next 的转换规则处理（仅用于把旧版 Phigros 谱面导入为 Phira 谱面）。

## 运行与编译环境

- 运行环境：Windows 7 SP1 及以上（推荐 Windows 10 / 11）。界面使用 GDI+，预览优先使用 Direct3D 11（运行时动态加载）；系统缺少 D3D11 或 D3DCompiler 时自动回退 GDI+ 绘制。
- 编译环境：Windows + PowerShell，以及 MinGW-w64 / TDM-GCC 的 `g++`（C++11）。

## 编译

```bat
build.bat
```

脚本使用 TDM-GCC 4.9.2（C++11，`-O3`，`-municode -mwindows`）编译 `src\` 下的 14 个源文件，输出 `release\PhiraEditor.exe`，并把 `third_party\audio_core\audio_core.dll`、`assets\default_picture.png`、`assets\fonts\`、`assets\skins\` 同步到 `release\`。构建前请先关闭正在运行的 `PhiraEditor.exe`。

## 许可证

本项目原创代码、构建脚本与文档以 MIT 许可证开源，详见 [LICENSE](LICENSE)。`assets/skins/`（Phigros 官方资源包）、`assets/fonts/cmdysj.ttf` 与 `third_party/` 中的第三方组件不适用 MIT 许可证，具体见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
